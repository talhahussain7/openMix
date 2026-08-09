#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace omix
{

/**
    FFT analysis for the main analyzer scope (spec §3, "Spectrum").

    4096-point FFT, Hann window, 75% overlap (hop 1024), magnitudes grouped
    into ~360 log-spaced display points spanning 20 Hz – 20 kHz.

    Slope tilt is deliberately *not* applied here. The engine publishes raw
    dBFS per display point; the view adds `slope * log2(f/1000)` when it draws,
    so changing the slope control re-tilts the existing curve instantly instead
    of waiting for the analysis to catch up (spec §2, `SpectrumEngine`).

    Lives on the analysis thread. prepare() allocates; process() does not.
*/
class SpectrumEngine
{
public:
    static constexpr int fftOrder  = 12;
    static constexpr int fftSize   = 1 << fftOrder;
    static constexpr int hopSize   = fftSize / 4;   // 75% overlap
    static constexpr int numPoints = 360;

    static constexpr float minHz = 20.0f;
    static constexpr float maxHz = 20000.0f;
    static constexpr float floorDb = -100.0f;

    // RANGE trim bounds (spec-adjacent, the HTML mock's own knob range) and
    // AVG WIN bounds (spec §3) - the single source of truth `SpectrumView`/
    // `SpectrumView.h`/`PluginEditor.cpp` all clamp against, instead of each
    // repeating the same magic numbers.
    static constexpr float minDisplayRangeDb = 60.0f;
    static constexpr float maxDisplayRangeDb = 120.0f;
    static constexpr double minAverageWindowSeconds = 0.5;
    static constexpr double maxAverageWindowSeconds = 10.0;

    // Analyzer trims (PluginEditor's SMOOTH/RANGE/AVG WIN footer knobs): the
    // 0-1 drag proportion <-> DSP value mappings live beside the bounds and
    // denominators above rather than in the editor, so a bounds change can't
    // drift out of sync with the knob that drives it. SMOOTH steps through
    // fixed fractional-octave denominators rather than sweeping continuously
    // - a "1/12.7 octave" reading would be precision with nothing behind it.
    static constexpr int smoothOctaveOptions[] { 3, 6, 12, 24, 48 };

    static int smoothOctaveDenominatorFor (float proportion) noexcept
    {
        const auto index = juce::roundToInt (juce::jlimit (0.0f, 1.0f, proportion) * 4.0f);
        return smoothOctaveOptions[(size_t) juce::jlimit (0, (int) std::size (smoothOctaveOptions) - 1, index)];
    }

    static float smoothFractionOctaveFor (float proportion) noexcept
    {
        return 1.0f / (float) smoothOctaveDenominatorFor (proportion);
    }

    static juce::String smoothOctaveLabel (float proportion)
    {
        return "1/" + juce::String (smoothOctaveDenominatorFor (proportion)) + " oct";
    }

    static float rangeDbFor (float proportion) noexcept
    {
        return minDisplayRangeDb
             + juce::jlimit (0.0f, 1.0f, proportion) * (maxDisplayRangeDb - minDisplayRangeDb);
    }

    static float averageWindowSecondsFor (float proportion) noexcept
    {
        return (float) minAverageWindowSeconds
             + juce::jlimit (0.0f, 1.0f, proportion) * (float) (maxAverageWindowSeconds - minAverageWindowSeconds);
    }

    /** Centre frequency of display point i, log-spaced across the display range. */
    static float pointFrequency (int i) noexcept
    {
        return minHz * std::pow (maxHz / minHz, (float) i / (float) (numPoints - 1));
    }

    /** Slope tilt of spec §3: `gain_dB = slope * log2(f / 1000)`, pivot at 1 kHz. */
    static float slopeGainDb (float frequencyHz, float slopeDbPerOctave) noexcept
    {
        return slopeDbPerOctave * std::log2 (frequencyHz / 1000.0f);
    }

    void prepare (double sampleRateIn)
    {
        sampleRate = sampleRateIn;

        ring.assign ((size_t) fftSize, 0.0f);
        fftData.assign ((size_t) fftSize * 2, 0.0f);
        writePos = 0;
        samplesSinceFft = 0;

        window.resize ((size_t) fftSize);
        windowSum = 0.0f;
        for (int n = 0; n < fftSize; ++n)
        {
            window[(size_t) n] = 0.5f * (1.0f - std::cos (juce::MathConstants<float>::twoPi
                                                            * (float) n / (float) (fftSize - 1)));
            windowSum += window[(size_t) n];
        }

        // Each display point owns the FFT bins whose frequencies fall inside its
        // half-geometric-step neighbourhood. Below a few hundred Hz that is a
        // single bin (the FFT is coarser than the display); up top it is dozens.
        const auto halfStep = std::pow (maxHz / minHz, 0.5f / (float) (numPoints - 1));
        const auto binsPerHz = (float) fftSize / (float) sampleRate;

        for (int i = 0; i < numPoints; ++i)
        {
            const auto centre = pointFrequency (i);
            auto lo = juce::roundToInt (centre / halfStep * binsPerHz);
            auto hi = juce::roundToInt (centre * halfStep * binsPerHz);

            lo = juce::jlimit (1, fftSize / 2 - 1, lo);
            hi = juce::jlimit (lo, fftSize / 2 - 1, hi);

            binRanges[(size_t) i] = { lo, hi };
        }

        displayDb.fill (floorDb);
        averagedDb.fill (floorDb);
        averagedPower.fill (0.0f);

        // Release smoothing runs once per hop, not once per sample, so each
        // point's ramp is configured at the hop rate rather than the sample
        // rate; ~150 ms release, matching the old hand-rolled coefficient.
        const auto hopRate = (double) sampleRate / (double) hopSize;
        for (auto& sm : releaseSmoothed)
        {
            sm.reset (hopRate, 0.15);
            sm.setCurrentAndTargetValue (floorDb);
        }

        // Both the frequency-domain smoothing (SMOOTH) and the time-domain
        // averaging (AVG WIN) are expressed in octaves/seconds, not points/
        // hops, so this is the one conversion both of them go through.
        pointsPerOctave = (double) (numPoints - 1) / (std::log2 ((double) maxHz / (double) minHz));
    }

    /** Ticket "Analyzer trims and readouts": fractional-octave smoothing
        applied to both curves before either the instantaneous or the
        energy-averaged view is updated, so AVG and INST read the same
        smoothed data and the mix-vs-reference comparison stays meaningful.
        0 disables smoothing. */
    void setSmoothingFractionOctave (float fractionOctave) noexcept
    {
        smoothingFractionOctave.store (juce::jmax (0.0f, fractionOctave), std::memory_order_relaxed);
    }

    /** AVG WIN, spec §3: 0.5-10 s, energy-averaged (power domain), not
        dB-averaged. */
    void setAverageWindowSeconds (double seconds) noexcept
    {
        averageWindowSeconds.store (juce::jlimit (minAverageWindowSeconds, maxAverageWindowSeconds, seconds), std::memory_order_relaxed);
    }

    /** Analysis thread. Mono-sums the block into the ring and runs an FFT every
        hop. No allocation, no locking. */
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
            writePos = (writePos + 1) % fftSize;

            if (++samplesSinceFft >= hopSize)
            {
                samplesSinceFft = 0;
                performFft();
            }
        }
    }

    /** Instantaneous dBFS per display point (fast attack, ~150 ms release),
        smoothed per the SMOOTH trim. No slope applied. Analysis thread. */
    const std::array<float, numPoints>& getDisplayDb() const noexcept { return displayDb; }

    /** Energy-averaged dBFS per display point over the AVG WIN window,
        smoothed per the SMOOTH trim. No slope applied. Analysis thread. */
    const std::array<float, numPoints>& getAveragedDb() const noexcept { return averagedDb; }

