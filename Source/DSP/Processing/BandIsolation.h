#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <atomic>
#include <cmath>
#include <functional>

namespace omix
{

/**
    Band solo (ticket "Band isolation"). Eight fixed bands, hotkeys 1-8;
    soloing one replaces the monitored signal with that band alone, isolated
    with a linear-phase FIR bandpass so mix and reference compare fairly.

    Message thread owns the model - which band is soloed and each band's
    range - exactly like `LoopRegions`: edits route through the processor's
    `juce::UndoManager` so a drag or a range edit is one Cmd+Z away from gone.
    The audio thread only ever reads the coefficients the message thread last
    published; coefficient objects are immutable once built, so publishing a
    new one is a single pointer write the audio thread picks up on its next
    block, the same "swap a pointer, never touch on the audio thread" shape
    `ReferencePlayer` uses for its clips.
*/
class BandIsolation
{
public:
    static constexpr int numBands = 8;

    /** Linear-phase FIR, 2048 taps, per the ticket. Group delay is
        (numTaps - 1) / 2 samples - about 21.3 ms at 48 kHz, the figure the
        ticket asks Logic's PDC to absorb cleanly. */
    static constexpr int numTaps = 2048;

    /** Kaiser window side-lobe/transition trade-off; 8.0 sits in the
        "good stopband, reasonable transition" range Kaiser design charts use
        for an audio brickwall of this order. */
    static constexpr float kaiserBeta = 8.0f;

    /** A soloed band crossfades in/out rather than switching hard, the same
        10 ms the A/B switch uses for its own crossfade (`ReferencePlayer`). */
    static constexpr double crossfadeSeconds = 0.010;

    struct BandRange
    {
        float loHz = 0.0f;
        float hiHz = 20000.0f;

        bool operator== (const BandRange& other) const noexcept
        {
            return juce::exactlyEqual (loHz, other.loHz) && juce::exactlyEqual (hiHz, other.hiHz);
        }
    };

    /** Default bands, per the ticket: sub-100, 100-250, 250-500, 500-1k,
        1k-2.5k, 2.5k-5k, 5k-10k, 10k+. Top band's upper edge is clamped to
        Nyquist at prepare() time; 20 kHz here is just "open above 10k". */
    static std::array<BandRange, numBands> defaultRanges()
    {
        return { {
            { 0.0f,     100.0f },
            { 100.0f,   250.0f },
            { 250.0f,   500.0f },
            { 500.0f,   1000.0f },
            { 1000.0f,  2500.0f },
            { 2500.0f,  5000.0f },
            { 5000.0f,  10000.0f },
            { 10000.0f, 20000.0f },
        } };
    }

    explicit BandIsolation (juce::UndoManager& undoManagerIn) : undoManager (undoManagerIn)
    {
        ranges = defaultRanges();
    }

    /** Called once whenever the solo, a range, or linear/min-phase mode
        changes - the editor repaints and the processor re-reports latency. */
    std::function<void()> onChanged;

    //== Message thread: model =================================================
    BandRange getRange (int index) const
    {
        jassert (juce::isPositiveAndBelow (index, numBands));
        return ranges[(size_t) index];
    }

    int getSoloedBand() const noexcept { return soloedBand.load (std::memory_order_relaxed); }

    /** Hotkeys 1-8: press again to clear (ticket). */
    void toggleSolo (int index)
    {
        jassert (juce::isPositiveAndBelow (index, numBands));
        setSolo (getSoloedBand() == index ? -1 : index);
    }

    void setSolo (int index)
    {
        jassert (index == -1 || juce::isPositiveAndBelow (index, numBands));

        if (getSoloedBand() == index)
            return;

        soloedBand.store (index, std::memory_order_relaxed);
        publishActiveCoefficients();
        notify();
    }

    /** Right-click edit or a drag both land here. A drag calls this
        continuously between `beginGesture()`/`endGesture()`, so it coalesces
        into a single undo step, the same shape as `LoopRegions::setRegion()`. */
    void setRange (int index, BandRange range)
    {
        jassert (juce::isPositiveAndBelow (index, numBands));

        range.loHz = juce::jlimit (0.0f, nyquistMargin (), range.loHz);
        range.hiHz = juce::jlimit (range.loHz + minBandwidthHz, nyquistMargin (), range.hiHz);

        undoManager.perform (new SetRangeAction (*this, index, ranges[(size_t) index], range));
    }

    void beginGesture (const juce::String& name) { undoManager.beginNewTransaction (name); }
    void endGesture() {}

    /** Fallback mode (ticket: "if Logic's PDC does not handle ~21 ms cleanly
        on the master bus, add a minimum-phase fallback"). Minimum-phase IIR
        bandpasses (`juce::dsp::IIR::Coefficients::makeBandPass`) run at
        effectively zero added latency, at the cost of the phase linearity
        the default FIR mode gives every band. */
    void setLinearPhase (bool shouldBeLinearPhase)
    {
        if (linearPhase == shouldBeLinearPhase)
            return;

        linearPhase = shouldBeLinearPhase;
        publishActiveCoefficients();
        notify();
    }

