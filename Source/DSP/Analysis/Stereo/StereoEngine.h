#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cmath>

namespace omix
{

/**
    Stereo field analysis for the vectorscope (spec §3, "Stereo").

    Three things come out of one pass over the block:

      - a decimated Lissajous cloud, already rotated so a mono signal draws a
        vertical line and an out-of-phase one draws a horizontal one;
      - Pearson correlation of L against R over a 300 ms window;
      - the same correlation over the band below 90 Hz, which is what the
        bass-mono readout reports.

    The 300 ms window is a one-pole running average of the three products the
    correlation needs (LL, RR, LR) rather than a literal sample buffer: same
    result to within the smoothing, no per-sample history to keep, and the
    coefficient carries the window length explicitly.

    Lives on the analysis thread. prepare() sets coefficients; process() does
    not allocate.
*/
class StereoEngine
{
public:
    /** Points published per snapshot. The cloud is a visual density estimate,
        not data — 1024 points is past the resolution of the well it draws in. */
    static constexpr int numPoints = 1024;

    struct Point { float x, y; };   // already rotated, -1..1 nominal

    struct Result
    {
        std::array<Point, numPoints> points {};
        int numValidPoints = 0;

        float correlation = 0.0f;      // -1..1 over 300 ms
        float bassCorrelation = 0.0f;  // -1..1, below 90 Hz
        float width = 0.0f;            // side/mid amplitude ratio, 1.0 == neutral
        float balance = 0.0f;          // left/right level difference, -1 (hard L) .. +1 (hard R), 0 == centered
    };

    void prepare (double sampleRateIn)
    {
        sampleRate = sampleRateIn;

        windowCoefficient = onePoleCoefficient (0.3, sampleRateIn);

        // One-pole lowpass at 90 Hz on each channel, feeding the band-limited
        // correlation. A single pole is only 6 dB/oct, but correlation is a
        // ratio of energies dominated by whatever is loudest in the band, and
        // below 90 Hz that is the bass either way.
        bassCoefficient = onePoleCoefficient (1.0 / (2.0 * juce::MathConstants<double>::pi * 90.0),
                                              sampleRateIn);

        // One published cloud spans ~50 ms of audio, so the decimation stride
        // is whatever gets numPoints samples out of that span.
        decimation = juce::jmax (1, (int) (sampleRateIn * 0.05) / numPoints);

        full = {};
        bass = {};
        balanceStats = {};
        bassStateL = bassStateR = 0.0f;
        writePos = 0;
        sinceLastPoint = 0;
    }

    /** Analysis thread. Mono-summing is deliberately absent: this is the one
        engine that needs the channels apart. */
    void process (const juce::AudioBuffer<float>& buffer, int numSamples)
    {
        if (buffer.getNumChannels() < 2)
            return; // ponytail: mono input has no stereo field to show

        const auto* left  = buffer.getReadPointer (0);
        const auto* right = buffer.getReadPointer (1);

        for (int n = 0; n < numSamples; ++n)
        {
            const auto l = left[n];
            const auto r = right[n];

            full.accumulate (l, r, windowCoefficient);
            balanceStats.accumulate(l, r, windowCoefficient);

            bassStateL += bassCoefficient * (l - bassStateL);
            bassStateR += bassCoefficient * (r - bassStateR);
            bass.accumulate (bassStateL, bassStateR, windowCoefficient);

            if (++sinceLastPoint >= decimation)
            {
                sinceLastPoint = 0;

                // 45-degree rotation: mono (L == R) points straight up, an
                // inverted pair lies flat, L and R sit on the dashed diagonals
                // of the mock.
                constexpr auto invRoot2 = 0.70710678f;
                cloud[(size_t) writePos] = { (l - r) * invRoot2, -(l + r) * invRoot2 };
                writePos = (writePos + 1) % numPoints;
                ++pointsWritten;
            }
        }
    }

