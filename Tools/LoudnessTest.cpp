#include "../Source/DSP/Analysis/Loudness/LoudnessEngine.h"

#include <cstdio>

/**
    EBU Tech 3341 compliance checks for LoudnessEngine.

    The `seq-3341-*` WAVs are not in the repo — they are a separate download and
    would be the largest thing in it by two orders of magnitude. Every case used
    here is a *generated* signal, and Tech 3341 defines them by construction
    (frequency, level, and segment durations) rather than by file content, so
    synthesising them tests the same thing the files do. The tolerance is the
    standard's own: ±0.1 LU.

    Case 6 (5.1 channel weighting) is the one case that cannot be reproduced
    here, because openMix analyses stereo only.
*/

namespace
{
    int failures = 0;

    void checkClose (float actual, float expected, float tolerance, const char* what)
    {
        if (! (std::abs (actual - expected) <= tolerance))
        {
            std::fprintf (stderr, "FAIL: %s (got %.3f, expected %.3f +/- %.3f)\n",
                          what, actual, expected, tolerance);
            ++failures;
        }
    }

    void check (bool condition, const char* what)
    {
        if (! condition)
        {
            std::fprintf (stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }

    constexpr double sampleRate = 48000.0;

    struct Segment { double seconds; float dbfs; };

    /** A 1 kHz stereo sine at the given levels, run through the engine one
        512-sample block at a time. −200 dBFS means digital silence. */
    omix::LoudnessEngine::Result analyse (const std::vector<Segment>& segments,
                                          float frequencyHz = 1000.0f)
    {
        constexpr int blockSize = 512;

        omix::LoudnessEngine engine;
        engine.prepare (sampleRate, 2, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        double phase = 0.0;
        const auto delta = juce::MathConstants<double>::twoPi * frequencyHz / sampleRate;

        for (const auto& segment : segments)
        {
            const auto amplitude = segment.dbfs <= -200.0f
                                     ? 0.0f
                                     : juce::Decibels::decibelsToGain (segment.dbfs);

            auto remaining = (int) std::llround (segment.seconds * sampleRate);

            while (remaining > 0)
            {
                const auto n = juce::jmin (blockSize, remaining);

                for (int i = 0; i < n; ++i)
                {
                    const auto s = amplitude * (float) std::sin (phase);
                    block.setSample (0, i, s);
                    block.setSample (1, i, s);
                    phase += delta;
                }

                engine.process (block, n);
                remaining -= n;
            }
        }

        return engine.getResult();
    }

    /** The true-peak signals of 3341 cases 15-23: a tone at an exact fraction
        of the sample rate, at a stated phase, tapered 10 ms either end so the
        start and stop of the burst cannot themselves ring the measurement. */
    omix::LoudnessEngine::Result analyseTruePeak (float frequencyHz, float phaseDegrees, float amplitude)
    {
        constexpr int blockSize = 512;
        constexpr double seconds = 2.0;

        omix::LoudnessEngine engine;
        engine.prepare (sampleRate, 2, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);

        const auto total = (int) std::llround (seconds * sampleRate);
        const auto fadeSamples = (int) std::llround (0.01 * sampleRate);
        const auto phase = juce::degreesToRadians ((double) phaseDegrees);
        const auto delta = juce::MathConstants<double>::twoPi * frequencyHz / sampleRate;

        for (int start = 0; start < total; start += blockSize)
        {
            const auto n = juce::jmin (blockSize, total - start);

            for (int i = 0; i < n; ++i)
            {
                const auto index = start + i;

                const auto fade = (float) juce::jmin (1.0,
                                                      (double) juce::jmin (index, total - 1 - index)
                                                        / (double) fadeSamples);

                const auto s = amplitude * fade * (float) std::sin (delta * index + phase);
                block.setSample (0, i, s);
                block.setSample (1, i, s);
            }

            engine.process (block, n);
        }

        return engine.getResult();
    }
}

int main()
{
    //== 3341 case 1: stereo 1 kHz sine at −23 dBFS reads −23 LUFS ============
    // This one line validates the whole chain at once: get the K-weighting,
    // the −0.691 offset or the channel summing wrong and it moves.
    {
        const auto r = analyse ({ { 20.0, -23.0f } });
        checkClose (r.momentaryLufs,  -23.0f, 0.1f, "case 1: momentary is -23 LUFS");
        checkClose (r.shortTermLufs,  -23.0f, 0.1f, "case 1: short-term is -23 LUFS");
        checkClose (r.integratedLufs, -23.0f, 0.1f, "case 1: integrated is -23 LUFS");
    }

    //== 3341 case 2: the same at −33 dBFS ===================================
    {
        const auto r = analyse ({ { 20.0, -33.0f } });
        checkClose (r.momentaryLufs,  -33.0f, 0.1f, "case 2: momentary is -33 LUFS");
        checkClose (r.shortTermLufs,  -33.0f, 0.1f, "case 2: short-term is -33 LUFS");
        checkClose (r.integratedLufs, -33.0f, 0.1f, "case 2: integrated is -33 LUFS");
    }

    //== 3341 case 3: 10 s −36, 60 s −23, 10 s −36 -> integrated −23 ==========
    // The relative gate has to discard the quiet ends.
    {
        const auto r = analyse ({ { 10.0, -36.0f }, { 60.0, -23.0f }, { 10.0, -36.0f } });
        checkClose (r.integratedLufs, -23.0f, 0.1f, "case 3: relative gate discards the quiet segments");
    }

    //== 3341 case 4: −72 either end -> the absolute gate must hold ===========
    {
        const auto r = analyse ({ { 10.0, -72.0f }, { 10.0, -36.0f }, { 60.0, -23.0f },
                                  { 10.0, -36.0f }, { 10.0, -72.0f } });
        checkClose (r.integratedLufs, -23.0f, 0.1f, "case 4: absolute gate discards the -72 dBFS segments");
    }

    //== 3341 case 5: −26 / −20 / −26 -> integrated −23 ======================
    {
        const auto r = analyse ({ { 20.0, -26.0f }, { 20.1, -20.0f }, { 20.0, -26.0f } });
        checkClose (r.integratedLufs, -23.0f, 0.1f, "case 5: mixed levels integrate to -23 LUFS");
    }

    //== Loudness range, EBU Tech 3342 case 1: 10 LU spread ==================
    // 20 s at −20 LUFS then 20 s at −30 LUFS is an LRA of 10 LU.
    {
        const auto r = analyse ({ { 20.0, -20.0f }, { 20.0, -30.0f } });
        checkClose (r.loudnessRange, 10.0f, 1.0f, "3342 case 1: loudness range is 10 LU");
    }

    //== 3341 cases 15-19: true peak =========================================
    // Tones placed so the samples straddle the real peak rather than landing
    // on it. Case 16 in particular reads -9 dBFS at the samples and -6 dBTP
    // between them, which is the whole point of the measurement.
    {
        const struct { float divisor; float phaseDegrees; float amplitude; float expected; const char* what; } cases[]
        {
            { 4.0f,  0.0f, 0.50f, -6.0f, "case 15: fs/4 at phase 0 is -6 dBTP" },
            { 4.0f, 45.0f, 0.50f, -6.0f, "case 16: fs/4 at phase 45 is -6 dBTP" },
            { 6.0f, 60.0f, 0.50f, -6.0f, "case 17: fs/6 at phase 60 is -6 dBTP" },
            { 8.0f, 67.5f, 0.50f, -6.0f, "case 18: fs/8 at phase 67.5 is -6 dBTP" },
            { 4.0f, 45.0f, 1.41f, +3.0f, "case 19: fs/4 over full scale is +3 dBTP" }
        };

        for (const auto& c : cases)
        {
            const auto r = analyseTruePeak ((float) (sampleRate / c.divisor), c.phaseDegrees, c.amplitude);

            // The standard's tolerance is asymmetric: +0.2 / -0.4 dBTP.
            check (r.truePeakDb <= c.expected + 0.2f && r.truePeakDb >= c.expected - 0.4f, c.what);
            check (r.truePeakDb >= r.samplePeakDb - 0.01f, "true peak is never below sample peak");
        }
    }

    //== PLR = true peak − integrated =========================================
    {
        const auto r = analyse ({ { 20.0, -23.0f } });
        checkClose (r.plr, r.truePeakDb - r.integratedLufs, 0.001f, "PLR is true peak minus integrated");
    }

    //== Crest = peak − RMS: a sine is 3.01 dB ===============================
    {
        const auto r = analyse ({ { 5.0, -12.0f } });
        checkClose (r.crest, 3.01f, 0.2f, "crest of a sine is 3.01 dB");
    }

    //== Silence never invents a reading =====================================
    {
        const auto r = analyse ({ { 5.0, -200.0f } });
        check (r.integratedLufs <= omix::LoudnessEngine::silence, "silence has no integrated loudness");
    }

    //== The measurement is sample-rate independent ==========================
    // Same signal, 44.1 kHz: the K-weighting is designed per rate, so this
    // catches coefficients that were only ever right at 48 kHz.
    {
        constexpr int blockSize = 512;

        omix::LoudnessEngine engine;
        engine.prepare (44100.0, 2, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        double phase = 0.0;
        const auto delta = juce::MathConstants<double>::twoPi * 1000.0 / 44100.0;
        const auto amplitude = juce::Decibels::decibelsToGain (-23.0f);

        for (int b = 0; b < (int) (44100.0 * 20.0 / blockSize); ++b)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto s = amplitude * (float) std::sin (phase);
                block.setSample (0, i, s);
                block.setSample (1, i, s);
                phase += delta;
            }

            engine.process (block, blockSize);
        }

        checkClose (engine.getResult().integratedLufs, -23.0f, 0.1f,
                    "integrated is -23 LUFS at 44.1 kHz too");
    }

    if (failures == 0)
        std::printf ("loudnessTest: all checks passed\n");

    return failures == 0 ? 0 : 1;
}
