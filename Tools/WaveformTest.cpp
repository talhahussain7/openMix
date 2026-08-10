/*
    WaveformEngine checks (spec §8, "Oscilloscope timebase").

    The published window has to start on a rising zero crossing, keep a
    single-sample transient at full height through the min/max reduction, and
    fall back to free-running rather than blanking when there is no crossing
    — all in the fast (20 ms) time base, unchanged from before the timebase
    selector existed. The bar-length time bases convert tempo to a sample
    span correctly and publish a scrolling min/max envelope with no trigger
    search at all, even with no zero crossing anywhere in the buffer.
    Exit code is the result.
*/

#include "../Source/DSP/Analysis/Waveform/WaveformEngine.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdio>
#include <functional>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int    blockSize  = 512;

    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }

    omix::WaveformEngine::Trace analyse (double seconds,
                                         const std::function<float (int)>& generate)
    {
        omix::WaveformEngine engine;
        engine.prepare (sampleRate);

        juce::AudioBuffer<float> block (2, blockSize);
        int sampleIndex = 0;

        for (int remaining = (int) (seconds * sampleRate); remaining > 0; remaining -= blockSize)
        {
            const auto numSamples = juce::jmin (blockSize, remaining);

            for (int n = 0; n < numSamples; ++n)
            {
                const auto sample = generate (sampleIndex++);
                block.setSample (0, n, sample);
                block.setSample (1, n, sample);
            }

            engine.process (block, numSamples);
        }

        return engine.getTrace();
    }
}