    /** Analysis thread. Snapshot of the current field. */
    Result getResult() const
    {
        Result result;

        result.numValidPoints = juce::jmin (pointsWritten, numPoints);

        // Oldest first, so the view can fade the trail if it ever wants to.
        for (int i = 0; i < result.numValidPoints; ++i)
            result.points[(size_t) i] = cloud[(size_t) ((writePos + numPoints - result.numValidPoints + i) % numPoints)];

        result.correlation     = full.correlation();
        result.bassCorrelation = bass.correlation();
        result.width           = full.width();
        result.balance         = balanceStats.balance();

        return result;
    }

    /** Pearson correlation of two equal-length blocks, the definition the
        running form above converges to. Shared with the unit test so the test
        checks the engine, not a second implementation of the same maths. */
    static float correlationOf (const float* l, const float* r, int numSamples) noexcept
    {
        double ll = 0.0, rr = 0.0, lr = 0.0;

        for (int n = 0; n < numSamples; ++n)
        {
            ll += (double) l[n] * l[n];
            rr += (double) r[n] * r[n];
            lr += (double) l[n] * r[n];
        }

        const auto denominator = std::sqrt (ll * rr);
        return denominator > 1.0e-12 ? (float) (lr / denominator) : 0.0f;
    }

private:
    static float onePoleCoefficient (double timeConstantSeconds, double sampleRateIn) noexcept
    {
        return 1.0f - std::exp (-1.0f / (float) (timeConstantSeconds * sampleRateIn));
    }

    /** Running LL / RR / LR products over the smoothing window. */
    struct Products
    {
        float ll = 0.0f, rr = 0.0f, lr = 0.0f;

        void accumulate (float l, float r, float coefficient) noexcept
        {
            ll += coefficient * (l * l - ll);
            rr += coefficient * (r * r - rr);
            lr += coefficient * (l * r - lr);
        }

        float correlation() const noexcept
        {
            const auto denominator = std::sqrt (ll * rr);

            // Silence is not decorrelation: with nothing playing the ratio is
            // 0/0, and reporting 0 (rather than a wandering value) is what the
            // readout should say.
            return denominator > 1.0e-12f ? juce::jlimit (-1.0f, 1.0f, lr / denominator) : 0.0f;
        }

        /** Side over mid amplitude. Mid/side energies fall straight out of the
            same three products: M = (L+R)/2, S = (L-R)/2. */
        float width() const noexcept
        {
            const auto mid  = 0.25f * (ll + rr + 2.0f * lr);
            const auto side = 0.25f * (ll + rr - 2.0f * lr);

            return mid > 1.0e-12f ? std::sqrt (side / mid) : 0.0f;
        }
    };

    /** Running L and R power for balance calculation */
    struct BalanceStats {
        float avgL = 0.0f, avgR = 0.0f;

        void accumulate(float l, float r, float coefficient) noexcept
        {
            const auto pwrL = std::abs(l);
            const auto pwrR = std::abs(r);
            avgL += coefficient * (pwrL - avgL);
            avgR += coefficient * (pwrR - avgR);
        }

        /** Returns left/right balance: -1.0 (hard L) .. +1.0 (hard R), 0 == centered */
        float balance() const noexcept
        {
            const auto sum = avgL + avgR;
            if (sum <= 1.0e-12f) return 0.0f; // silence is balanced

            // Balance as normalized difference: (avgL - avgR) / (avgL + avgR)
            return juce::jlimit(-1.0f, 1.0f, (avgL - avgR) / sum);
        }
    };

    double sampleRate = 44100.0;
    float windowCoefficient = 0.0f, bassCoefficient = 0.0f;

    Products full, bass;
    BalanceStats balanceStats;
    float bassStateL = 0.0f, bassStateR = 0.0f;

    std::array<Point, numPoints> cloud {};
    int writePos = 0, pointsWritten = 0, sinceLastPoint = 0, decimation = 1;
};

} // namespace omix