    bool isLinearPhase() const noexcept { return linearPhase; }

    /** Latency the processor reports to the host: the FIR's group delay when
        a band is soloed in linear-phase mode, zero otherwise - zero at rest,
        per the ticket, and zero in minimum-phase fallback too. */
    int getLatencySamples() const noexcept
    {
        return (getSoloedBand() >= 0 && linearPhase) ? (numTaps - 1) / 2 : 0;
    }

    //== Message thread: audio setup ===========================================
    void prepare (double sampleRateIn, int numChannelsIn, int maximumBlockSize)
    {
        sampleRate = sampleRateIn;
        numChannels = juce::jlimit (1, 2, numChannelsIn);

        firFilters[0].prepare ({ sampleRateIn, (juce::uint32) maximumBlockSize, 1 });
        firFilters[1].prepare ({ sampleRateIn, (juce::uint32) maximumBlockSize, 1 });
        iirFilters[0].prepare ({ sampleRateIn, (juce::uint32) maximumBlockSize, 1 });
        iirFilters[1].prepare ({ sampleRateIn, (juce::uint32) maximumBlockSize, 1 });

        crossfade.reset (sampleRateIn, crossfadeSeconds);
        crossfade.setCurrentAndTargetValue (0.0f);

        dryScratch.setSize (numChannels, maximumBlockSize);

        publishActiveCoefficients();
    }

    //== Audio thread ===========================================================
    /** Applies identically whatever `buffer` currently holds - the mix or the
        reference, since `ReferencePlayer::process()` has already picked one
        by the time the processor calls this. Allocation-free: filters and
        scratch buffers are all sized in `prepare()`. */
    void process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const auto numSamples = buffer.getNumSamples();
        const auto solo = soloedBand.load (std::memory_order_relaxed);
        const auto target = solo >= 0 ? 1.0f : 0.0f;

        if (target == 0.0f && crossfade.getCurrentValue() == 0.0f && ! crossfade.isSmoothing())
            return;   // fully bypassed - the zero-latency rest state

        // Pick up whatever coefficients the message thread last published for
        // the active band, if it changed since the last block - a pointer
        // read, never an allocation.
        const auto generation = activeGeneration.load (std::memory_order_acquire);
        if (generation != appliedGeneration)
        {
            appliedGeneration = generation;
            firFilters[0].coefficients = activeFirCoefficients[0];
            firFilters[1].coefficients = activeFirCoefficients[1];
            iirFilters[0].state = activeIirCoefficients;
            iirFilters[1].state = activeIirCoefficients;
        }

        dryScratch.makeCopyOf (buffer, true);

        crossfade.setTargetValue (target);

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto filterCh = juce::jmin (ch, numChannels - 1);
            auto block = juce::dsp::AudioBlock<float> (buffer).getSingleChannelBlock ((size_t) ch);
            juce::dsp::ProcessContextReplacing<float> context (block);

            if (linearPhase)
                firFilters[(size_t) filterCh].process (context);
            else
                iirFilters[(size_t) filterCh].process (context);
        }

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* wet = buffer.getWritePointer (ch);
            const auto* dry = dryScratch.getReadPointer (juce::jmin (ch, dryScratch.getNumChannels() - 1));
            auto localSmoother = crossfade;   // per-channel copy of the ramp so every channel takes the same curve

            for (int i = 0; i < numSamples; ++i)
            {
                const auto m = localSmoother.getNextValue();
                wet[i] = dry[i] * (1.0f - m) + wet[i] * m;
            }
        }

        for (int i = 0; i < numSamples; ++i)
            crossfade.getNextValue();
    }