private:
    void performFft()
    {
        // Oldest sample first, windowed on the way in.
        for (int n = 0; n < fftSize; ++n)
            fftData[(size_t) n] = ring[(size_t) ((writePos + n) % fftSize)] * window[(size_t) n];

        std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

        // A full-scale sine reads 0 dBFS: its energy sits in one bin at
        // amplitude/2 * sum(window), so undo both factors.
        const auto normalise = 2.0f / windowSum;

        std::array<float, numPoints> rawDb;

        for (int i = 0; i < numPoints; ++i)
        {
            const auto [lo, hi] = binRanges[(size_t) i];

            // Peak, not mean, across the bins in the point's range: a mean
            // buries narrow tones under the noise floor either side of them,
            // and the top of the display is where a tone matters most.
            float peak = 0.0f;
            for (int b = lo; b <= hi; ++b)
                peak = juce::jmax (peak, fftData[(size_t) b]);

            rawDb[(size_t) i] = juce::Decibels::gainToDecibels (peak * normalise, floorDb);
        }

        const auto smoothedDb = smooth (rawDb, smoothingFractionOctave.load (std::memory_order_relaxed));

        const auto hopSeconds = (double) hopSize / sampleRate;
        const auto averageAlpha = 1.0 - std::exp (-hopSeconds
                                                     / juce::jmax (0.001, averageWindowSeconds.load (std::memory_order_relaxed)));

        for (int i = 0; i < numPoints; ++i)
        {
            const auto db = smoothedDb[(size_t) i];

            // Instant attack, ~150 ms release. Attack has to be instant or a
            // transient never reaches its true height on the display; the
            // release is what stops the curve flickering between frames.
            auto& sm = releaseSmoothed[(size_t) i];
            if (db >= sm.getCurrentValue())
                sm.setCurrentAndTargetValue (db);
            else
                sm.setTargetValue (db);
            displayDb[(size_t) i] = sm.getNextValue();

            // AVG WIN: an exponential moving average in power (energy), not
            // dB, per spec §3 - averaging in dB would under-count how loud a
            // fluctuating level actually sounds, since dB compresses level
            // differences logarithmically before the mean is taken.
            const auto power = std::pow (juce::Decibels::decibelsToGain (db), 2.0f);
            auto& averagePower = averagedPower[(size_t) i];
            averagePower += (float) averageAlpha * (power - averagePower);
            averagedDb[(size_t) i] = juce::Decibels::gainToDecibels (std::sqrt (averagePower), floorDb);
        }
    }

    /** Fractional-octave smoothing across neighbouring display points,
        averaged in power so a wide window doesn't just report the loudest
        point in it. 0 returns the input unchanged. */
    std::array<float, numPoints> smooth (const std::array<float, numPoints>& rawDb, float fractionOctave) const
    {
        const auto halfWidthPoints = juce::roundToInt (fractionOctave * 0.5 * pointsPerOctave);

        if (halfWidthPoints <= 0)
            return rawDb;

        std::array<float, numPoints> result;

        for (int i = 0; i < numPoints; ++i)
        {
            const auto lo = juce::jmax (0, i - halfWidthPoints);
            const auto hi = juce::jmin (numPoints - 1, i + halfWidthPoints);

            float sumPower = 0.0f;
            for (int j = lo; j <= hi; ++j)
                sumPower += std::pow (juce::Decibels::decibelsToGain (rawDb[(size_t) j]), 2.0f);

            result[(size_t) i] = juce::Decibels::gainToDecibels (std::sqrt (sumPower / (float) (hi - lo + 1)), floorDb);
        }

        return result;
    }

    double sampleRate = 44100.0;

    juce::dsp::FFT fft { fftOrder };

    std::vector<float> ring, fftData, window;
    float windowSum = 0.0f;
    int writePos = 0, samplesSinceFft = 0;

    struct BinRange { int lo, hi; };
    std::array<BinRange, numPoints> binRanges {};

    std::array<float, numPoints> displayDb;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, numPoints> releaseSmoothed;

    // AVG WIN and SMOOTH (ticket "Analyzer trims and readouts"): written from
    // the message thread, read here on the analysis thread every hop, so
    // they're atomics rather than plain doubles a torn read could catch
    // mid-update.
    std::atomic<double> averageWindowSeconds { 3.0 };
    std::atomic<float> smoothingFractionOctave { 1.0f / 12.0f };

    double pointsPerOctave = 1.0;                    // set in prepare()
    std::array<float, numPoints> averagedDb;
    std::array<float, numPoints> averagedPower {};   // linear power, analysis-thread only
};

/**
    A captured target curve (spec §3, "Capture curve") — raw dBFS per display
    point, in the same shape the engine publishes, so the view can tilt it with
    the same slope maths it uses for everything else.

    Message thread only. Empty until something is captured into it; a target of
    all-floor and "no target at all" are different states and the view draws
    them differently.
*/
struct TargetCurve
{
    std::array<float, SpectrumEngine::numPoints> db;
    bool captured = false;

    TargetCurve() { db.fill (SpectrumEngine::floorDb); }

    void capture (const std::array<float, SpectrumEngine::numPoints>& source)
    {
        db = source;
        captured = true;
    }
};

} // namespace omix
