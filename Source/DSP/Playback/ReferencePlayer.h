#pragma once

#include "FullTrackWaveform.h"
#include "LoudnessEngine.h"
#include "TransportSync.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <memory>

namespace omix
{

/**
    Reference slots and the A/B source switch (spec §2, "ReferencePlayer";
    ticket "Reference slots, blind A/B and level matching").

    Eight slots, each an independently loaded clip with its own gain. A file
    dropped on the plugin is decoded to memory and resampled to the session
    rate on a background thread, then handed to the audio thread as a
    reference-counted buffer; the audio thread only ever copies a pointer, and
    the buffer it stops using is released back on the message thread.

    Only one slot plays at a time. Switching the active slot is a pointer
    swap the audio thread picks up on its next block — no reload, no glitchy
    access to a buffer mid-free.
*/
class ReferencePlayer
{
public:
    static constexpr int numSlots = 8;

    //== Calibration ===========================================================
    /** Auto gain-match target. Loudness, not peak, is what makes an A/B fair —
        but the ceiling below still applies, so a clip can never come back
        louder than the mix it is being judged against. */
    static constexpr float matchTargetLufs = -14.0f;

    /** Ceiling the matched clip lands under, in dBFS peak. */
    static constexpr float peakCeilingDb = -10.0f;

    /** Spec §4: the A/B switch crossfades over 10 ms to avoid clicks. */
    static constexpr double crossfadeSeconds = 0.010;

    /** Gain match measures the opening of the track, not all of it — a long
        quiet outro should not decide how loud the chorus plays. */
    static constexpr double gainMatchWindowSeconds = 30.0;

    /** Manual GAIN override range (ticket). */
    static constexpr float manualGainMinDb = -24.0f;
    static constexpr float manualGainMaxDb =  24.0f;

    /** LUFS MATCH is a one-shot calibration: triggering it opens a bounded
        measurement window, sampled every lufsMatchIntervalSeconds while both
        the mix and the reference are playing, and the converged offset is
        written once as a fixed gain when the window ends. */
    static constexpr double lufsMatchWindowSeconds = 3.0;
    static constexpr double lufsMatchIntervalSeconds = 1.0;
    static constexpr double gainRampSeconds = 0.2;

    /** Design §8: empty states invite, errors state the fact. */
    static constexpr const char* emptyStateText = "Drop an audio file to compare against.";

    //== Status ================================================================
    /** What the UI needs to draw a slot. Message thread only. */
    struct Status
    {
        juce::String name;                          // file name, empty when no clip
        juce::String message { emptyStateText };    // empty state, error, or sample-rate note
        float gainDb = 0.0f;
        double lengthSeconds = 0.0;
        bool loaded = false;
        bool loading = false;
    };

    ReferencePlayer() { formatManager.registerBasicFormats(); }

    ~ReferencePlayer()
    {
        masterReference.clear();       // pending callAsync installs become no-ops
        pool.removeAllJobs (true, 2000);
    }

    /** The formats we can decode, as a file-chooser wildcard. */
    juce::String getReadableFormatsWildcard() const { return formatManager.getWildcardForAllFormats(); }

    bool canLoad (const juce::File& file) const
    {
        return file.existsAsFile()
            && formatManager.getWildcardForAllFormats().containsIgnoreCase (file.getFileExtension());
    }

    //== Message thread ========================================================
    void prepare (double sampleRateIn, int numChannelsIn, int maximumBlockSize)
    {
        sampleRate = sampleRateIn;
        numChannels = numChannelsIn;
        blendSmoothed.reset (sampleRateIn, crossfadeSeconds);
        blendSmoothed.setCurrentAndTargetValue (0.0f);
        blendCurve.setSize (1, maximumBlockSize);
        scratch.setSize (numChannelsIn, maximumBlockSize);
        referenceLoudness.prepare (sampleRateIn, numChannelsIn, maximumBlockSize);

        // A clip resampled for the old rate is wrong for this one; the file is
        // still on disk, so reload every occupied slot rather than play it
        // back detuned.
        for (int i = 0; i < numSlots; ++i)
            if (const auto file = slots[(size_t) i].file; file != juce::File())
                loadIntoSlot (i, file);
    }

