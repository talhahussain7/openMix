#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace omix
{

/**
    ITU-R BS.1770-4 / EBU R128 loudness (spec §3, "Loudness").

    Momentary (400 ms), short-term (3 s), gated integrated LUFS, loudness range,
    sample peak, true peak, PLR and crest — everything the footer reads out.

    The whole measurement is built on 100 ms sub-blocks: momentary is the last
    4 of them, short-term the last 30, and the integrated gating blocks are the
    400 ms windows that fall out of the same ring at 100 ms intervals, which is
    exactly the 75% overlap BS.1770-4 asks for.

    Lives on the analysis thread. prepare() allocates; process() only allocates
    when the integrated block list grows past its reservation (about an hour of
    audio), and never on the audio thread.
*/
class LoudnessEngine
{
public:
    /** Loudness below this reads as "no measurement yet" rather than a number:
        the absolute gate of BS.1770-4 sits at −70 LUFS, so anything under it
        has, by definition, not been measured. */
    static constexpr float silence = -200.0f;

    struct Result
    {
        float momentaryLufs  = silence;
        float shortTermLufs  = silence;
        float integratedLufs = silence;
        float loudnessRange  = 0.0f;
        float samplePeakDb   = -100.0f;
        float truePeakDb     = -100.0f;
        float plr            = 0.0f;   // true peak − integrated
        float psr            = 0.0f;   // true peak − short-term (added)
        float crest          = 0.0f;   // peak − RMS over 1 s
    };

    void prepare (double sampleRateIn, int numChannelsIn, int maximumBlockSize)
    {
        numChannels  = juce::jmax (1, numChannelsIn);
        subBlockSize = juce::roundToInt (sampleRateIn * 0.1);   // 100 ms

        filters.assign ((size_t) numChannels, KWeighting {});
        for (auto& f : filters)
            f.design (sampleRateIn);

        weightedRing.assign ((size_t) (shortTermSubBlocks * numChannels), 0.0);
        rawRing.assign ((size_t) crestSubBlocks, 0.0);
        rawPeakRing.assign ((size_t) crestSubBlocks, 0.0);

        weightedAccumulator.assign ((size_t) numChannels, 0.0);
        rawAccumulator = 0.0;
        rawPeak = 0.0;

        subBlockPos = 0;
        subBlocksFilled = 0;

        gatingBlocks.clear();
        gatingBlocks.reserve (36000);        // ~1 hour at one block per 100 ms
        gatingLoudness.clear();
        gatingLoudness.reserve (36000);
        shortTermHistory.clear();
        shortTermHistory.reserve (36000);
        shortTermLoudness.clear();
        shortTermLoudness.reserve (36000);

        absoluteGateSum = 0.0;
        absoluteGateCount = 0;
        rangeGateSum = 0.0;
        rangeGateCount = 0;

        // 4× oversampling for true peak (spec §3). JUCE's half-band equiripple
        // pair rather than the exact FIR table of BS.1770-4 Annex 2 — the same
        // 4× polyphase construction, and comfortably inside the ±0.4 dB the
        // standard allows for the measurement.
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
                          (size_t) numChannels, 2,
                          juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                          true, false);

        peakChunkSize = juce::jmax (256, maximumBlockSize);
        oversampler->initProcessing ((size_t) peakChunkSize);
        oversampler->reset();

        result = Result {};
    }

    /** Analysis thread. */
    void process (const juce::AudioBuffer<float>& buffer, int numSamples)
    {
        if (filters.empty() || subBlockSize <= 0)
            return;

        measureTruePeak (buffer, numSamples);

        const auto channelsToRead = juce::jmin (numChannels, buffer.getNumChannels());

        for (int n = 0; n < numSamples; ++n)
        {
            for (int ch = 0; ch < channelsToRead; ++ch)
            {
                const auto raw = (double) buffer.getSample (ch, n);
                const auto weighted = filters[(size_t) ch].process (raw);

                weightedAccumulator[(size_t) ch] += weighted * weighted;
                rawAccumulator += raw * raw;
                rawPeak = juce::jmax (rawPeak, std::abs (raw));
            }

            if (++subBlockPos >= subBlockSize)
                finishSubBlock();
        }
    }

    const Result& getResult() const noexcept { return result; }

    /** Loudness of one gating block, BS.1770-4 §2.1: `−0.691 + 10 log10(Σ G_i z_i)`.
        G is 1.0 for left and right, which is all openMix analyses. */
    static double blockLoudness (double weightedEnergySum) noexcept
    {
        return weightedEnergySum > 0.0 ? -0.691 + 10.0 * std::log10 (weightedEnergySum)
                                       : (double) silence;
    }

private:
    static constexpr int momentarySubBlocks = 4;    // 400 ms
    static constexpr int shortTermSubBlocks = 30;   // 3 s
    static constexpr int crestSubBlocks     = 10;   // 1 s

    //==========================================================================
    /** The two-stage K-weighting of BS.1770-4: a high-shelf followed by a
        high-pass. The standard tabulates coefficients at 48 kHz only, so they
        are designed here from the shelf/pass parameters those coefficients
        encode — otherwise every other sample rate would measure wrong. */
    struct KWeighting
    {
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

            double process (double x) noexcept
            {
                const auto y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = x;
                y2 = y1; y1 = y;
                return y;
            }
        };

        Biquad shelf, highPass;

        void design (double sampleRate)
        {
            {
                // Stage 1: +4 dB high-shelf at ~1681 Hz (the head model).
                constexpr double f0 = 1681.974450955533;
                constexpr double G  = 3.999843853973347;
                constexpr double Q  = 0.7071752369554196;

                const auto K  = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
                const auto Vh = std::pow (10.0, G / 20.0);
                const auto Vb = std::pow (Vh, 0.4996667741545416);
                const auto a0 = 1.0 + K / Q + K * K;

                shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
                shelf.b1 = 2.0 * (K * K - Vh) / a0;
                shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
                shelf.a1 = 2.0 * (K * K - 1.0) / a0;
                shelf.a2 = (1.0 - K / Q + K * K) / a0;
            }

            {
                // Stage 2: high-pass at ~38 Hz (the RLB curve).
                constexpr double f0 = 38.13547087602444;
                constexpr double Q  = 0.5003270373238773;

                const auto K  = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
                const auto a0 = 1.0 + K / Q + K * K;

                highPass.b0 = 1.0;
                highPass.b1 = -2.0;
                highPass.b2 = 1.0;
                highPass.a1 = 2.0 * (K * K - 1.0) / a0;
                highPass.a2 = (1.0 - K / Q + K * K) / a0;
            }
        }

        double process (double x) noexcept { return highPass.process (shelf.process (x)); }
    };

    //==========================================================================
    void finishSubBlock()
    {
        const auto slot = (size_t) (subBlocksFilled % shortTermSubBlocks);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            weightedRing[slot * (size_t) numChannels + (size_t) ch]
                = weightedAccumulator[(size_t) ch] / (double) subBlockSize;

            weightedAccumulator[(size_t) ch] = 0.0;
        }

        const auto crestSlot = (size_t) (subBlocksFilled % crestSubBlocks);
        rawRing[crestSlot]     = rawAccumulator / (double) (subBlockSize * numChannels);
        rawPeakRing[crestSlot] = rawPeak;

        rawAccumulator = 0.0;
        rawPeak = 0.0;

        ++subBlocksFilled;
        subBlockPos = 0;

        updateMeasurements();
    }

    /** Mean weighted energy over the last n sub-blocks, summed across channels —
        the `Σ G_i z_i` of the loudness formula for that window. */
    double windowEnergy (int numSubBlocks) const
    {
        double total = 0.0;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            double sum = 0.0;

            for (int i = 0; i < numSubBlocks; ++i)
            {
                const auto slot = (size_t) ((subBlocksFilled - 1 - i + shortTermSubBlocks * 2)
                                               % shortTermSubBlocks);
                sum += weightedRing[slot * (size_t) numChannels + (size_t) ch];
            }

            total += sum / (double) numSubBlocks;
        }

        return total;
    }

    void updateMeasurements()
    {
        if (subBlocksFilled >= momentarySubBlocks)
        {
            const auto energy = windowEnergy (momentarySubBlocks);
            result.momentaryLufs = (float) blockLoudness (energy);

            // The same 400 ms window, taken every 100 ms, is the gating block
            // series the integrated measurement runs over.
            const auto loudness = blockLoudness (energy);
            gatingBlocks.push_back (energy);
            gatingLoudness.push_back (loudness);

            // The absolute-gate pass never changes once a block is added -
            // a block's own loudness is fixed - so the running sum/count
            // below replaces what would otherwise be a rescan of the whole
            // (session-length, unbounded) gatingBlocks history every 100 ms.
            constexpr double absoluteGate = -70.0;
            if (loudness > absoluteGate)
            {
                absoluteGateSum += energy;
                ++absoluteGateCount;
            }

            updateIntegrated();
        }

        if (subBlocksFilled >= shortTermSubBlocks)
        {
            const auto energy = windowEnergy (shortTermSubBlocks);
            const auto loudness = blockLoudness (energy);
            result.shortTermLufs = (float) loudness;

            shortTermHistory.push_back (energy);
            shortTermLoudness.push_back (loudness);

            constexpr double rangeAbsoluteGate = -70.0;
            if (loudness > rangeAbsoluteGate)
            {
                rangeGateSum += energy;
                ++rangeGateCount;
            }

            result.loudnessRange = (float) computeLoudnessRange();

            // Calculate PSR when short-term loudness exists
            result.psr = result.truePeakDb - result.shortTermLufs;
        }

        updateCrest();
    }

    /** Integrated loudness, BS.1770-4 §2.2: absolute gate at −70 LUFS, then a
        relative gate 10 LU below the mean of what survived it. */
    void updateIntegrated()
    {
        constexpr double absoluteGate = -70.0;

        if (absoluteGateCount == 0)
        {
            result.integratedLufs = silence;
            return;
        }

        const auto relativeGate = blockLoudness (absoluteGateSum / absoluteGateCount) - 10.0;

        // The relative gate moves every block, so which blocks pass it can't
        // be tracked incrementally the way the absolute-gate pass above is -
        // this still rescans the full history. Cached loudness at least
        // skips a log10 per block; a bucketed/histogram gate would be the
        // next step if this shows up in a profile.
        double gatedSum = 0.0;
        int gatedCount = 0;

        for (size_t i = 0; i < gatingBlocks.size(); ++i)
        {
            const auto loudness = gatingLoudness[i];

            if (loudness > absoluteGate && loudness > relativeGate)
            {
                gatedSum += gatingBlocks[i];
                ++gatedCount;
            }
        }

        result.integratedLufs = gatedCount > 0 ? (float) blockLoudness (gatedSum / gatedCount)
                                               : silence;

        result.plr = result.integratedLufs > silence ? result.truePeakDb - result.integratedLufs
                                                     : 0.0f;
    }

    /** Loudness range, EBU Tech 3342: short-term blocks, absolute gate at −70
        and a relative gate 20 LU down, then the 10th to 95th percentile spread. */
    double computeLoudnessRange()
    {
        constexpr double absoluteGate = -70.0;

        // Absolute-gate membership is fixed per block, same reasoning as
        // updateIntegrated()'s running sum, so this is O(1) rather than a
        // rescan of the whole (session-length) shortTermHistory.
        if (rangeGateCount == 0)
            return 0.0;

        const auto relativeGate = blockLoudness (rangeGateSum / rangeGateCount) - 20.0;

        // The relative gate still needs a full pass to know which blocks
        // pass it, and the percentile needs a full sort - both O(n) with
        // session length. Cached loudness at least skips the log10 per
        // block; an order-statistics structure would be the next step if
        // this shows up in a profile.
        percentileScratch.clear();

        for (size_t i = 0; i < shortTermHistory.size(); ++i)
        {
            const auto loudness = shortTermLoudness[i];

            if (loudness > absoluteGate && loudness > relativeGate)
                percentileScratch.push_back (loudness);
        }

        if (percentileScratch.size() < 2)
            return 0.0;

        std::sort (percentileScratch.begin(), percentileScratch.end());

        const auto at = [this] (double fraction)
        {
            const auto index = (size_t) juce::jlimit (0, (int) percentileScratch.size() - 1,
                                                      (int) std::round (fraction * (double) (percentileScratch.size() - 1)));
            return percentileScratch[index];
        };

        return at (0.95) - at (0.10);
    }

    void updateCrest()
    {
        const auto blocks = juce::jmin (subBlocksFilled, crestSubBlocks);
        if (blocks <= 0)
            return;

        double meanSquare = 0.0;
        double peak = 0.0;

        for (int i = 0; i < blocks; ++i)
        {
            meanSquare += rawRing[(size_t) i];
            peak = juce::jmax (peak, rawPeakRing[(size_t) i]);
        }

        meanSquare /= (double) blocks;

        const auto peakDb = juce::Decibels::gainToDecibels ((float) peak, -100.0f);
        const auto rmsDb  = juce::Decibels::gainToDecibels ((float) std::sqrt (meanSquare), -100.0f);

        result.crest = peakDb - rmsDb;
    }

    /** Sample peak and 4× oversampled true peak, both held for the session:
        PLR is defined against the loudest moment, not the current one. */
    void measureTruePeak (const juce::AudioBuffer<float>& buffer, int numSamples)
    {
        for (int ch = 0; ch < juce::jmin (numChannels, buffer.getNumChannels()); ++ch)
            result.samplePeakDb = juce::jmax (result.samplePeakDb,
                                              juce::Decibels::gainToDecibels (buffer.getMagnitude (ch, 0, numSamples),
                                                                              -100.0f));

        for (int offset = 0; offset < numSamples; offset += peakChunkSize)
        {
            const auto chunk = juce::jmin (peakChunkSize, numSamples - offset);

            juce::dsp::AudioBlock<const float> block (buffer);
            auto upsampled = oversampler->processSamplesUp (block.getSubsetChannelBlock (0, (size_t) numChannels)
                                                                 .getSubBlock ((size_t) offset, (size_t) chunk));

            float peak = 0.0f;

            for (size_t ch = 0; ch < upsampled.getNumChannels(); ++ch)
                for (size_t i = 0; i < upsampled.getNumSamples(); ++i)
                    peak = juce::jmax (peak, std::abs (upsampled.getSample ((int) ch, (int) i)));

            result.truePeakDb = juce::jmax (result.truePeakDb,
                                            juce::Decibels::gainToDecibels (peak, -100.0f));
        }
    }

    int numChannels = 2;
    int subBlockSize = 4800;
    int subBlockPos = 0;
    int subBlocksFilled = 0;
    int peakChunkSize = 512;

    std::vector<KWeighting> filters;
    std::vector<double> weightedAccumulator;
    double rawAccumulator = 0.0, rawPeak = 0.0;

    std::vector<double> weightedRing;                 // 3 s of per-channel mean squares
    std::vector<double> rawRing, rawPeakRing;         // 1 s, unweighted, for crest

    std::vector<double> gatingBlocks, shortTermHistory, percentileScratch;
    std::vector<double> gatingLoudness, shortTermLoudness; // cached blockLoudness() per entry above

    double absoluteGateSum = 0.0; int absoluteGateCount = 0; // running first pass, updateIntegrated()
    double rangeGateSum = 0.0;    int rangeGateCount = 0;    // running first pass, computeLoudnessRange()

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;

    Result result;
};

} // namespace omix
