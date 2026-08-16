#pragma once

#include "AudioFifo.h"
#include "AlignmentEngine.h"
#include "LoudnessEngine.h"
#include "SpectrumEngine.h"
#include "StereoEngine.h"
#include "WaveformEngine.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <memory>

namespace omix
{

/**
    Audio thread -> lock-free ring -> background analysis thread -> snapshot -> UI.
    Every later analysis ticket (spectrum, scopes, loudness) drains its own
    AudioFifo from run() and publishes into the same double-buffered snapshot.

    Input and output are separate FIFOs because the signal path diverges once
    the monitor path lands (mono sum, band solo); today they carry identical
    data since processBlock is a straight pass-through.
*/
class AnalysisEngine final : private juce::Thread
{
public:
    struct Snapshot
    {
        float inputLevelDb   = -100.0f;
        float inputHoldDb    = -100.0f;
        float outputLevelDb  = -100.0f;
        float outputHoldDb   = -100.0f;

        // Raw dBFS per log-spaced display point; the view applies the slope
        // tilt when it draws (spec §3).
        std::array<float, SpectrumEngine::numPoints> spectrumDb;

        // Energy-averaged over the AVG WIN window (ticket "Analyzer trims and
        // readouts"); the view picks this or spectrumDb per the AVG/INST toggle.
        std::array<float, SpectrumEngine::numPoints> spectrumAvgDb;

        // The reference clip's spectrum, analysed alongside the mix while LINK
        // is engaged. `referenceValid` says whether reference audio actually
        // reached the analyser recently — a stale curve is worse than none,
        // because the delta drawn from it would be a lie.
        std::array<float, SpectrumEngine::numPoints> referenceDb;
        bool referenceValid = false;

        // Momentary/short-term/integrated LUFS, true peak, PLR and crest.
        LoudnessEngine::Result loudness;

        // Lissajous cloud, correlation, bass correlation and width.
        StereoEngine::Result stereo;

        // One trigger-aligned oscilloscope window, as min/max columns.
        WaveformEngine::Trace waveform;

        // The reference clip's own stereo field and oscilloscope trace,
        // analysed alongside the mix while LINK is engaged - same idea as
        // referenceDb above, just for the vectorscope and oscilloscope.
        // Shares referenceValid rather than getting its own flags: all three
        // reference analyses are fed from the same referenceFifo drain in the
        // same iteration of run(), so they go stale together.
        StereoEngine::Result referenceStereo;
        WaveformEngine::Trace referenceWaveform;

        // LINK's alignment pass: whether it has finished, whether it found a
        // confident match, and (when it did) the offset to add to transport
        // seconds to land on the same moment of the reference.
        AlignmentEngine::Result alignment;

        Snapshot()
        {
            spectrumDb.fill (SpectrumEngine::floorDb);
            spectrumAvgDb.fill (SpectrumEngine::floorDb);
            referenceDb.fill (SpectrumEngine::floorDb);
        }
    };

    AnalysisEngine() : juce::Thread ("openMix Analysis") {}
    ~AnalysisEngine() override { stopThread (1000); }

    void prepare (double sampleRateIn, int numChannels, int maximumBlockSize)
    {
        sampleRate = sampleRateIn;
        preparedChannels = numChannels;
        preparedBlockSize = maximumBlockSize;

        // A generous ring so short scheduling stalls on the analysis thread
        // don't cause push() to drop samples: ~200ms of headroom.
        const auto capacity = juce::jmax (maximumBlockSize * 4, (int) (sampleRateIn * 0.2));
        spectrum.prepare (sampleRateIn);
        stereo.prepare (sampleRateIn);
        waveform.prepare (sampleRateIn);
        loudness.prepare (sampleRateIn, numChannels, maximumBlockSize);
        alignment.prepare (sampleRateIn);

        referenceSpectrum.prepare (sampleRateIn);
        referenceStereoEngine.prepare (sampleRateIn);
        referenceWaveformEngine.prepare (sampleRateIn);

        inputFifo.prepare (numChannels, capacity);
        outputFifo.prepare (numChannels, capacity);
        referenceFifo.prepare (numChannels, capacity);
        drainBuffer.setSize (numChannels, capacity);

        referenceSilentSeconds = referenceTimeoutSeconds;

        startThread (juce::Thread::Priority::high);
    }

