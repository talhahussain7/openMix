#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cmath>
#include <vector>

namespace omix
{

/**
    Live oscilloscope capture (design §6, "Oscilloscope").

    Keeps a short ring of the mono sum and publishes one trigger-aligned window
    of it per snapshot, reduced to min/max pairs per display column — the same
    shape the mock draws the waveform with, and the only reduction that cannot
    alias a transient out of existence.

    Triggering is a rising zero crossing, searched backwards from the newest
    sample. Without it the trace slides sideways at whatever rate the analysis
    thread happens to publish, which reads as noise rather than as a waveform.
    If the window holds no crossing (silence, or a signal below the trigger
    hysteresis) the scope free-runs on the newest window instead of blanking.

    Note that the full-track min/max pyramid the spec also files under
    `WaveformEngine` belongs to the reference player, not here: that one is
    built once per file on a background thread, this one runs per block.

    Lives on the analysis thread. prepare() allocates; process() does not.
*/
class WaveformEngine
{
public:
    /** Display columns per trace. One per pixel-ish of the oscilloscope well. */
    static constexpr int numColumns = 384;

    /** Time base. 20 ms shows about two cycles of a bass note and a couple of
        hundred of a hi-hat, which is the range the trace has to stay readable
        across. */
    static constexpr double windowSeconds = 0.02;

    struct Trace
    {
        std::array<float, numColumns> minima {};
        std::array<float, numColumns> maxima {};
        bool triggered = false;   // false when the trace is free-running
    };

    void prepare (double sampleRateIn)
    {
        windowSamples = juce::jmax (numColumns, (int) (sampleRateIn * windowSeconds));

        // Three windows of history: one to publish, plus room to search
        // backwards for a trigger without running into the write head.
        ring.assign ((size_t) windowSamples * 3, 0.0f);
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

    /** Analysis thread. One trigger-aligned window, reduced to columns. */
    Trace getTrace() const
    {
        Trace trace;

        if (ring.empty())
            return trace;

        const auto capacity = (int) ring.size();

        // Newest sample, then the newest window that is fully in the ring.
        const auto newest = writePos - 1 + capacity;
        auto start = newest - windowSamples + 1;

        // Walk back over the extra history looking for a rising crossing. The
        // hysteresis keeps a noise floor wandering either side of zero from
        // triggering on every second sample. A fixed absolute amplitude
        // (e.g. 0.001) never triggers on quiet material - it has to scale
        // with what's actually in the window, so it's a fraction of the most
        // recent window's peak instead of a magic constant.
        auto windowPeak = 0.0f;
        for (int i = 0; i < windowSamples; ++i)
            windowPeak = juce::jmax (windowPeak, std::abs (ring[(size_t) ((start + i + capacity) % capacity)]));

        const auto hysteresis = juce::jmax (1.0e-6f, windowPeak * 0.05f);

        // A Schmitt trigger, not an adjacent-sample threshold jump: band-limited
        // audio moves only a little from sample to sample, so a rising crossing
        // has to be found by tracking "has the signal dipped below -hysteresis
        // since the last crossing" rather than requiring the whole excursion to
        // happen between two consecutive samples (which a bounded per-sample
        // slew can never do at the hysteresis widths this uses).
        const auto searchSamples = capacity - windowSamples - 1;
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

        // Columns are min/max over the samples they span, so a single-sample
        // transient still draws full height.
        for (int column = 0; column < numColumns; ++column)
        {
            const auto from = start + column * windowSamples / numColumns;
            const auto to   = start + (column + 1) * windowSamples / numColumns;

            auto lo =  1.0e9f, hi = -1.0e9f;

            for (int i = from; i < juce::jmax (to, from + 1); ++i)
            {
                const auto sample = ring[(size_t) (i % capacity)];
                lo = juce::jmin (lo, sample);
                hi = juce::jmax (hi, sample);
            }

            trace.minima[(size_t) column] = lo;
            trace.maxima[(size_t) column] = hi;
        }

        return trace;
    }

private:
    std::vector<float> ring;
    int writePos = 0, windowSamples = 0;
};

} // namespace omix