int main()
{
    // A steady sine: the trace has to be triggered, and column 0 has to sit on
    // the crossing rather than wherever the block boundary happened to fall.
    {
        const auto trace = analyse (0.5, [] (int n)
        {
            return 0.8f * std::sin (juce::MathConstants<float>::twoPi * 100.0f * (float) n / (float) sampleRate);
        });

        check (trace.triggered, "steady tone triggers");

        const auto first = trace.maxima[0];
        check (std::abs (first) < 0.1f,
               "trace starts at the zero crossing (first column max "
                   + juce::String (first, 3) + ")");
        check (trace.maxima[1] > trace.maxima[0], "and the crossing is a rising one");
    }

    // Silence: nothing to trigger on, so the scope free-runs on a flat line
    // rather than reporting a trigger it did not find.
    {
        const auto trace = analyse (0.2, [] (int) { return 0.0f; });

        check (! trace.triggered, "silence does not claim a trigger");
        check (std::abs (trace.maxima[0]) < 1.0e-6f && std::abs (trace.minima[0]) < 1.0e-6f,
               "silence draws a flat line");
    }

    // A one-sample spike inside the published window has to survive the
    // reduction to columns: min/max per column is the whole reason for it.
    {
        omix::WaveformEngine engine;
        engine.prepare (sampleRate);

        juce::AudioBuffer<float> block (1, blockSize);
        block.clear();

        // A window's worth of silence, then a block whose first sample spikes.
        for (int i = 0; i < 4; ++i)
            engine.process (block, blockSize);

        block.setSample (0, 0, 0.9f);
        engine.process (block, blockSize);
        block.setSample (0, 0, 0.0f);

        const auto trace = engine.getTrace();

        auto peak = 0.0f;
        for (int column = 0; column < omix::WaveformEngine::numColumns; ++column)
            peak = juce::jmax (peak, trace.maxima[(size_t) column]);

        check (peak > 0.89f, "a single-sample transient survives the min/max reduction (got "
                                 + juce::String (peak, 3) + ")");
    }

    // The timebase selector defaults to `fast`, and everything above ran
    // against a freshly constructed engine — so the three checks already run
    // are themselves the "unchanged" regression coverage the fast time base
    // needs. This section is the new coverage the timebase ticket adds.

    // Bar-length-to-sample-span conversion at a given tempo (spec: "a
    // bar-length window converts tempo + bar count to the expected sample
    // span"). 120 bpm, 4/4: one bar is 2 seconds, so 4 bars is 8 seconds.
    {
        const auto seconds = omix::WaveformEngine::windowSecondsFor (
            omix::WaveformEngine::TimeBase::bars4, 120.0, 4, 4);

        check (std::abs (seconds - 8.0) < 1.0e-9,
               "4 bars at 120 bpm 4/4 is 8 seconds (got " + juce::String (seconds, 6) + ")");
    }

    // A different tempo and time signature: 90 bpm, 3/4. One beat is
    // 60/90 s; a bar is 3 beats; 2 bars is 2 * 3 * (60/90) seconds = 4 s.
    {
        const auto seconds = omix::WaveformEngine::windowSecondsFor (
            omix::WaveformEngine::TimeBase::bars2, 90.0, 3, 4);

        check (std::abs (seconds - 4.0) < 1.0e-9,
               "2 bars at 90 bpm 3/4 is 4 seconds (got " + juce::String (seconds, 6) + ")");
    }

    // The fast time base ignores tempo entirely.
    {
        const auto seconds = omix::WaveformEngine::windowSecondsFor (
            omix::WaveformEngine::TimeBase::fast, 200.0, 7, 8);

        check (std::abs (seconds - omix::WaveformEngine::fastWindowSeconds) < 1.0e-9,
               "the fast time base's window doesn't move with tempo (got "
                   + juce::String (seconds, 6) + ")");
    }

    // Envelope mode: a bar-length window with no zero crossing anywhere in
    // the buffer (a DC offset, never crossing zero) still has to produce a
    // full trace rather than coming back blank or reporting a trigger it
    // could not have found.
    {
        omix::WaveformEngine engine;
        engine.prepare (sampleRate);
        engine.setTimeBase (omix::WaveformEngine::TimeBase::bars2);
        engine.setTempo (120.0, 4, 4); // 2 bars = 4 s at 120 bpm 4/4

        juce::AudioBuffer<float> block (1, blockSize);

        // A steady positive DC offset: no rising zero crossing exists in this
        // signal at all, which would leave a triggered search free-running.
        // Envelope mode has to ignore that concern entirely.
        for (int n = 0; n < blockSize; ++n)
            block.setSample (0, n, 0.5f);

        for (int i = 0; i < (int) (5.0 * sampleRate) / blockSize + 1; ++i)
            engine.process (block, blockSize);

        const auto trace = engine.getTrace();

        check (! trace.triggered, "envelope mode never claims a trigger");

        auto allAtOffset = true;
        for (int column = 0; column < omix::WaveformEngine::numColumns; ++column)
        {
            if (std::abs (trace.maxima[(size_t) column] - 0.5f) > 1.0e-6f
                    || std::abs (trace.minima[(size_t) column] - 0.5f) > 1.0e-6f)
                allAtOffset = false;
        }

        check (allAtOffset, "envelope mode's column data reflects the signal with no crossing present");
    }

    // Envelope mode on a transient: the min/max reduction still has to catch
    // a spike inside a much longer bar-length window, the same guarantee the
    // fast time base's single-sample-transient check makes above.
    {
        omix::WaveformEngine engine;
        engine.prepare (sampleRate);
        engine.setTimeBase (omix::WaveformEngine::TimeBase::bars2);
        engine.setTempo (120.0, 4, 4);

        juce::AudioBuffer<float> block (1, blockSize);
        block.clear();

        for (int i = 0; i < (int) (5.0 * sampleRate) / blockSize; ++i)
            engine.process (block, blockSize);

        block.setSample (0, 0, 0.77f);
        engine.process (block, blockSize);
        block.setSample (0, 0, 0.0f);
        engine.process (block, blockSize);

        const auto trace = engine.getTrace();

        auto peak = 0.0f;
        for (int column = 0; column < omix::WaveformEngine::numColumns; ++column)
            peak = juce::jmax (peak, trace.maxima[(size_t) column]);

        check (peak > 0.76f, "a transient inside a bar-length envelope window still survives "
                                 "the min/max reduction (got " + juce::String (peak, 3) + ")");
    }

    std::printf (failures == 0 ? "\nall waveform checks passed\n" : "\n%d waveform check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
