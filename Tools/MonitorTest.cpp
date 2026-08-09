/*
    MonitorProcessor checks (ticket "Monitor section", spec §8): mono sum is
    exactly (L+R)/2, mid/side isolation gives the right per-sample maths, and
    stereo mode is a true passthrough. Exit code is the result.
*/

#include "../Source/DSP/Monitor/MonitorProcessor.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdio>

namespace
{
    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }

    void checkNear (float actual, float expected, float tolerance, const juce::String& what)
    {
        check (std::abs (actual - expected) <= tolerance,
               what + " (got " + juce::String (actual, 6) + ", expected "
                    + juce::String (expected, 6) + " +/- " + juce::String (tolerance, 6) + ")");
    }

    juce::AudioBuffer<float> makeTestBuffer (int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);

        for (int i = 0; i < numSamples; ++i)
        {
            buffer.setSample (0, i, std::sin ((float) i * 0.10f) * 0.8f);
            buffer.setSample (1, i, std::sin ((float) i * 0.13f + 0.4f) * 0.5f);
        }

        return buffer;
    }
}

int main()
{
    constexpr int numSamples = 256;

    //== Stereo mode is a passthrough =========================================
    {
        auto reference = makeTestBuffer (numSamples);
        auto buffer = makeTestBuffer (numSamples);

        omix::MonitorProcessor monitor;
        monitor.setMode (omix::MonitorProcessor::Mode::stereo);
        monitor.process (buffer);

        bool unchanged = true;
        for (int i = 0; i < numSamples; ++i)
        {
            unchanged &= buffer.getSample (0, i) == reference.getSample (0, i);
            unchanged &= buffer.getSample (1, i) == reference.getSample (1, i);
        }
        check (unchanged, "stereo mode leaves the buffer untouched");
    }

    //== Mono sum is exactly (L+R)/2 ==========================================
    {
        auto reference = makeTestBuffer (numSamples);
        auto buffer = makeTestBuffer (numSamples);

        omix::MonitorProcessor monitor;
        monitor.setMode (omix::MonitorProcessor::Mode::stereo);
        monitor.setMonoSumEnabled (true);
        monitor.process (buffer);

        bool exact = true;
        for (int i = 0; i < numSamples; ++i)
        {
            const auto expected = 0.5f * (reference.getSample (0, i) + reference.getSample (1, i));
            exact &= buffer.getSample (0, i) == expected;
            exact &= buffer.getSample (1, i) == expected;
        }
        check (exact, "MONO SUM is exactly (L+R)/2 on every sample");

        checkNear (buffer.getSample (0, 10),
                  0.5f * (reference.getSample (0, 10) + reference.getSample (1, 10)),
                  1.0e-7f, "MONO SUM sample 10 matches (L+R)/2");
    }

    //== MONO mode matches MONO SUM's maths ===================================
    {
        auto reference = makeTestBuffer (numSamples);
        auto buffer = makeTestBuffer (numSamples);

        omix::MonitorProcessor monitor;
        monitor.setMode (omix::MonitorProcessor::Mode::mono);
        monitor.process (buffer);

        bool exact = true;
        for (int i = 0; i < numSamples; ++i)
        {
            const auto expected = 0.5f * (reference.getSample (0, i) + reference.getSample (1, i));
            exact &= buffer.getSample (0, i) == expected;
            exact &= buffer.getSample (1, i) == expected;
        }
        check (exact, "MONO mode is exactly (L+R)/2 on every sample");
    }

    //== MID isolates the sum, SIDE isolates the difference ===================
    {
        auto reference = makeTestBuffer (numSamples);

        {
            auto buffer = makeTestBuffer (numSamples);
            omix::MonitorProcessor monitor;
            monitor.setMode (omix::MonitorProcessor::Mode::mid);
            monitor.process (buffer);

            checkNear (buffer.getSample (0, 20),
                      0.5f * (reference.getSample (0, 20) + reference.getSample (1, 20)),
                      1.0e-6f, "MID mode is (L+R)/2");
            check (buffer.getSample (0, 20) == buffer.getSample (1, 20), "MID mode is identical on both channels");
        }

        {
            auto buffer = makeTestBuffer (numSamples);
            omix::MonitorProcessor monitor;
            monitor.setMode (omix::MonitorProcessor::Mode::side);
            monitor.process (buffer);

            checkNear (buffer.getSample (0, 20),
                      0.5f * (reference.getSample (0, 20) - reference.getSample (1, 20)),
                      1.0e-6f, "SIDE mode is (L-R)/2");
            check (buffer.getSample (0, 20) == buffer.getSample (1, 20), "SIDE mode is identical on both channels");
        }
    }

    //== Identical L/R collapses to silence in SIDE mode =======================
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            const auto sample = std::sin ((float) i * 0.2f);
            buffer.setSample (0, i, sample);
            buffer.setSample (1, i, sample);
        }

        omix::MonitorProcessor monitor;
        monitor.setMode (omix::MonitorProcessor::Mode::side);
        monitor.process (buffer);

        bool silent = true;
        for (int i = 0; i < numSamples; ++i)
            silent &= buffer.getSample (0, i) == 0.0f && buffer.getSample (1, i) == 0.0f;

        check (silent, "SIDE mode is silent when L and R are identical");
    }

    std::printf ("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
