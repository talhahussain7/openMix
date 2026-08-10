/*
    AlignmentEngine checks (spec "LINK / reference alignment").

    A known time-shifted, correlated copy of the reference recovers the known
    shift within tolerance; uncorrelated material reports low/no confidence
    rather than a spurious offset. Exit code is the result.
*/

#include "../Source/DSP/Analysis/Alignment/AlignmentEngine.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdio>

namespace
{
    constexpr double sampleRate = 48000.0;

    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }

    void checkNear (double actual, double expected, double tolerance, const juce::String& what)
    {
        check (std::abs (actual - expected) <= tolerance,
               what + " (got " + juce::String (actual, 3) + ", expected "
                    + juce::String (expected, 3) + " +/- " + juce::String (tolerance, 3) + ")");
    }

    /** A few minutes of harmonically rich, non-repeating "program material" -
        several detuned partials with slowly wandering amplitude, so it does
        not self-correlate the way a pure sine or pure noise would. */
    juce::AudioBuffer<float> makeReference (double seconds, int seed)
    {
        juce::AudioBuffer<float> buffer (1, (int) (seconds * sampleRate));
        auto* data = buffer.getWritePointer (0);
        juce::Random random (seed);

        const float f1 = 220.0f + random.nextFloat() * 40.0f;
        const float f2 = 587.0f + random.nextFloat() * 90.0f;
        const float f3 = 1330.0f + random.nextFloat() * 200.0f;

        for (int n = 0; n < buffer.getNumSamples(); ++n)
        {
            const auto t = (float) n / (float) sampleRate;
            const auto wander = 0.6f + 0.4f * std::sin (juce::MathConstants<float>::twoPi * 0.05f * t);

            data[n] = wander * (0.5f * std::sin (juce::MathConstants<float>::twoPi * f1 * t)
                                 + 0.3f * std::sin (juce::MathConstants<float>::twoPi * f2 * t)
                                 + 0.2f * std::sin (juce::MathConstants<float>::twoPi * f3 * t));
        }

        return buffer;
    }

    /** Feeds `liveMono` into the engine block-by-block, as process() expects
        to be fed off the audio thread. */
    void feed (omix::AlignmentEngine& engine, const std::vector<float>& liveMono)
    {
        constexpr int blockSize = 512;
        juce::AudioBuffer<float> block (1, blockSize);

        for (size_t pos = 0; pos < liveMono.size();)
        {
            const auto n = (int) juce::jmin ((size_t) blockSize, liveMono.size() - pos);
            for (int i = 0; i < n; ++i)
                block.setSample (0, i, liveMono[pos + (size_t) i]);

            engine.process (block, n);
            pos += (size_t) n;

            if (! engine.isCapturing())
                break;
        }
    }
}

int main()
{
    // A known shift: the "live" capture is a slice of the reference itself,
    // taken `shiftSeconds` later than the transport-implied anchor - the
    // engine should recover that shift within a small tolerance.
    {
        const auto reference = makeReference (60.0, 1);
        constexpr double shiftSeconds = 4.0;
        constexpr double anchorSeconds = 10.0; // "transport position" when the capture starts

        omix::AlignmentEngine engine;
        engine.prepare (sampleRate);
        engine.beginAlignment (reference, anchorSeconds);

        const auto capSamples = (int) (omix::AlignmentEngine::captureSeconds * sampleRate);
        const auto startSample = (int) ((anchorSeconds + shiftSeconds) * sampleRate);

        std::vector<float> live ((size_t) capSamples);
        for (int i = 0; i < capSamples; ++i)
            live[(size_t) i] = reference.getSample (0, startSample + i);

        feed (engine, live);

        const auto result = engine.getResult();
        check (result.complete, "known-shift pass completes");
        check (result.matchFound, "known-shift pass finds a confident match");
        checkNear (result.offsetSeconds, shiftSeconds, 0.01, "recovered offset matches the known shift");
        check (result.confidence > 0.9f, "known-shift confidence reads high (got "
                                              + juce::String (result.confidence, 3) + ")");
    }

    // A negative shift (the moment already passed by the time the capture
    // started) has to resolve the same way, within the bounded lag range.
    {
        const auto reference = makeReference (60.0, 2);
        constexpr double shiftSeconds = -3.0;
        constexpr double anchorSeconds = 20.0;

        omix::AlignmentEngine engine;
        engine.prepare (sampleRate);
        engine.beginAlignment (reference, anchorSeconds);

        const auto capSamples = (int) (omix::AlignmentEngine::captureSeconds * sampleRate);
        const auto startSample = (int) ((anchorSeconds + shiftSeconds) * sampleRate);

        std::vector<float> live ((size_t) capSamples);
        for (int i = 0; i < capSamples; ++i)
            live[(size_t) i] = reference.getSample (0, startSample + i);

        feed (engine, live);

        const auto result = engine.getResult();
        check (result.matchFound, "negative-shift pass finds a confident match");
        checkNear (result.offsetSeconds, shiftSeconds, 0.01, "recovered negative offset matches the known shift");
    }

    // Uncorrelated material: independent noise against a tonal reference
    // should not clear the confidence threshold, and should not report a
    // shift as if it meant something.
    {
        const auto reference = makeReference (60.0, 3);
        constexpr double anchorSeconds = 15.0;

        omix::AlignmentEngine engine;
        engine.prepare (sampleRate);
        engine.beginAlignment (reference, anchorSeconds);

        juce::Random random (99);
        const auto capSamples = (int) (omix::AlignmentEngine::captureSeconds * sampleRate);

        std::vector<float> live ((size_t) capSamples);
        for (auto& s : live)
            s = random.nextFloat() * 2.0f - 1.0f;

        feed (engine, live);

        const auto result = engine.getResult();
        check (result.complete, "uncorrelated pass completes");
        check (! result.matchFound, "uncorrelated material does not report a confident match");
        check (result.confidence < omix::AlignmentEngine::confidenceThreshold,
               "uncorrelated confidence stays below threshold (got "
                   + juce::String (result.confidence, 3) + ")");
    }

    // A different song entirely (different, unrelated tonal material) reads
    // the same way as noise - low confidence, no spurious offset trusted.
    {
        const auto reference = makeReference (60.0, 4);
        const auto differentSong = makeReference (omix::AlignmentEngine::captureSeconds + 1.0, 500);
        constexpr double anchorSeconds = 12.0;

        omix::AlignmentEngine engine;
        engine.prepare (sampleRate);
        engine.beginAlignment (reference, anchorSeconds);

        const auto capSamples = (int) (omix::AlignmentEngine::captureSeconds * sampleRate);
        std::vector<float> live ((size_t) capSamples);
        for (int i = 0; i < capSamples; ++i)
            live[(size_t) i] = differentSong.getSample (0, i);

        feed (engine, live);

        const auto result = engine.getResult();
        check (! result.matchFound, "a different song does not report a confident match");
    }

    std::printf (failures == 0 ? "\nall alignment checks passed\n" : "\n%d alignment check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
