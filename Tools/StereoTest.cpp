/*
    StereoEngine checks (spec §8).

    Correlation is +1 for identical channels, -1 for an inverted one and ~0 for
    uncorrelated noise, and the band-limited path only hears what is below 90 Hz.
    Exit code is the result.
*/

#include "../Source/DSP/Analysis/Stereo/StereoEngine.h"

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

    void checkNear (float actual, float expected, float tolerance, const juce::String& what)
    {
        check (std::abs (actual - expected) <= tolerance,
               what + " (got " + juce::String (actual, 3) + ", expected "
                    + juce::String (expected, 3) + " +/- " + juce::String (tolerance, 3) + ")");
    }

    /** Runs `seconds` of a generated stereo signal through the engine and
        returns the settled result. */
    omix::StereoEngine::Result analyse (double seconds,
                                        const std::function<void (int, float&, float&)>& generate)
    {
        omix::StereoEngine engine;
        engine.prepare (sampleRate);

        juce::AudioBuffer<float> block (2, blockSize);
        int sampleIndex = 0;

        for (int remaining = (int) (seconds * sampleRate); remaining > 0; remaining -= blockSize)
        {
            const auto numSamples = juce::jmin (blockSize, remaining);

            for (int n = 0; n < numSamples; ++n)
            {
                float l = 0.0f, r = 0.0f;
                generate (sampleIndex++, l, r);
                block.setSample (0, n, l);
                block.setSample (1, n, r);
            }

            engine.process (block, numSamples);
        }

        return engine.getResult();
    }

    float sine (int n, float hz) { return std::sin (juce::MathConstants<float>::twoPi * hz * (float) n / (float) sampleRate); }
}

int main()
{
    juce::Random random (20260809);

    // Identical channels: perfectly correlated, no side energy at all.
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { l = r = 0.5f * sine (n, 440.0f); });
        checkNear (result.correlation, 1.0f, 0.01f, "identical channels correlate at +1");
        checkNear (result.width, 0.0f, 0.01f, "identical channels have no width");
    }

    // One channel inverted: anti-phase, and all the energy is in the side.
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r)
                                          { l = 0.5f * sine (n, 440.0f); r = -l; });
        checkNear (result.correlation, -1.0f, 0.01f, "inverted channel correlates at -1");
    }

    // Independent noise: uncorrelated, so the correlation wanders around zero.
    {
        const auto result = analyse (4.0, [&random] (int, float& l, float& r)
                                          { l = random.nextFloat() * 2.0f - 1.0f;
                                            r = random.nextFloat() * 2.0f - 1.0f; });
        checkNear (result.correlation, 0.0f, 0.15f, "uncorrelated noise correlates near 0");
    }

    // Mono bass under a wide top end: the full-band correlation drops, the
    // bass-limited one stays high. This is the readout's whole purpose.
    {
        const auto result = analyse (4.0, [&random] (int n, float& l, float& r)
        {
            const auto bass = 0.5f * sine (n, 50.0f);
            l = bass + 0.5f * (random.nextFloat() * 2.0f - 1.0f);
            r = bass + 0.5f * (random.nextFloat() * 2.0f - 1.0f);
        });

        check (result.bassCorrelation > 0.9f,
               "mono bass under wide highs reads correlated below 90 Hz (got "
                   + juce::String (result.bassCorrelation, 3) + ")");
        check (result.bassCorrelation > result.correlation + 0.2f,
               "band-limited correlation is clearly above the full-band one");
    }

    // Wide bass: the low band is the thing that is decorrelated, so the
    // bass readout has to see it even though the rest of the mix is mono.
    {
        const auto result = analyse (4.0, [&random] (int n, float& l, float& r)
        {
            const auto mono = 0.4f * sine (n, 3000.0f);
            l = mono + 0.5f * sine (n, 50.0f);
            r = mono - 0.5f * sine (n, 50.0f);
            juce::ignoreUnused (random);
        });

        check (result.bassCorrelation < -0.8f,
               "out-of-phase bass reads negative below 90 Hz (got "
                   + juce::String (result.bassCorrelation, 3) + ")");
    }

    // The cloud is published and rotated: a mono signal lies on the vertical
    // axis, so every point has x == 0.
    {
        const auto result = analyse (0.5, [] (int n, float& l, float& r) { l = r = 0.5f * sine (n, 200.0f); });

        check (result.numValidPoints > 0, "cloud publishes points");

        float maxX = 0.0f;
        for (int i = 0; i < result.numValidPoints; ++i)
            maxX = juce::jmax (maxX, std::abs (result.points[(size_t) i].x));

        checkNear (maxX, 0.0f, 1.0e-6f, "mono draws a vertical line in the goniometer");
    }

    // The running form has to agree with the textbook definition it replaces.
    {
        std::vector<float> l (4096), r (4096);
        for (size_t n = 0; n < l.size(); ++n)
        {
            l[n] = random.nextFloat() * 2.0f - 1.0f;
            r[n] = 0.5f * l[n] + 0.5f * (random.nextFloat() * 2.0f - 1.0f);
        }

        const auto direct = omix::StereoEngine::correlationOf (l.data(), r.data(), (int) l.size());

        size_t index = 0;
        const auto result = analyse ((double) l.size() / sampleRate * 40.0,
                                     [&] (int, float& a, float& b)
                                     { a = l[index % l.size()]; b = r[index % r.size()]; ++index; });

        checkNear (result.correlation, direct, 0.05f, "running correlation matches the direct form");
    }

    // Balance tests: left/right level difference
    
    // Centered signal: equal L and R should give balance near 0
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            const auto sig = 0.5f * sine(n, 440.0f);
            l = sig;
            r = sig; 
        });
        checkNear (result.balance, 0.0f, 0.02f, "centered signal has balance near zero");
    }

    // Hard left: only L channel should give strongly negative balance
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            l = 0.5f * sine(n, 440.0f);
            r = 0.0f; 
        });
        check (result.balance < -0.8f, "hard left signal has strongly negative balance (got " + juce::String(result.balance, 3) + ")");
    }

    // Hard right: only R channel should give strongly positive balance  
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            l = 0.0f;
            r = 0.5f * sine(n, 440.0f); 
        });
        check (result.balance > 0.8f, "hard right signal has strongly positive balance (got " + juce::String(result.balance, 3) + ")");
    }

    // Left-panned: L stronger than R should give negative balance
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            l = 0.5f * sine(n, 440.0f);
            r = 0.25f * sine(n, 440.0f); 
        });
        checkNear (result.balance, -1.0f / 3.0f, 0.05f, "left-panned signal has negative balance");
    }

    // Right-panned: R stronger than L should give positive balance
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            l = 0.25f * sine(n, 440.0f);
            r = 0.5f * sine(n, 440.0f); 
        });
        checkNear (result.balance, 1.0f / 3.0f, 0.05f, "right-panned signal has positive balance");
    }

    // Silence should report centered balance
    {
        const auto result = analyse (2.0, [] (int n, float& l, float& r) { 
            juce::ignoreUnused(n);
            l = 0.0f;
            r = 0.0f; 
        });
        checkNear (result.balance, 0.0f, 0.01f, "silence has centered balance");
    }

    std::printf (failures == 0 ? "\nall stereo checks passed\n" : "\n%d stereo check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}