    void stop() { stopThread (1000); }

    /** Message thread. Drops every accumulated meter/loudness/stereo state and
        publishes an empty snapshot, so a transport stop leaves the UI at rest
        rather than frozen on the last frame it saw. Honoured on the analysis
        thread, which is the only thread allowed to touch the engines. */
    void requestReset() noexcept { resetRequested.store (true, std::memory_order_release); workAvailable.signal(); }

    /** Message thread. LINK engaging (with a reference loaded), re-engaging,
        or a new reference loading while LINK is on all land here: arm one
        alignment pass against `referenceBuffer`, anchored on the DAW's
        current transport position. The buffer is handed off behind a
        shared_ptr rather than copied on this thread - only the analysis
        thread (inside AlignmentEngine::beginAlignment) actually reads its
        samples, once, when it picks the request up. */
    void requestAlignment (std::shared_ptr<const juce::AudioBuffer<float>> referenceBuffer,
                           double transportSecondsNow) noexcept
    {
        {
            const juce::ScopedLock sl (alignmentRequestLock);
            pendingAlignmentReference = std::move (referenceBuffer);
            pendingAlignmentAnchorSeconds = transportSecondsNow;
        }

        alignmentRequested.store (true, std::memory_order_release);
        workAvailable.signal();
    }

    /** Message thread. LINK disengaging: drop any capture in progress rather
        than let a stale pass finish and report a result nobody asked for
        anymore. */
    void cancelAlignment() noexcept
    {
        alignmentCancelRequested.store (true, std::memory_order_release);
        workAvailable.signal();
    }

    // Audio thread. Never allocates, locks or logs. WaitableEvent::signal()
    // is a plain wake-a-waiter call (no allocation), the same idiom JUCE
    // itself uses for audio-thread -> worker-thread hand-off.
    void pushInput  (const juce::AudioBuffer<float>& b) { inputFifo.push (b); workAvailable.signal(); }
    void pushOutput (const juce::AudioBuffer<float>& b) { outputFifo.push (b); workAvailable.signal(); }

    /** The reference clip, when it is running. Scratch buffers are sized for the
        host's largest block, so the sample count comes in separately. */
    void pushReference (const juce::AudioBuffer<float>& b, int numSamples) { referenceFifo.push (b, numSamples); workAvailable.signal(); }

    // UI thread. Reads the last published snapshot. Locked against publish()
    // rather than lock-free double-buffered: with only 2 slots, a UI-thread
    // stall long enough to span two publish() calls would otherwise have the
    // analysis thread overwrite the slot mid-copy (a torn read). The lock is
    // held only for the duration of one Snapshot copy, at UI timer rate, so
    // contention is not a concern.
    Snapshot getSnapshot() const noexcept
    {
        const juce::ScopedLock sl (snapshotLock);
        return snapshots[(size_t) readIndex.load (std::memory_order_relaxed)];
    }

    /** Audio thread. The one scalar processBlock() actually needs (to feed
        the reference player's loudness match), published lock-free so the
        audio thread never contends with getSnapshot()'s lock. Updated every
        publish() alongside the locked snapshot; relaxed order is fine since
        it's just a meter value read once a block, not a synchronisation
        point for other data. This is the ONLY accessor safe to call from
        processBlock — getSnapshot() is UI-timer-rate only. */
    float getShortTermLufsRT() const noexcept { return shortTermLufsAtomic.load (std::memory_order_relaxed); }

    //== Analyzer trims (ticket "Analyzer trims and readouts") =================
    // Message thread. Forwarded straight to the analysis-thread engines,
    // which hold the actual parameters behind atomics - see SpectrumEngine.
    void setSpectrumAverageWindowSeconds (double seconds) noexcept
    {
        spectrum.setAverageWindowSeconds (seconds);
    }

    /** Applied to both the mix and reference engines - band isolation's own
        ticket already established the precedent that anything shaping what
        gets compared has to apply identically to both, or the comparison
        stops meaning anything. */
    void setSpectrumSmoothingFractionOctave (float fractionOctave) noexcept
    {
        spectrum.setSmoothingFractionOctave (fractionOctave);
        referenceSpectrum.setSmoothingFractionOctave (fractionOctave);
    }