    /** First slot with nothing loaded and nothing loading, or -1 if all 8 are
        in use — what the drawer's `+` button adds into. */
    int firstEmptySlot() const
    {
        JUCE_ASSERT_MESSAGE_THREAD

        for (int i = 0; i < numSlots; ++i)
            if (! slots[(size_t) i].status.loaded && ! slots[(size_t) i].status.loading)
                return i;

        return -1;
    }

    void loadIntoSlot (int slotIndex, const juce::File& file)
    {
        JUCE_ASSERT_MESSAGE_THREAD
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));

        auto& slot = slots[(size_t) slotIndex];

        if (! canLoad (file))
        {
            setSlotStatus (slotIndex, [&] (Status& s) { s.message = "openMix can't read " + file.getFileName() + "."; });
            return;
        }

        slot.file = file;
        setSlotStatus (slotIndex, [&] (Status& s) { s.loading = true; s.name = file.getFileNameWithoutExtension();
                                                    s.message = "Loading " + file.getFileName() + "..."; });

        juce::WeakReference<ReferencePlayer> self (this);
        const auto rate = sampleRate;
        const auto channels = numChannels;

        pool.addJob ([this, self, slotIndex, file, rate, channels]
        {
            auto decoded = decodeAndMatch (file, rate, channels);

            juce::MessageManager::callAsync ([self, slotIndex, decoded]() mutable
            {
                if (auto* player = self.get())
                    player->install (slotIndex, std::move (decoded));
            });
        });
    }

    void clearSlot (int slotIndex)
    {
        JUCE_ASSERT_MESSAGE_THREAD
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));

        auto& slot = slots[(size_t) slotIndex];
        slot.file = juce::File();
        slot.clip = nullptr;
        setSlotStatus (slotIndex, [] (Status& s) { s = Status{}; });
        clearManualGain (slotIndex);
        releaseUnusedClips();
    }

    //== Active slot ============================================================
    void setActiveSlot (int slotIndex) noexcept
    {
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));
        activeSlot.store (slotIndex, std::memory_order_relaxed);
    }

    int getActiveSlot() const noexcept { return activeSlot.load (std::memory_order_relaxed); }

    //== Manual gain override (ticket: -24..+24 dB, overrides both auto modes) ==
    /** Also the path a completed LUFS MATCH calibration writes through (see
        updateGain()) - which is what makes "manual overrides everything"
        hold with no special-casing for the calibrated value. Called again
        afterwards, directly (e.g. a GAIN drag), it clears that slot's
        "applied" calibration status back to idle: the value is still a plain
        manual gain from here, so the control shouldn't keep claiming credit
        for the number that's no longer its own. */
    void setManualGain (int slotIndex, float gainDb) noexcept
    {
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));
        manualGainDbValue[(size_t) slotIndex].store (juce::jlimit (manualGainMinDb, manualGainMaxDb, gainDb),
                                                      std::memory_order_relaxed);
        manualGainSet[(size_t) slotIndex].store (true, std::memory_order_relaxed);
        lufsMatchStatus[(size_t) slotIndex].store ((int) LufsMatchStatus::idle, std::memory_order_relaxed);
    }

    void clearManualGain (int slotIndex) noexcept
    {
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));
        manualGainSet[(size_t) slotIndex].store (false, std::memory_order_relaxed);
        lufsMatchStatus[(size_t) slotIndex].store ((int) LufsMatchStatus::idle, std::memory_order_relaxed);
    }

    bool hasManualGain (int slotIndex) const noexcept
    {
        return manualGainSet[(size_t) slotIndex].load (std::memory_order_relaxed);
    }

    //== LUFS MATCH: one-shot calibration, applied through setManualGain =======
    /** Idle/available: no calibration in flight, control is a plain trigger.
        Measuring: a calibration window is open, sampling short-term LUFS.
        Applied: the window ended and its offset was written as a fixed gain
        (indistinguishable from a manually dialed-in one from here on, other
        than how the control reports it got there). */
    enum class LufsMatchStatus { idle, measuring, applied };

    /** Starts (or restarts) a bounded measurement window on whichever slot is
        currently playing. Always available — re-triggering mid-measurement or
        after a previous calibration just starts over and overwrites whatever
        fixed gain was there before. Consumed on the audio thread, so the
        window actually opens on the next processed block. */
    void beginLufsMatchCalibration() noexcept
    {
        lufsMatchTriggered.store (true, std::memory_order_relaxed);
    }

    LufsMatchStatus getLufsMatchStatus (int slotIndex) const noexcept
    {
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));
        return (LufsMatchStatus) lufsMatchStatus[(size_t) slotIndex].load (std::memory_order_relaxed);
    }

    /** Fed once per block from the processor's analysis snapshot; only read
        once a second, on the audio thread, to steer the match. */
    void setMixShortTermLufs (float lufs) noexcept
    {
        mixShortTermLufs.store (lufs, std::memory_order_relaxed);
    }

    //== BLIND A/B: hide slot identity until committed ==========================
    void setBlindEnabled (bool shouldBlind) noexcept
    {
        blindEnabled.store (shouldBlind, std::memory_order_relaxed);

        if (shouldBlind)
            revealedSlot.store (-1, std::memory_order_relaxed);
    }

    bool isBlindEnabled() const noexcept { return blindEnabled.load (std::memory_order_relaxed); }

    /** Reveals the currently active slot's identity. */
    void commitBlindReveal() noexcept
    {
        revealedSlot.store (activeSlot.load (std::memory_order_relaxed), std::memory_order_relaxed);
    }

    bool isRevealed (int slotIndex) const noexcept
    {
        return ! isBlindEnabled() || revealedSlot.load (std::memory_order_relaxed) == slotIndex;
    }

    //== Status, per slot and for the active one =================================
    Status getSlotStatus (int slotIndex) const
    {
        jassert (juce::isPositiveAndBelow (slotIndex, numSlots));

        Status s;
        {
            const juce::ScopedLock sl (statusLock);
            s = slots[(size_t) slotIndex].status;
        }

        if (manualGainSet[(size_t) slotIndex].load (std::memory_order_relaxed))
            s.gainDb = manualGainDbValue[(size_t) slotIndex].load (std::memory_order_relaxed);
        else if (slotIndex == getActiveSlot() && activeGainValid.load (std::memory_order_relaxed))
            s.gainDb = activeGainDbForUi.load (std::memory_order_relaxed);

        if (! isRevealed (slotIndex) && s.loaded)
        {
            s.name = "REF " + juce::String (slotIndex + 1);
            s.message = juce::String();
        }

        return s;
    }

    std::array<Status, numSlots> getAllStatus() const
    {
        std::array<Status, numSlots> result;
        for (int i = 0; i < numSlots; ++i)
            result[(size_t) i] = getSlotStatus (i);
        return result;
    }

    /** Convenience wrapper over the active slot, for call sites that only ever
        cared about "the" reference before slots existed. */
    Status getStatus() const { return getSlotStatus (getActiveSlot()); }
    void load (const juce::File& file) { loadIntoSlot (getActiveSlot(), file); }
    void clear() { clearSlot (getActiveSlot()); }

    /** The active slot's pyramid and offline crest/DR figures, or nullptr
        while nothing is loaded or still decoding. Message thread. */
    std::shared_ptr<const FullTrackWaveform::Analysis> getActiveWaveform() const
    {
        JUCE_ASSERT_MESSAGE_THREAD
        return slots[(size_t) getActiveSlot()].clip != nullptr ? slots[(size_t) getActiveSlot()].clip->waveform
                                                                : nullptr;
    }

    /** Where playback sits in the active clip, updated every block the clip
        is running (monitored or just analysed under LINK) - a waveform view
        reads this for its playhead and elapsed-time readout. */
    double getActivePlayheadSeconds() const noexcept
    {
        return activePlayheadSeconds.load (std::memory_order_relaxed);
    }

    /** The active slot's raw decoded audio, for LINK's alignment engine to
        correlate against - message thread only, null while nothing is
        loaded. The clip's buffer never mutates after decodeAndMatch(), so
        aliasing a shared_ptr onto it (keeping the owning Clip::Ptr alive
        through a no-op deleter) is safe to hand to the analysis thread,
        which only ever reads it once, when it picks up the request. */
    std::shared_ptr<const juce::AudioBuffer<float>> getActiveReferenceAudioBuffer() const
    {
        JUCE_ASSERT_MESSAGE_THREAD

        Clip::Ptr clip = slots[(size_t) getActiveSlot()].clip;
        if (clip == nullptr)
            return nullptr;

        std::shared_ptr<Clip> keepAlive (clip.get(), [clip] (Clip*) mutable { juce::ignoreUnused (clip); });
        return std::shared_ptr<const juce::AudioBuffer<float>> (keepAlive, &clip->buffer);
    }

    //== LINK alignment lock (ticket "LINK: cross-correlation alignment") ======
    /** Set from the message thread once the alignment engine's pass
        completes with a confident match: from then on, the reference's
        playback position is recomputed from the DAW transport every block
        (transport seconds + offsetSeconds, wrapped into the clip) instead
        of just seeking once when A/B first switches to B - the same
        "current timeline position mapped into the clip" idea the time-
        aligned A/B seek below already uses, just applied continuously and
        offset by the alignment result rather than assuming the reference
        starts at the transport's raw position. Disengaging LINK, or a
        failed alignment pass, clears it back to the plain edge-triggered
        A/B seek. */
    void setAlignmentLock (bool locked, double offsetSecondsIn = 0.0) noexcept
    {
        alignmentLocked.store (locked, std::memory_order_relaxed);
        alignmentOffsetSeconds.store (offsetSecondsIn, std::memory_order_relaxed);
    }

    bool isAlignmentLocked() const noexcept { return alignmentLocked.load (std::memory_order_relaxed); }

    //== Audio thread ==========================================================
    /** Replaces the host's audio with the reference while B is selected,
        crossfading between the two. Never allocates.

        `transport` is spec §4's time-aligned A/B: the instant the switch
        moves from mix to reference, the reference seeks to the host's
        current timeline position rather than carrying on from wherever it
        last played, so it lands on the same bar as the mix. Defaulted so
        call sites (and the existing unit test) that don't care about
        transport sync keep working unchanged. */
    void process (juce::AudioBuffer<float>& buffer, const TransportInfo& transport = {})
    {
        const auto idx = activeSlot.load (std::memory_order_relaxed);

        if (idx != playingSlotIndex)
        {
            playingSlotIndex = idx;
            playing = slots[(size_t) idx].clip;
            position = 0;

            // A different clip is a different loudness question; jump the gain
            // to its own target rather than ramping in from whatever the last
            // slot happened to be at.
            currentGainDb = manualGainSet[(size_t) idx].load (std::memory_order_relaxed)
                               ? manualGainDbValue[(size_t) idx].load (std::memory_order_relaxed)
                               : (playing != nullptr ? playing->autoGainDb : 0.0f);
            matchedGainDb = currentGainDb;
            activeGainValid.store (false, std::memory_order_relaxed);
        }
        else
        {
            playing = slots[(size_t) idx].clip;   // pointer copy; a reload lands here too
        }

        const auto numSamples = buffer.getNumSamples();

        // Stop-on-pause: with a real host playhead, the reference follows its
        // transport state, not the plugin's own A/B switch state alone - a
        // paused host should not leave the reference free-running. Without a
        // playhead (standalone, offline render) there is no transport to
        // follow, so the switch alone decides.
        const auto transportAllowsPlayback = ! transport.hasPlayhead || transport.isPlaying;
        const auto target = (playing != nullptr && referenceSelected.load (std::memory_order_relaxed)
                                 && transportAllowsPlayback) ? 1.0f : 0.0f;

        // LINK alignment lock: once an alignment pass has found a confident
        // match, the reference's position is recomputed from the transport
        // every block rather than seeked once - moving the DAW playhead
        // moves the reference with it, continuously, for as long as LINK
        // stays engaged and locked.
        if (alignmentLocked.load (std::memory_order_relaxed) && transport.hasPlayhead && playing != nullptr)
        {
            const auto length = playing->buffer.getNumSamples();

            if (length > 0)
            {
                const auto offsetSeconds = alignmentOffsetSeconds.load (std::memory_order_relaxed);
                const auto samplePos = (juce::int64) ((transport.timeInSeconds + offsetSeconds) * sampleRate);
                position = (int) (((samplePos % length) + length) % length);
            }
        }
        // Time-aligned A/B (spec §4): the moment the switch moves from mix
        // to reference, seek to the host's current timeline position rather
        // than carrying on from wherever this clip last played, so it lands
        // on the same bar as the mix. Only meaningful with a real playhead
        // to read a position from. Skipped while the alignment lock above is
        // already driving position every block.
        else if (target > 0.5f && ! wasTargetingReference && transport.hasPlayhead && playing != nullptr)
        {
            const auto length = playing->buffer.getNumSamples();

            if (length > 0)
            {
                const auto samplePos = (juce::int64) (transport.timeInSeconds * sampleRate);
                position = (int) (((samplePos % length) + length) % length);
            }
        }

        wasTargetingReference = target > 0.5f;

        // A, settled: the mix passes through untouched. LINK still needs the
        // clip rendered, though — analysing the reference is not the same
        // question as monitoring it.
        const auto monitoring = target != 0.0f || blendSmoothed.getCurrentValue() != 0.0f || blendSmoothed.isSmoothing();
        const auto analysing  = playing != nullptr && analysisEnabled.load (std::memory_order_relaxed);

        referenceRendered = false;

        if (! monitoring && ! analysing)
            return;

        // LUFS MATCH calibration (spec: bounded measurement window) only
        // advances while both sides of the comparison are actually playing:
        // the mix per the host transport, the reference per the A/B switch
        // being fully on it (not mid-crossfade in either direction).
        updateGain (numSamples, transportAllowsPlayback, target > 0.5f);
        renderReference (numSamples);
        referenceRendered = playing != nullptr;

        if (referenceRendered)
        {
            referenceLoudness.process (scratch, numSamples);
            activeGainDbForUi.store (currentGainDb, std::memory_order_relaxed);
            activeGainValid.store (true, std::memory_order_relaxed);
            activePlayheadSeconds.store ((double) position / sampleRate, std::memory_order_relaxed);
        }

        if (! monitoring)
            return;

        // The blend curve is computed once per block (not per channel) so every
        // channel crossfades along the same ramp; SmoothedValue::getNextValue()
        // advances internal state each call, so channels can't each pull their
        // own copy of it the way the old hand-rolled step could.
        blendSmoothed.setTargetValue (target);
        auto* curve = blendCurve.getWritePointer (0);
        for (int i = 0; i < numSamples; ++i)
            curve[i] = blendSmoothed.getNextValue();

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            const auto* ref = scratch.getReadPointer (juce::jmin (ch, scratch.getNumChannels() - 1));

            for (int i = 0; i < numSamples; ++i)
            {
                const auto m = curve[i];
                out[i] = out[i] * (1.0f - m) + ref[i] * m;
            }
        }
    }

    void setReferenceSelected (bool shouldPlayReference) noexcept
    {
        referenceSelected.store (shouldPlayReference, std::memory_order_relaxed);
    }

    //== Reference loop playback (ticket: LoopRegions I-IV wired to playback) ===
    /** Published from the processor each block, itself fed off LoopRegions'
        onChanged callback on the message thread — LoopRegions is message-
        thread-only, so the audio thread never touches it directly, only these
        atomics. `active` is the currently-selected region's isSet. */
    void setLoopRegion (bool active, double startSeconds, double endSeconds) noexcept
    {
        loopActive.store (active, std::memory_order_relaxed);
        loopStartSeconds.store (startSeconds, std::memory_order_relaxed);
        loopEndSeconds.store (endSeconds, std::memory_order_relaxed);
    }

    bool isReferenceSelected() const noexcept { return referenceSelected.load (std::memory_order_relaxed); }

    /** LINK: keep the clip running so its spectrum can be analysed alongside the
        mix even while you are monitoring A. Off by default — a reference nobody
        is looking at should not cost a render per block. */
    void setAnalysisEnabled (bool shouldAnalyse) noexcept
    {
        analysisEnabled.store (shouldAnalyse, std::memory_order_relaxed);
    }

    /** Audio thread, valid until the next process() call: true when the block
        just processed left reference audio in the scratch buffer. */
    bool hasReferenceBlock() const noexcept { return referenceRendered; }
    const juce::AudioBuffer<float>& getReferenceBlock() const noexcept { return scratch; }

