#include "../Source/DSP/Analysis/Spectrum/SpectrumEngine.h"

#include <cstdio>

/**
    Known sine inputs must land in the expected display point at the expected
    level, and the slope maths must match spec §3.

    Assertions only, no framework: this runs in CI as a plain exit code.
*/

namespace
{
    int failures = 0;

    void check (bool condition, const char* what)
    {
        if (! condition)
        {
            std::fprintf (stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }

    void checkClose (float actual, float expected, float tolerance, const char* what)
    {
        if (std::abs (actual - expected) > tolerance)
        {
            std::fprintf (stderr, "FAIL: %s (got %.3f, expected %.3f +/- %.3f)\n",
                          what, actual, expected, tolerance);
            ++failures;
        }
    }

    /** Index of the display point nearest a frequency. */
    int nearestPoint (float hz)
    {
        const auto proportion = std::log (hz / omix::SpectrumEngine::minHz)
                                  / std::log (omix::SpectrumEngine::maxHz / omix::SpectrumEngine::minHz);

        return juce::jlimit (0, omix::SpectrumEngine::numPoints - 1,
                             juce::roundToInt (proportion * (omix::SpectrumEngine::numPoints - 1)));
    }

    /** Runs a steady sine through the engine and returns the settled curve. */
    std::array<float, omix::SpectrumEngine::numPoints>
    analyseSine (float frequencyHz, float amplitude, double sampleRate = 48000.0)
    {
        omix::SpectrumEngine engine;
        engine.prepare (sampleRate);

        // These checks are testing the FFT/peak-detection math against known
        // tones, not the SMOOTH trim - the engine's own default (1/12 oct,
        // matching the trim knob's default position) would otherwise
        // power-average a full-scale on-bin tone against its near-silent
        // neighbour points and pull the reading down several dB (ticket
        // "Analyzer trims and readouts", regression noted on the "Spectrum
        // engine" ticket).
        engine.setSmoothingFractionOctave (0.0f);

        // Enough blocks to fill the FFT window several times over, so the
        // result is the steady state and not a partially-filled ring.
        constexpr int blockSize = 512;
        const auto numBlocks = (int) (sampleRate * 0.5 / blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        double phase = 0.0;
        const auto delta = juce::MathConstants<double>::twoPi * frequencyHz / sampleRate;

        for (int b = 0; b < numBlocks; ++b)
        {
            for (int n = 0; n < blockSize; ++n)
            {
                const auto s = amplitude * (float) std::sin (phase);
                block.setSample (0, n, s);
                block.setSample (1, n, s);
                phase += delta;
            }

            engine.process (block, blockSize);
        }

        return engine.getDisplayDb();
    }
}

int main()
{
    using Engine = omix::SpectrumEngine;

    //== Display point mapping =================================================
    checkClose (Engine::pointFrequency (0), 20.0f, 0.01f, "first point is 20 Hz");
    checkClose (Engine::pointFrequency (Engine::numPoints - 1), 20000.0f, 1.0f, "last point is 20 kHz");

    //== Slope maths: gain_dB = slope * log2(f / 1000), pivot at 1 kHz =========
    checkClose (Engine::slopeGainDb (1000.0f, 4.5f),  0.0f,  0.001f, "slope pivots at 1 kHz");
    checkClose (Engine::slopeGainDb (2000.0f, 4.5f),  4.5f,  0.001f, "slope is +4.5 dB one octave up");
    checkClose (Engine::slopeGainDb ( 500.0f, 4.5f), -4.5f,  0.001f, "slope is -4.5 dB one octave down");
    checkClose (Engine::slopeGainDb (4000.0f, 3.0f),  6.0f,  0.001f, "slope scales with octave count");
    checkClose (Engine::slopeGainDb (8000.0f, 0.0f),  0.0f,  0.001f, "zero slope is flat");

    //== Known sines land in the right bin at the right level ==================
    // On a bin centre a full-scale sine is exactly periodic in the window, so
    // the FFT bin itself reads exact. But the *display point* nearest that
    // frequency sits on its own log-spaced grid, not the FFT's linear one -
    // below ~1 kHz it reads that bin via interpolation against its immediate
    // neighbour (SpectrumEngine::performFft), so unless the point's own exact
    // bin position happens to be a whole number too, a small, real blend loss
    // is expected, bounded the same way the off-bin check below already
    // tolerates (Hann scalloping). 48 kHz / 4096 = 11.71875 Hz per bin.
    constexpr float binWidth = 48000.0f / (float) Engine::fftSize;

    for (const auto bin : { 8, 85, 427 })   // ~94 Hz, ~1 kHz, ~5 kHz
    {
        const auto hz = (float) bin * binWidth;

        const auto curve = analyseSine (hz, 1.0f);
        const auto point = nearestPoint (hz);

        checkClose (curve[(size_t) point], 0.0f, 1.0f, "full-scale sine reads 0 dBFS at its own point");

        // Two decades of separation either side must be far below the tone —
        // this is what catches a mis-mapped bin range.
        const auto below = nearestPoint (hz / 4.0f);
        const auto above = nearestPoint (hz * 4.0f);

        check (curve[(size_t) below] < -40.0f, "two octaves below the tone is quiet");
        check (curve[(size_t) above] < -40.0f, "two octaves above the tone is quiet");
    }

    //== Off-bin tones: only the Hann window's scalloping loss may be lost ====
    // Worst case for a Hann window is 1.42 dB, and it can only ever read low.
    for (const auto hz : { 100.0f, 1000.0f, 5000.0f })
    {
        const auto level = analyseSine (hz, 1.0f)[(size_t) nearestPoint (hz)];

        check (level <= 0.05f,   "an off-bin tone never reads above full scale");
        check (level >= -1.45f,  "an off-bin tone loses no more than Hann scalloping");
    }

    //== Level scales with amplitude ==========================================
    {
        const auto hz = 85.0f * binWidth;
        const auto curve = analyseSine (hz, 0.1f);   // -20 dBFS
        checkClose (curve[(size_t) nearestPoint (hz)], -20.0f, 1.0f, "-20 dBFS sine reads -20 dB");
    }

    //== Silence sits on the floor ============================================
    {
        const auto curve = analyseSine (1000.0f, 0.0f);
        check (curve[(size_t) nearestPoint (1000.0f)] <= Engine::floorDb + 0.01f, "silence reads the floor");
    }

    //== AVG WIN converges to the steady-state level ==========================
    // A short window over a steady tone should settle within a few window
    // lengths to the same level INST already reads (ticket "Analyzer trims
    // and readouts").
    {
        constexpr float sampleRate = 48000.0f;
        constexpr float hz = 85.0f * sampleRate / (float) Engine::fftSize;
        const auto point = nearestPoint (hz);

        Engine engine;
        engine.prepare (sampleRate);
        engine.setSmoothingFractionOctave (0.0f);   // isolate AVG WIN from SMOOTH, see analyseSine() above
        engine.setAverageWindowSeconds (Engine::minAverageWindowSeconds);

        constexpr int blockSize = 512;
        const auto numBlocks = (int) (sampleRate * 2.0 / blockSize);   // several window lengths

        juce::AudioBuffer<float> block (2, blockSize);
        double phase = 0.0;
        const auto delta = juce::MathConstants<double>::twoPi * hz / sampleRate;

        for (int b = 0; b < numBlocks; ++b)
        {
            for (int n = 0; n < blockSize; ++n)
            {
                const auto s = (float) std::sin (phase);
                block.setSample (0, n, s);
                block.setSample (1, n, s);
                phase += delta;
            }

            engine.process (block, blockSize);
        }

        checkClose (engine.getAveragedDb()[(size_t) point], 0.0f, 1.0f,
                   "AVG WIN converges to the full-scale sine's true level");
    }

    //== The mapping holds at another sample rate =============================
    {
        const auto hz = 85.0f * 96000.0f / (float) Engine::fftSize;
        const auto curve = analyseSine (hz, 1.0f, 96000.0);
        checkClose (curve[(size_t) nearestPoint (hz)], 0.0f, 1.0f, "level is sample-rate independent");
    }

    if (failures == 0)
        std::printf ("spectrumTest: all checks passed\n");

    return failures == 0 ? 0 : 1;
}