    //== Oscilloscope timebase (ticket "Oscilloscope: selectable timebase") ====
    // Message thread. `WaveformEngine`'s own setters are just atomics, so
    // these are safe to call directly rather than routing through the
    // analysis thread's queue.
    void setWaveformTimeBase (WaveformEngine::TimeBase timeBase) noexcept { waveform.setTimeBase (timeBase); }
    WaveformEngine::TimeBase getWaveformTimeBase() const noexcept { return waveform.getTimeBase(); }

    /** Forwarded every timer tick from the host transport; bar-length time
        bases read it back to size their window, `fast` ignores it. */
    void setWaveformTempo (double bpm, int numerator, int denominator) noexcept
    {
        waveform.setTempo (bpm, numerator, denominator);
    }

private:
    struct MeterState
    {
        float levelDb = -100.0f;
        float holdDb  = -100.0f;
        double timeSinceHoldPeak = 0.0;

        void update (float blockPeakDb, double dtSeconds)
        {
            levelDb = blockPeakDb;

            if (blockPeakDb >= holdDb)
            {
                holdDb = blockPeakDb;
                timeSinceHoldPeak = 0.0;
            }
            else
            {
                timeSinceHoldPeak += dtSeconds;
                if (timeSinceHoldPeak > 1.5)
                    holdDb = juce::jmax (blockPeakDb, holdDb - 12.0f * (float) dtSeconds);
            }
        }
    };

    static float peakDb (const juce::AudioBuffer<float>& buf, int numSamples)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            peak = juce::jmax (peak, buf.getMagnitude (ch, 0, numSamples));

        return juce::Decibels::gainToDecibels (peak, -100.0f);
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            bool drainedAny = false;

            if (resetRequested.exchange (false, std::memory_order_acquire))
                reset();

            if (alignmentCancelRequested.exchange (false, std::memory_order_acquire))
                alignment.cancel();

            if (alignmentRequested.exchange (false, std::memory_order_acquire))
            {
                std::shared_ptr<const juce::AudioBuffer<float>> referenceBuffer;
                double anchorSeconds = 0.0;

                {
                    const juce::ScopedLock sl (alignmentRequestLock);
                    referenceBuffer = pendingAlignmentReference;
                    anchorSeconds = pendingAlignmentAnchorSeconds;
                }

                if (referenceBuffer != nullptr)
                    alignment.beginAlignment (*referenceBuffer, anchorSeconds);
            }

            if (const auto n = inputFifo.pop (drainBuffer, drainBuffer.getNumSamples()); n > 0)
            {
                input.update (peakDb (drainBuffer, n), (double) n / sampleRate);
                spectrum.process (drainBuffer, n);
                stereo.process (drainBuffer, n);
                waveform.process (drainBuffer, n);
                loudness.process (drainBuffer, n);
                alignment.process (drainBuffer, n);
                drainedAny = true;
            }

            if (const auto n = outputFifo.pop (drainBuffer, drainBuffer.getNumSamples()); n > 0)
            {
                output.update (peakDb (drainBuffer, n), (double) n / sampleRate);
                drainedAny = true;
            }

            if (const auto n = referenceFifo.pop (drainBuffer, drainBuffer.getNumSamples()); n > 0)
            {
                referenceSpectrum.process (drainBuffer, n);
                referenceStereoEngine.process (drainBuffer, n);
                referenceWaveformEngine.process (drainBuffer, n);
                referenceSilentSeconds = 0.0;
                drainedAny = true;
            }
            else
            {
                // LINK off, or the clip stopped. Once the gap is long enough
                // that the held curve no longer describes anything, say so
                // rather than letting the view draw a fossil.
                referenceSilentSeconds += 0.003;
            }

            if (drainedAny)
                publish();