private:
    //== The decoded clip ======================================================
    struct Clip : public juce::ReferenceCountedObject
    {
        using Ptr = juce::ReferenceCountedObjectPtr<Clip>;

        juce::AudioBuffer<float> buffer;   // already at session rate, unity level
        float autoGainDb = 0.0f;
        juce::String name, message;
        double lengthSeconds = 0.0;

        // Built once on the same background job that decodes the file
        // (ticket "Full-track waveform and loop regions") - shared_ptr so a
        // waveform view can hold its own reference without copying the
        // pyramid on every poll.
        std::shared_ptr<const FullTrackWaveform::Analysis> waveform;
    };

    struct Slot
    {
        juce::File file;    // message thread
        Clip::Ptr clip;     // written on message thread, copied by the audio thread
        Status status;      // guarded by statusLock
    };

    //== Background thread =====================================================
    Clip::Ptr decodeAndMatch (const juce::File& file, double targetRate, int targetChannels)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            Clip::Ptr failed (new Clip());
            failed->message = "openMix can't read " + file.getFileName() + ".";
            return failed;
        }

        const auto channels = juce::jlimit (1, targetChannels, (int) reader->numChannels);
        const auto numIn = (int) juce::jmin (reader->lengthInSamples, (juce::int64) std::numeric_limits<int>::max() - 8);

        // The interpolator reads a little past the last output sample it is
        // asked for, so the source carries a few zeroes of tail.
        juce::AudioBuffer<float> source (channels, numIn + 8);
        source.clear();
        reader->read (&source, 0, numIn, 0, true, channels > 1);

        Clip::Ptr clip (new Clip());
        clip->name = file.getFileNameWithoutExtension();
        clip->autoGainDb = matchGainDb (source, numIn, reader->sampleRate, channels);

        if (reader->sampleRate != targetRate)
        {
            clip->message = "Sample rate mismatch - reference is " + rateText (reader->sampleRate)
                              + ", session is " + rateText (targetRate) + ".";
            resample (source, clip->buffer, reader->sampleRate / targetRate, numIn, channels);
        }
        else
        {
            clip->buffer.setSize (channels, numIn);

            for (int ch = 0; ch < channels; ++ch)
                clip->buffer.copyFrom (ch, 0, source, ch, 0, numIn);
        }

        clip->lengthSeconds = (double) clip->buffer.getNumSamples() / targetRate;

        // Same background job that decodes and gain-matches the file - the
        // pyramid and offline crest/DR figures are exactly the kind of
        // one-off, whole-buffer work this thread already exists for.
        clip->waveform = std::make_shared<const FullTrackWaveform::Analysis> (
                             FullTrackWaveform::analyse (clip->buffer, targetRate));

        return clip;
    }

    static juce::String rateText (double rate)
    {
        // 48 kHz, not 48.0 kHz; 44.1 kHz keeps its digit.
        return juce::String (rate / 1000.0, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz";
    }

    static void resample (const juce::AudioBuffer<float>& source, juce::AudioBuffer<float>& dest,
                          double ratio, int numIn, int channels)
    {
        const auto outLength = (int) std::floor ((double) numIn / ratio);
        dest.setSize (channels, juce::jmax (1, outLength));

        for (int ch = 0; ch < channels; ++ch)
        {
            juce::LagrangeInterpolator interpolator;
            interpolator.reset();
            interpolator.process (ratio, source.getReadPointer (ch), dest.getWritePointer (ch), outLength);
        }
    }

    /** Integrated LUFS over the opening window sets the gain; the peak ceiling
        then caps it, so the result is loudness-matched but never hot. Returns
        dB relative to the clip's unity buffer. */
    static float matchGainDb (juce::AudioBuffer<float>& source, int numSamples, double rate, int channels)
    {
        const auto window = juce::jmin (numSamples, (int) (gainMatchWindowSeconds * rate));

        LoudnessEngine loudness;
        constexpr int blockSize = 4096;
        loudness.prepare (rate, channels, blockSize);

        for (int pos = 0; pos < window; pos += blockSize)
        {
            const auto n = juce::jmin (blockSize, window - pos);

            float* pointers[2] {};
            for (int ch = 0; ch < channels; ++ch)
                pointers[ch] = source.getWritePointer (ch) + pos;

            const juce::AudioBuffer<float> view (pointers, channels, n);
            loudness.process (view, n);
        }

        const auto& result = loudness.getResult();
        const auto peakDb = juce::Decibels::gainToDecibels (source.getMagnitude (0, window), -100.0f);

        // No gated measurement means near-silence; peak is all we have to go on.
        const auto matched = result.integratedLufs > LoudnessEngine::silence
                                 ? matchTargetLufs - result.integratedLufs
                                 : peakCeilingDb - peakDb;

        return juce::jmin (matched, peakCeilingDb - peakDb);
    }

    //== Message thread ========================================================
    void install (int slotIndex, Clip::Ptr clip)
    {
        if (clip == nullptr)
            return;

        auto& slot = slots[(size_t) slotIndex];

        if (clip->buffer.getNumSamples() == 0)
        {
            const auto message = clip->message;
            setSlotStatus (slotIndex, [&] (Status& s) { s = Status{}; s.message = message; });
            return;
        }

        clips.add (clip);
        slot.clip = clip;

        setSlotStatus (slotIndex, [&] (Status& s)
        {
            s.loading = false;
            s.loaded = true;
            s.name = clip->name;
            s.gainDb = clip->autoGainDb;
            s.lengthSeconds = clip->lengthSeconds;
            s.message = clip->message;
        });

        releaseUnusedClips();
    }

    /** A clip no slot and no audio thread pointer holds onto any more is held
        only by this list, and so can be deleted here rather than under the
        audio thread's feet. */
    void releaseUnusedClips()
    {
        for (int i = clips.size(); --i >= 0;)
            if (clips[i]->getReferenceCount() == 1)
                clips.remove (i);
    }

    template <typename Fn>
    void setSlotStatus (int slotIndex, Fn&& edit)
    {
        const juce::ScopedLock sl (statusLock);
        edit (slots[(size_t) slotIndex].status);
    }

    //== Audio thread ==========================================================
    /** Priority: manual override (which is also where a completed LUFS MATCH
        calibration lands), then the load-time auto match — ramped over
        gainRampSeconds so nothing jumps. A LUFS MATCH calibration in flight
        is handled first: it only ever *computes* a value it later writes
        through setManualGain(), so it needs no branch of its own in the
        target selection below. */
    void updateGain (int numSamples, bool mixPlaying, bool referencePlaying)
    {
        // Defensive: only the write-side setter (setActiveSlot) asserts the
        // index is in range. Clamp here too so a bad write, or a future
        // change to numSlots, can't index out of range from the audio thread.
        const auto idx = juce::jlimit (0, numSlots - 1, playingSlotIndex);

        if (lufsMatchTriggered.exchange (false, std::memory_order_relaxed))
        {
            lufsMatchSlot = idx;
            lufsMatchElapsedSeconds = 0.0;
            matchedGainDb = currentGainDb;
            lufsMatchStatus[(size_t) idx].store ((int) LufsMatchStatus::measuring, std::memory_order_relaxed);
        }

        if (lufsMatchSlot == idx
            && (LufsMatchStatus) lufsMatchStatus[(size_t) idx].load (std::memory_order_relaxed) == LufsMatchStatus::measuring)
        {
            if (mixPlaying && referencePlaying)
            {
                lufsMatchElapsedSeconds += (double) numSamples / sampleRate;

                // shortTermLufs is itself a 3 s sliding window (see
                // LoudnessEngine), the same length as the whole calibration
                // window - so it can't usefully be re-sampled mid-window
                // under a gain that keeps changing; that would just measure
                // a blend of old and new gain. Take one reading at the end,
                // under the gain that's been applied the whole window, and
                // compute a single open-loop correction from it.
                if (lufsMatchElapsedSeconds >= lufsMatchWindowSeconds)
                {
                    const auto refLufs = referenceLoudness.getResult().shortTermLufs;
                    const auto mixLufs = mixShortTermLufs.load (std::memory_order_relaxed);

                    if (refLufs > LoudnessEngine::silence && mixLufs > LoudnessEngine::silence)
                    {
                        matchedGainDb = juce::jlimit (manualGainMinDb, manualGainMaxDb,
                                                      matchedGainDb + (mixLufs - refLufs));
                        setManualGain (idx, matchedGainDb);
                        lufsMatchStatus[(size_t) idx].store ((int) LufsMatchStatus::applied, std::memory_order_relaxed);
                    }
                    else
                    {
                        // Not enough valid signal yet - keep the window open
                        // rather than applying a meaningless correction.
                        lufsMatchElapsedSeconds = lufsMatchWindowSeconds - lufsMatchIntervalSeconds;
                    }
                }
            }
        }

        const auto target = manualGainSet[(size_t) idx].load (std::memory_order_relaxed)
                               ? manualGainDbValue[(size_t) idx].load (std::memory_order_relaxed)
                           : (playing != nullptr ? playing->autoGainDb : 0.0f);

        const auto ramp = juce::jlimit (0.0f, 1.0f, (float) ((double) numSamples / (gainRampSeconds * sampleRate)));
        currentGainDb += (target - currentGainDb) * ramp;
    }

    void renderReference (int numSamples)
    {
        if (playing == nullptr)
        {
            scratch.clear (0, numSamples);
            return;
        }

        const auto& source = playing->buffer;
        const auto length = source.getNumSamples();
        const auto gain = juce::Decibels::decibelsToGain (currentGainDb);

        // Reference loop playback: wrap the read position at the active loop
        // region's end rather than the whole clip's, sample-accurate, on the
        // audio thread. Falls back to whole-clip looping whenever no region
        // is selected/set, or its bounds don't span a usable range.
        const auto loopOn = loopActive.load (std::memory_order_relaxed);
        auto loopStartSample = 0;
        auto loopEndSample = length;

        if (loopOn)
        {
            const auto s = loopStartSeconds.load (std::memory_order_relaxed);
            const auto e = loopEndSeconds.load (std::memory_order_relaxed);
            loopStartSample = (int) juce::jlimit (0.0, (double) length, s * sampleRate);
            loopEndSample   = (int) juce::jlimit (0.0, (double) length, e * sampleRate);
        }

        const auto validLoop = loopOn && (loopEndSample - loopStartSample) > 8;

        // A seek that landed outside the active loop (time-aligned A/B, or
        // the loop having just moved under the playhead) resyncs to the
        // region's start rather than reading past its end.
        if (validLoop && (position < loopStartSample || position >= loopEndSample))
            position = loopStartSample;

        for (int ch = 0; ch < scratch.getNumChannels(); ++ch)
        {
            const auto sourceChannel = juce::jmin (ch, source.getNumChannels() - 1);
            auto* dest = scratch.getWritePointer (ch);
            auto read = position;

            for (int i = 0; i < numSamples; ++i)
            {
                dest[i] = source.getSample (sourceChannel, read) * gain;
                ++read;

                if (validLoop)
                {
                    if (read >= loopEndSample)
                        read = loopStartSample;
                }
                else if (read >= length)
                {
                    read = 0;
                }
            }
        }

        if (validLoop)
        {
            const auto span = loopEndSample - loopStartSample;
            position = loopStartSample + ((position - loopStartSample + numSamples) % span);
        }
        else
        {
            position = (position + numSamples) % length;
        }
    }

    juce::AudioFormatManager formatManager;
    juce::ThreadPool pool { 1 };

    double sampleRate = 44100.0;
    int numChannels = 2;

    std::array<Slot, numSlots> slots;
    juce::ReferenceCountedArray<Clip> clips;   // message thread owns the lifetimes

    std::atomic<int> activeSlot { 0 };

    std::array<std::atomic<bool>, numSlots> manualGainSet {};
    std::array<std::atomic<float>, numSlots> manualGainDbValue {};

    std::atomic<bool> lufsMatchTriggered { false };
    std::array<std::atomic<int>, numSlots> lufsMatchStatus {};   // LufsMatchStatus, per slot
    std::atomic<float> mixShortTermLufs { LoudnessEngine::silence };
    std::atomic<float> activeGainDbForUi { 0.0f };
    std::atomic<bool> activeGainValid { false };
    std::atomic<double> activePlayheadSeconds { 0.0 };

    std::atomic<bool> blindEnabled { false };
    std::atomic<int> revealedSlot { -1 };

    std::atomic<bool> alignmentLocked { false };
    std::atomic<double> alignmentOffsetSeconds { 0.0 };

    //== Audio thread only ======================================================
    int playingSlotIndex = -1;
    Clip::Ptr playing;
    juce::AudioBuffer<float> scratch;
    int position = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> blendSmoothed;   // 0 = mix, 1 = reference
    juce::AudioBuffer<float> blendCurve;        // 1 channel, per-block scratch for the ramp
    bool referenceRendered = false;
    bool wasTargetingReference = false;        // edge-detects the mix->reference switch for time-aligned seek

    float currentGainDb = 0.0f;                // ramped output gain
    float matchedGainDb = 0.0f;                // LUFS MATCH's running calibration estimate
    double lufsMatchElapsedSeconds = 0.0;      // playing-time accumulated within the current window
    int lufsMatchSlot = -1;                    // which slot the in-flight calibration belongs to
    LoudnessEngine referenceLoudness;           // tracks the reference's own short-term LUFS

    std::atomic<bool> referenceSelected { false };
    std::atomic<bool> analysisEnabled   { false };

    std::atomic<bool> loopActive { false };
    std::atomic<double> loopStartSeconds { 0.0 };
    std::atomic<double> loopEndSeconds { 0.0 };

    juce::CriticalSection statusLock;

    JUCE_DECLARE_WEAK_REFERENCEABLE (ReferencePlayer)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReferencePlayer)
};

} // namespace omix
