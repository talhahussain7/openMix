#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace omix
{

/**
    Live oscilloscope capture (design §6, "Oscilloscope"; spec "Oscilloscope
    timebase").

    Keeps a ring of the mono sum and publishes one window of it per snapshot,
    reduced to min/max pairs per display column — the same shape the mock
    draws the waveform with, and the only reduction that cannot alias a
    transient out of existence.

    Two regimes, selected by `TimeBase`:

    - `fast` (20 ms): triggering is a rising zero crossing, searched backwards
      from the newest sample. Without it the trace slides sideways at
      whatever rate the analysis thread happens to publish, which reads as
      noise rather than as a waveform. If the window holds no crossing
      (silence, or a signal below the trigger hysteresis) the scope
      free-runs on the newest window instead of blanking.
    - `bars2`/`bars4`/`bars8`: a zero-crossing lock isn't meaningful across
      multiple bars, so triggering is dropped entirely and the newest span of
      the ring — sized in seconds from the host's tempo — is reduced to
      columns as a scrolling min/max envelope instead.

    Note that the full-track min/max pyramid the spec also files under
    `WaveformEngine` belongs to the reference player, not here: that one is
    built once per file on a background thread, this one runs per block.

    Lives on the analysis thread. prepare() allocates; process() does not.
    setTimeBase()/setTempo() are called from the message thread and only
    touch atomics, so they're safe to call from either side.
*/
class WaveformEngine
{
public:
    /** Display columns per trace. One per pixel-ish of the oscilloscope well. */
    static constexpr int numColumns = 384;

    /** Fast time base. 20 ms shows about two cycles of a bass note and a
        couple of hundred of a hi-hat, which is the range the triggered trace
        has to stay readable across. */
    static constexpr double fastWindowSeconds = 0.02;

    /** Selectable oscilloscope windows. `fast` is the existing triggered
        20 ms regime; the bar-length options are untriggered scrolling
        envelopes tied to host tempo. */
    enum class TimeBase
    {
        fast,
        bars2,
        bars4,
        bars8
    };

    static constexpr std::array<TimeBase, 4> allTimeBases {
        TimeBase::fast, TimeBase::bars2, TimeBase::bars4, TimeBase::bars8
    };

    /** Bar count for a bar-length time base; 0 for `fast`. */
    static constexpr int barsFor (TimeBase timeBase) noexcept
    {
        switch (timeBase)
        {
            case TimeBase::bars2: return 2;
            case TimeBase::bars4: return 4;
            case TimeBase::bars8: return 8;
            case TimeBase::fast:
            default: return 0;
        }
    }

    /** Every time base but `fast` is the scrolling-envelope regime: no
        trigger search, no phosphor persistence (the view owns the latter). */
    static constexpr bool isEnvelopeMode (TimeBase timeBase) noexcept { return timeBase != TimeBase::fast; }

    /** Same conversion `TransportInfo::secondsPerBar()` uses (spec §4,
        "Transport sync and bar-aligned loops"), duplicated here rather than
        pulling that header in, since it's one line of arithmetic. */
    static double secondsPerBar (double bpm, int numerator, int denominator) noexcept
    {
        const auto quarterNoteSeconds = 60.0 / juce::jmax (1.0, bpm);
        return quarterNoteSeconds * (double) juce::jmax (1, numerator) * 4.0 / (double) juce::jmax (1, denominator);
    }

    /** Window length in seconds for a time base at a given tempo/time
        signature. Bar-length time bases scale with tempo; `fast` does not. */
    static double windowSecondsFor (TimeBase timeBase, double bpm, int numerator, int denominator) noexcept
    {
        const auto bars = barsFor (timeBase);
        return bars > 0 ? (double) bars * secondsPerBar (bpm, numerator, denominator) : fastWindowSeconds;
    }

    /** The ring has to hold whichever selectable window is longest, at a
        tempo slow enough that the window is still longer in samples than it
        would be faster. 40 bpm is a "reasonably slow" ballad-and-under
        tempo; 4/4 is the sizing assumption for time signature since the host
        can change meter live but the ring can't resize without allocating on
        the analysis thread. An unusually large numerator at an unusually
        slow tempo simply gets its window clamped to this capacity in
        getTrace() rather than sized for exactly. */
    static constexpr double slowestSizingBpm = 40.0;
    static constexpr int    largestBars = 8;

    struct Trace
    {
        std::array<float, numColumns> minima {};
        std::array<float, numColumns> maxima {};
        bool triggered = false;   // false when free-running, or in envelope mode
    };

    void prepare (double sampleRateIn)
    {
        sampleRate = sampleRateIn;
        fastWindowSamples = juce::jmax (numColumns, (int) (sampleRateIn * fastWindowSeconds));

        const auto largestBarSeconds = (double) largestBars * secondsPerBar (slowestSizingBpm, 4, 4);
        const auto largestBarSamples = juce::jmax (numColumns, (int) (sampleRateIn * largestBarSeconds));

        // Fast mode needs three windows of history (one to publish, plus room
        // to search backwards for a trigger). Envelope mode needs only the
        // one (much longer) window it publishes. Size for whichever is
        // larger so switching time base never reallocates.
        ringCapacity = juce::jmax (fastWindowSamples * 3, largestBarSamples);
        ring.assign ((size_t) ringCapacity, 0.0f);
        writePos = 0;
    }

    /** Analysis thread. Mono-sums the block into the ring. */
    void process (const juce::AudioBuffer<float>& buffer, int numSamples)
    {
        const auto numChannels = buffer.getNumChannels();

        if (numChannels <= 0 || ring.empty())
            return;

        const auto scale = 1.0f / (float) numChannels;

        for (int n = 0; n < numSamples; ++n)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += buffer.getSample (ch, n);

            ring[(size_t) writePos] = sum * scale;
            writePos = (writePos + 1) % (int) ring.size();
        }
    }

    /** Message thread. Which window the next getTrace() publishes. */
    void setTimeBase (TimeBase timeBase) noexcept { currentTimeBase.store (timeBase, std::memory_order_relaxed); }
    TimeBase getTimeBase() const noexcept { return currentTimeBase.load (std::memory_order_relaxed); }

    /** Message thread, forwarded from the host transport every tick. Only
        read back for bar-length time bases; `fast` ignores it. */
    void setTempo (double bpm, int numerator, int denominator) noexcept
    {
        currentBpm.store (bpm, std::memory_order_relaxed);
        currentNumerator.store (numerator, std::memory_order_relaxed);
        currentDenominator.store (denominator, std::memory_order_relaxed);
    }

    /** Analysis thread. One window, reduced to columns: trigger-aligned in
        `fast` mode, a raw scrolling envelope in the bar-length modes. */
    Trace getTrace() const
    {
        Trace trace;

        if (ring.empty())
            return trace;

        const auto capacity = ringCapacity;
        const auto timeBase = currentTimeBase.load (std::memory_order_relaxed);
        const auto envelope = isEnvelopeMode (timeBase);

        const auto windowSecondsWanted = windowSecondsFor (timeBase,
                                                            currentBpm.load (std::memory_order_relaxed),
                                                            currentNumerator.load (std::memory_order_relaxed),
                                                            currentDenominator.load (std::memory_order_relaxed));

        // Never ask for more history than the ring actually holds, however
        // an unusually slow tempo or wide time signature computes.
        const auto windowSamples = juce::jmin (juce::jmax (numColumns, (int) (sampleRate * windowSecondsWanted)),
                                               capacity - 1);

        // Newest sample, then the newest window that is fully in the ring.
        const auto newest = writePos - 1 + capacity;
        auto start = newest - windowSamples + 1;

        if (! envelope)
        {
            // The hysteresis keeps a noise floor wandering either side of zero
            // from triggering on every second sample. A fixed absolute
            // amplitude (e.g. 0.001) never triggers on quiet material - it
            // has to scale with what's actually in the window, so it's a
            // fraction of the most recent window's peak instead of a magic
            // constant.
            auto windowPeak = 0.0f;
            for (int i = 0; i < windowSamples; ++i)
                windowPeak = juce::jmax (windowPeak, std::abs (ring[(size_t) ((start + i + capacity) % capacity)]));

            const auto hysteresis = juce::jmax (1.0e-6f, windowPeak * 0.05f);

            // A Schmitt trigger, not an adjacent-sample threshold jump:
            // band-limited audio moves only a little from sample to sample,
            // so a rising crossing has to be found by tracking "has the
            // signal dipped below -hysteresis since the last crossing"
            // rather than requiring the whole excursion to happen between two
            // consecutive samples (which a bounded per-sample slew can never
            // do at the hysteresis widths this uses).
            //
            // Bounded to the fast time base's own history (not the whole,
            // much larger ring the bar-length modes need) so fast mode's
            // trigger search stays exactly the cost and reach it always was,
            // whichever time base is selected elsewhere.
            const auto searchSamples = juce::jmin (capacity - windowSamples - 1,
                                                    fastWindowSamples * 3 - windowSamples - 1);
            auto armed = false;

            for (int back = searchSamples - 1; back >= 0; --back)
            {
                const auto index = start - back;
                const auto sample = ring[(size_t) ((index + capacity) % capacity)];

                if (sample < -hysteresis)
                    armed = true;
                else if (armed && sample >= 0.0f)
                {
                    start = index;
                    trace.triggered = true;
                    armed = false;
                }
            }
        }
        // Envelope mode: no trigger search. `start` stays the newest window,
        // fed straight to column reduction as a scrolling min/max strip;
        // `trace.triggered` stays false.

        // Columns are min/max over the samples they span, so a single-sample
        // transient still draws full height. Bar-length windows can span up
        // to ~2M samples, so this uses FloatVectorOperations' SIMD min/max
        // over each column's (at most 2, for ring wraparound) contiguous
        // spans rather than a scalar per-sample loop.
        for (int column = 0; column < numColumns; ++column)
        {
            const auto from = start + column * windowSamples / numColumns;
            const auto to   = start + (column + 1) * windowSamples / numColumns;
            const auto count = juce::jmax (1, to - from);

            const auto range = minMaxOverRing (from, count);
            trace.minima[(size_t) column] = range.getStart();
            trace.maxima[(size_t) column] = range.getEnd();
        }

        return trace;
    }

private:
    /** `count` samples starting at absolute (pre-modulo) position `startAbs`,
        wrapped into the ring. Split into at most two contiguous spans so
        FloatVectorOperations can vectorize each instead of a scalar
        per-sample compare loop - the cost that matters for the multi-bar
        envelope windows, which can be ~2M samples. */
    juce::Range<float> minMaxOverRing (int startAbs, int count) const noexcept
    {
        const auto capacity = ringCapacity;
        const auto start = ((startAbs % capacity) + capacity) % capacity;

        if (start + count <= capacity)
            return juce::FloatVectorOperations::findMinAndMax (ring.data() + start, count);

        const auto firstSpan = capacity - start;
        const auto firstRange = juce::FloatVectorOperations::findMinAndMax (ring.data() + start, firstSpan);
        const auto secondRange = juce::FloatVectorOperations::findMinAndMax (ring.data(), count - firstSpan);

        return { juce::jmin (firstRange.getStart(), secondRange.getStart()),
                 juce::jmax (firstRange.getEnd(), secondRange.getEnd()) };
    }

    std::vector<float> ring;
    int writePos = 0;
    int ringCapacity = 0;
    int fastWindowSamples = 0;
    double sampleRate = 44100.0;

    std::atomic<TimeBase> currentTimeBase { TimeBase::fast };
    std::atomic<double> currentBpm { 120.0 };
    std::atomic<int> currentNumerator { 4 };
    std::atomic<int> currentDenominator { 4 };
};

} // namespace omix
