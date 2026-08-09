/*
    BandIsolation checks (ticket "Band isolation"): reported latency matches
    the FIR's actual group delay in every mode, and the eight bands sum back
    to unity - the complementary-filter-bank identity a windowed-sinc
    bandpass built as `lowpass(hi) - lowpass(lo)` over contiguous edges
    guarantees by construction. Exit code is the result.
*/

#include "BandIsolation.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <cstdio>
#include <vector>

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
               what + " (got " + juce::String (actual, 4) + ", expected "
                    + juce::String (expected, 4) + " +/- " + juce::String (tolerance, 4) + ")");
    }

    /** Feeds `source` through the engine in chunks no larger than the block
        size it was prepared with - the contract every real caller (the
        processor's processBlock()) also has to honour. */
    void processInChunks (omix::BandIsolation& engine, juce::AudioBuffer<float>& buffer, int chunk)
    {
        const auto total = buffer.getNumSamples();

        for (int pos = 0; pos < total; pos += chunk)
        {
            const auto n = juce::jmin (chunk, total - pos);
            float* channel = buffer.getWritePointer (0) + pos;
            juce::AudioBuffer<float> view (&channel, 1, n);
            engine.process (view);
        }
    }
}

int main()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    juce::UndoManager undoManager;

    //== Reported latency matches the FIR's actual group delay ================
    {
        omix::BandIsolation engine (undoManager);
        engine.prepare (sampleRate, 2, blockSize);

        check (engine.getLatencySamples() == 0, "zero latency with nothing soloed");

        engine.setSolo (0);
        const auto expectedLatency = (omix::BandIsolation::numTaps - 1) / 2;
        check (engine.getLatencySamples() == expectedLatency,
              "reports the FIR's group delay when a band is soloed");

        engine.setLinearPhase (false);
        check (engine.getLatencySamples() == 0, "minimum-phase fallback reports zero latency");

        engine.setLinearPhase (true);
        check (engine.getLatencySamples() == expectedLatency, "back to FIR latency leaving the fallback");

        engine.setSolo (-1);
        check (engine.getLatencySamples() == 0, "back to zero latency once cleared");
    }

    //== Latency matches where the impulse response actually peaks ============
    {
        omix::BandIsolation engine (undoManager);
        engine.prepare (sampleRate, 1, blockSize);
        engine.setSolo (3);   // 500 Hz - 1 kHz: comfortably inside the passband, no edge ambiguity

        juce::AudioBuffer<float> warm (1, blockSize);
        warm.clear();
        for (int i = 0; i < 40; ++i)   // ~426 ms - well past the 10 ms crossfade ramp
            engine.process (warm);

        const auto latency = (omix::BandIsolation::numTaps - 1) / 2;
        const auto captureLength = omix::BandIsolation::numTaps * 2;

        juce::AudioBuffer<float> impulse (1, captureLength);
        impulse.clear();
        impulse.setSample (0, 0, 1.0f);
        processInChunks (engine, impulse, blockSize);

        int peakIndex = 0;
        float peakValue = 0.0f;
        for (int i = 0; i < captureLength; ++i)
        {
            if (std::abs (impulse.getSample (0, i)) > peakValue)
            {
                peakValue = std::abs (impulse.getSample (0, i));
                peakIndex = i;
            }
        }

        check (std::abs (peakIndex - latency) <= 2,
              "band 4's impulse response peaks at the reported latency (got " + juce::String (peakIndex)
                  + ", expected " + juce::String (latency) + ")");
    }

    //== The eight bands sum back to unity =====================================
    {
        const auto latency = (omix::BandIsolation::numTaps - 1) / 2;
        const auto captureLength = omix::BandIsolation::numTaps * 2;
        std::vector<float> sum ((size_t) captureLength, 0.0f);

        for (int band = 0; band < omix::BandIsolation::numBands; ++band)
        {
            omix::BandIsolation engine (undoManager);
            engine.prepare (sampleRate, 1, blockSize);
            engine.setSolo (band);

            juce::AudioBuffer<float> warm (1, blockSize);
            warm.clear();
            for (int i = 0; i < 40; ++i)
                engine.process (warm);

            juce::AudioBuffer<float> impulse (1, captureLength);
            impulse.clear();
            impulse.setSample (0, 0, 1.0f);
            processInChunks (engine, impulse, blockSize);

            for (int i = 0; i < captureLength; ++i)
                sum[(size_t) i] += impulse.getSample (0, i);
        }

        int peakIndex = 0;
        float peakValue = 0.0f;
        for (int i = 0; i < captureLength; ++i)
        {
            if (std::abs (sum[(size_t) i]) > peakValue)
            {
                peakValue = std::abs (sum[(size_t) i]);
                peakIndex = i;
            }
        }

        check (std::abs (peakIndex - latency) <= 2, "reconstructed sum peaks at the shared group delay");
        juce::ignoreUnused (peakValue);

        double energyOutsidePeak = 0.0;
        for (int i = 0; i < captureLength; ++i)
            if (std::abs (i - latency) > 8)
                energyOutsidePeak += (double) sum[(size_t) i] * (double) sum[(size_t) i];

        check (energyOutsidePeak < 0.02, "reconstructed sum carries no significant energy away from the peak");

        // "Sums back to unity" is a frequency-domain statement - magnitude
        // response flat at 1 across the audible band - which a time-domain
        // sample comparison cannot test cleanly here: numTaps is even, so
        // the true group delay (1023.5 samples) is a half-integer, and no
        // single sample sits at it. Magnitude is delay-invariant, so this
        // checks the actual claim directly via a per-frequency DTFT of the
        // reconstructed impulse response.
        for (const float testHz : { 60.0f, 180.0f, 400.0f, 750.0f, 1800.0f, 3800.0f, 7500.0f, 15000.0f })
        {
            const auto omega = juce::MathConstants<double>::twoPi * (double) testHz / sampleRate;
            double real = 0.0, imag = 0.0;

            for (int n = 0; n < captureLength; ++n)
            {
                real += (double) sum[(size_t) n] * std::cos (omega * n);
                imag -= (double) sum[(size_t) n] * std::sin (omega * n);
            }

            const auto magnitude = std::sqrt (real * real + imag * imag);
            checkNear ((float) magnitude, 1.0f, 0.15f,
                      "reconstructed sum is unity magnitude at " + juce::String (testHz, 0) + " Hz");
        }
    }

    std::printf ("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