private:
    //== Undo =====================================================================
    class SetRangeAction final : public juce::UndoableAction
    {
    public:
        SetRangeAction (BandIsolation& ownerIn, int indexIn, BandRange beforeIn, BandRange afterIn)
            : owner (ownerIn), index (indexIn), before (beforeIn), after (afterIn) {}

        bool perform() override { owner.setRangeDirect (index, after); return true; }
        bool undo() override { owner.setRangeDirect (index, before); return true; }

    private:
        BandIsolation& owner;
        int index;
        BandRange before, after;
    };

    void setRangeDirect (int index, BandRange range)
    {
        ranges[(size_t) index] = range;

        if (index == getSoloedBand())
            publishActiveCoefficients();

        notify();
    }

    void notify() { if (onChanged != nullptr) onChanged(); }

    //== Coefficient design (message thread) =====================================
    float nyquistMargin() const noexcept { return (float) (sampleRate * 0.5 - 1.0); }

    /** Windowed-sinc bandpass, per the ticket: the difference of two
        windowed-sinc lowpasses (cutoff hi, cutoff lo) is a bandpass, and
        applying the Kaiser window once to the combined kernel keeps it a
        single linear-phase FIR rather than two cascaded filters. `loHz == 0`
        degenerates cleanly to a lowpass (the sub band); a `hiHz` clamped just
        under Nyquist degenerates to a highpass (the 10k+ band). */
    static juce::dsp::FIR::Coefficients<float>::Ptr designFir (double rate, float loHz, float hiHz)
    {
        std::vector<float> h ((size_t) numTaps, 0.0f);
        const double centre = (numTaps - 1) * 0.5;
        const double loNorm = juce::jmax (0.0, (double) loHz / rate);
        const double hiNorm = juce::jmin (0.5 - 1.0e-6, (double) hiHz / rate);

        for (int n = 0; n < numTaps; ++n)
        {
            const double m = (double) n - centre;
            const auto sinc = [] (double norm, double offset)
            {
                if (offset == 0.0)
                    return 2.0 * norm;
                const auto x = juce::MathConstants<double>::twoPi * norm * offset;
                return std::sin (x) / (juce::MathConstants<double>::pi * offset);
            };

            h[(size_t) n] = (float) (sinc (hiNorm, m) - sinc (loNorm, m));
        }

        juce::dsp::WindowingFunction<float> window ((size_t) numTaps,
                                                     juce::dsp::WindowingFunction<float>::kaiser,
                                                     false, kaiserBeta);
        window.multiplyWithWindowingTable (h.data(), (size_t) numTaps);

        return new juce::dsp::FIR::Coefficients<float> (h.data(), (size_t) numTaps);
    }

    /** Mirrors designFir's edge-band degeneration: `loHz == 0` is a lowpass
        (the sub band), a `hiHz` at the clamped Nyquist margin is a highpass
        (the 10k+ band). Without this, both edge bands built as bandpasses
        around sqrt(loHz*hiHz) roll off exactly the sub-bass/air content
        they're supposed to isolate. */
    static juce::dsp::IIR::Coefficients<float>::Ptr designIir (double rate, float loHz, float hiHz)
    {
        const auto nyquist = (float) (rate * 0.5);

        if (loHz <= 0.0f)
            return juce::dsp::IIR::Coefficients<float>::makeLowPass ((float) rate, juce::jmax (1.0f, hiHz));

        if (hiHz >= nyquist - 1.0f)
            return juce::dsp::IIR::Coefficients<float>::makeHighPass ((float) rate, juce::jmin (nyquist - 1.0f, loHz));

        const auto centreHz = std::sqrt (loHz * hiHz);
        const auto bandwidthHz = juce::jmax (1.0f, hiHz - loHz);
        const auto q = juce::jmax (0.1f, centreHz / bandwidthHz);
        return juce::dsp::IIR::Coefficients<float>::makeBandPass ((float) rate, centreHz, q);
    }

    /** Rebuilds and publishes the coefficients for whichever band is soloed
        (both linear- and minimum-phase, so a mode toggle mid-solo has
        something ready to swap to instantly). Message thread only - this
        allocates. Bumping `activeGeneration` after the pointer writes are in
        place is what tells the audio thread to pick them up; it is read with
        acquire and written with release so the audio thread never observes
        the new generation before the coefficient pointers it names. */
    void publishActiveCoefficients()
    {
        const auto solo = getSoloedBand();

        if (solo < 0)
        {
            activeGeneration.fetch_add (1, std::memory_order_release);
            return;
        }

        const auto range = ranges[(size_t) solo];
        const auto fir = designFir (sampleRate, range.loHz, range.hiHz);
        const auto iir = designIir (sampleRate, range.loHz, range.hiHz);

        activeFirCoefficients[0] = fir;
        activeFirCoefficients[1] = fir;   // both channels share one kernel - stereo bands are not per-channel
        activeIirCoefficients = iir;

        activeGeneration.fetch_add (1, std::memory_order_release);
    }

    static constexpr float minBandwidthHz = 20.0f;

    juce::UndoManager& undoManager;
    std::array<BandRange, numBands> ranges;
    std::atomic<int> soloedBand { -1 };
    bool linearPhase = true;

    double sampleRate = 44100.0;
    int numChannels = 2;

    // Message thread writes, audio thread reads at the top of the block the
    // generation counter says changed. Coefficients are immutable once
    // published, so sharing the pointer across threads carries no data race
    // beyond the generation handshake itself.
    std::array<juce::dsp::FIR::Coefficients<float>::Ptr, 2> activeFirCoefficients;
    juce::dsp::IIR::Coefficients<float>::Ptr activeIirCoefficients;
    std::atomic<int> activeGeneration { 0 };

    // Audio thread only.
    int appliedGeneration = -1;
    std::array<juce::dsp::FIR::Filter<float>, 2> firFilters;
    std::array<juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>,
                                              juce::dsp::IIR::Coefficients<float>>, 2> iirFilters;
    juce::AudioBuffer<float> dryScratch;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> crossfade;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BandIsolation)
};

} // namespace omix