            // Sleep until the producer signals real work rather than polling
            // unconditionally; the short timeout is just a safety net (e.g.
            // a missed signal, or the audio thread going quiet) so the loop
            // still notices threadShouldExit() promptly on shutdown.
            workAvailable.wait (50);
        }
    }

    /** Analysis thread. Every engine back to its just-prepared state, then an
        empty snapshot published so the UI reads zeros immediately. */
    void reset()
    {
        input = {};
        output = {};
        spectrum.prepare (sampleRate);
        referenceSpectrum.prepare (sampleRate);
        stereo.prepare (sampleRate);
        waveform.prepare (sampleRate);
        referenceStereoEngine.prepare (sampleRate);
        referenceWaveformEngine.prepare (sampleRate);
        loudness.prepare (sampleRate, preparedChannels, preparedBlockSize);
        alignment.cancel();
        referenceSilentSeconds = referenceTimeoutSeconds;

        const juce::ScopedLock sl (snapshotLock);
        const auto next = 1 - readIndex.load (std::memory_order_relaxed);
        snapshots[(size_t) next] = Snapshot {};
        readIndex.store (next, std::memory_order_relaxed);
    }

    void publish()
    {
        // Locked for the whole write, not just the index flip: getSnapshot()
        // holds the same lock for its whole copy, so a slot being read is
        // never concurrently the slot publish() is about to overwrite.
        const juce::ScopedLock sl (snapshotLock);

        const auto next = 1 - readIndex.load (std::memory_order_relaxed);
        auto& slot = snapshots[(size_t) next];
        slot.inputLevelDb  = input.levelDb;
        slot.inputHoldDb   = input.holdDb;
        slot.outputLevelDb = output.levelDb;
        slot.outputHoldDb  = output.holdDb;
        slot.spectrumDb    = spectrum.getDisplayDb();
        slot.spectrumAvgDb = spectrum.getAveragedDb();
        slot.referenceDb   = referenceSpectrum.getDisplayDb();
        slot.referenceValid = referenceSilentSeconds < referenceTimeoutSeconds;
        slot.loudness      = loudness.getResult();
        shortTermLufsAtomic.store (slot.loudness.shortTermLufs, std::memory_order_relaxed);
        slot.stereo        = stereo.getResult();
        slot.waveform      = waveform.getTrace();
        slot.referenceStereo   = referenceStereoEngine.getResult();
        slot.referenceWaveform = referenceWaveformEngine.getTrace();
        slot.alignment     = alignment.getResult();
        readIndex.store (next, std::memory_order_relaxed);
    }

    double sampleRate = 44100.0;
    int preparedChannels = 2;
    int preparedBlockSize = 512;
    std::atomic<bool> resetRequested { false };

    /** How long the reference has to stay quiet before its curve is declared
        stale. One loop of run() is roughly the wait() below, so the counter is
        approximate — it only has to be shorter than a user noticing, and longer
        than the gaps between blocks. */
    static constexpr double referenceTimeoutSeconds = 0.25;

    juce::WaitableEvent workAvailable;   // signalled by the audio thread whenever it pushes work

    AudioFifo inputFifo, outputFifo, referenceFifo;
    juce::AudioBuffer<float> drainBuffer; // analysis thread only

    MeterState input, output; // analysis thread only
    SpectrumEngine spectrum;  // analysis thread only
    SpectrumEngine referenceSpectrum;                          // analysis thread only
    double referenceSilentSeconds = referenceTimeoutSeconds;   // analysis thread only
    LoudnessEngine loudness;  // analysis thread only
    StereoEngine stereo;      // analysis thread only
    WaveformEngine waveform;  // analysis thread only
    StereoEngine referenceStereoEngine;      // analysis thread only
    WaveformEngine referenceWaveformEngine;  // analysis thread only
    AlignmentEngine alignment; // analysis thread only

    std::atomic<bool> alignmentRequested { false };
    std::atomic<bool> alignmentCancelRequested { false };
    juce::CriticalSection alignmentRequestLock;
    std::shared_ptr<const juce::AudioBuffer<float>> pendingAlignmentReference; // guarded by alignmentRequestLock
    double pendingAlignmentAnchorSeconds = 0.0;                                // guarded by alignmentRequestLock

    juce::CriticalSection snapshotLock; // guards snapshots[] + readIndex against getSnapshot()'s copy
    std::array<Snapshot, 2> snapshots;
    std::atomic<int> readIndex { 0 };

    // Lock-free mirror of snapshots[].loudness.shortTermLufs, for the audio
    // thread's processBlock(); written in publish() alongside the locked copy.
    std::atomic<float> shortTermLufsAtomic { -100.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisEngine)
};

} // namespace omix
