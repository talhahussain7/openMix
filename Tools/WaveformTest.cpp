/*
    WaveformEngine checks (spec §8).

    The published window has to start on a rising zero crossing, keep a
    single-sample transient at full height through the min/max reduction, and
    fall back to free-running rather than blanking when there is no crossing.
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

    std::printf (failures == 0 ? "\nall waveform checks passed\n" : "\n%d waveform check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
