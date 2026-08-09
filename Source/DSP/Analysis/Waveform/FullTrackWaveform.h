#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace omix
{

/**
    The full-track min/max peak pyramid and offline loudness figures for one
    reference clip (ticket "Full-track waveform and loop regions").

    Distinct from `WaveformEngine`, which captures a live, per-block trigger
    window of the mix. This is built once, off the audio thread, from a whole
    decoded file, and it exists so a waveform view can draw an hour-long track
    in O(display pixels) rather than O(samples): each pyramid level halves the
    bin count of the one below it, so a caller can always find a level whose
    bin count is within 2x of what it needs to draw, at any zoom.
*/
class FullTrackWaveform
{
public:
    /** Finest level's bin size. ~10-12 ms at typical session rates — close to
        what a peak-file cache in a DAW stores, and fine enough that even a
        loop handle dragged to a few pixels of width still shows real peaks
        rather than one flat block. */
    static constexpr int baseBinSamples = 512;

    /** The coarsest level is built down to this many bins (or fewer), so a
        track of any length still walks a bounded number of bins to draw a
        fully-zoomed-out overview - comfortably above any display's pixel
        width. */
    static constexpr int maxTopLevelBins = 4096;

    /** A track shorter than this cannot form even one DR measurement block,
        per the TT DR method the dynamic-range figure below follows. */
    static constexpr double drBlockSeconds = 3.0;

    struct Bin { float lo = 0.0f, hi = 0.0f; };

    struct Level
    {
        std::vector<Bin> bins;
        int samplesPerBin = 1;
    };

    struct Analysis
    {
        std::vector<Level> levels;   // finest first, coarsest last
        double sampleRate = 44100.0;
        double lengthSeconds = 0.0;

        // Peak minus RMS over the whole track, in dB.
        float crestDb = 0.0f;

        // TT DR-style dynamic range, 0-20, rounded to the nearest integer;
        // -1 when the track is too short to measure (see drBlockSeconds).
        int dynamicRange = -1;

        /** Reduces the bins spanning [fromSeconds, toSeconds) to exactly
            `numPixels` min/max pairs, written into `out`. Picks the finest
            pyramid level that still covers the range in at least numPixels
            bins, so the work done here is O(numPixels), never O(track
            length) - the whole point of building the pyramid up front. */
        void reduceTo (double fromSeconds, double toSeconds, int numPixels, std::vector<Bin>& out) const
        {
            out.assign ((size_t) juce::jmax (0, numPixels), Bin{});

            if (levels.empty() || numPixels <= 0 || toSeconds <= fromSeconds)
                return;

            const auto fromSample = (juce::int64) (fromSeconds * sampleRate);
            const auto toSample   = (juce::int64) (toSeconds   * sampleRate);

            // The finest level whose bin count across the range is still
            // >= numPixels; the coarsest level always qualifies as a floor.
            const Level* chosen = &levels.back();

            for (const auto& level : levels)
            {
                const auto binsInRange = (toSample - fromSample) / juce::jmax (1, level.samplesPerBin);

                if (binsInRange >= (juce::int64) numPixels)
                {
                    chosen = &level;
                    break;
                }
            }

            const auto firstBin = juce::jlimit ((juce::int64) 0, (juce::int64) chosen->bins.size(),
                                                fromSample / chosen->samplesPerBin);
            const auto lastBin  = juce::jlimit ((juce::int64) 0, (juce::int64) chosen->bins.size(),
                                                toSample / chosen->samplesPerBin + 1);
            const auto binsInRange = juce::jmax ((juce::int64) 1, lastBin - firstBin);

            for (int pixel = 0; pixel < numPixels; ++pixel)
            {
                const auto from = firstBin + binsInRange * pixel / numPixels;
                const auto to   = firstBin + binsInRange * (pixel + 1) / numPixels;

                auto lo = 1.0e9f, hi = -1.0e9f;

                for (auto bin = from; bin < juce::jmax (to, from + 1) && bin < (juce::int64) chosen->bins.size(); ++bin)
                {
                    lo = juce::jmin (lo, chosen->bins[(size_t) bin].lo);
                    hi = juce::jmax (hi, chosen->bins[(size_t) bin].hi);
                }

                if (lo <= hi)
                    out[(size_t) pixel] = { lo, hi };
            }
        }
    };

    /** Message or background thread. Never called on the audio thread - it
        walks the whole buffer once. */
    static Analysis analyse (const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        Analysis result;
        result.sampleRate = sampleRate;

        const auto numSamples = buffer.getNumSamples();
        const auto numChannels = juce::jmax (1, buffer.getNumChannels());

        if (numSamples <= 0 || sampleRate <= 0.0)
            return result;

        result.lengthSeconds = (double) numSamples / sampleRate;

        const auto monoAt = [&] (int i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += buffer.getSample (ch, i);
            return sum / (float) numChannels;
        };

        Level base;
        base.samplesPerBin = baseBinSamples;
        base.bins.reserve ((size_t) (numSamples / baseBinSamples) + 1);

        for (int start = 0; start < numSamples; start += baseBinSamples)
        {
            const auto end = juce::jmin (numSamples, start + baseBinSamples);
            auto lo = 1.0e9f, hi = -1.0e9f;

            for (int i = start; i < end; ++i)
            {
                const auto s = monoAt (i);
                lo = juce::jmin (lo, s);
                hi = juce::jmax (hi, s);
            }

            base.bins.push_back ({ lo, hi });
        }

        result.levels.push_back (std::move (base));

        while (result.levels.back().bins.size() > (size_t) maxTopLevelBins)
        {
            const auto& previous = result.levels.back();

            Level coarser;
            coarser.samplesPerBin = previous.samplesPerBin * 2;
            coarser.bins.reserve ((previous.bins.size() + 1) / 2);

            for (size_t i = 0; i < previous.bins.size(); i += 2)
            {
                auto lo = previous.bins[i].lo;
                auto hi = previous.bins[i].hi;

                if (i + 1 < previous.bins.size())
                {
                    lo = juce::jmin (lo, previous.bins[i + 1].lo);
                    hi = juce::jmax (hi, previous.bins[i + 1].hi);
                }

                coarser.bins.push_back ({ lo, hi });
            }

            result.levels.push_back (std::move (coarser));
        }

        measureCrestAndDr (buffer, sampleRate, result);
        return result;
    }

private:
    /** Crest is peak-over-RMS for the whole track. Dynamic range follows the
        TT DR meter method: split into non-overlapping drBlockSeconds blocks
        (the last partial block is dropped, per the method), rank them by
        RMS, and compare the second-highest peak sample in the file (an
        outlier click should not set the ceiling) against the quadratic mean
        of the RMS of the loudest 20% of blocks. */
    static void measureCrestAndDr (const juce::AudioBuffer<float>& buffer, double sampleRate, Analysis& result)
    {
        const auto numSamples = buffer.getNumSamples();
        const auto numChannels = juce::jmax (1, buffer.getNumChannels());

        double sumSquares = 0.0;
        float peak = 0.0f, secondPeak = 0.0f;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const auto s = std::abs (buffer.getSample (ch, i));
                sumSquares += (double) s * (double) s;

                if (s > peak) { secondPeak = peak; peak = s; }
                else if (s > secondPeak) { secondPeak = s; }
            }
        }

        const auto totalSamples = (double) numSamples * (double) numChannels;
        const auto rms = totalSamples > 0.0 ? (float) std::sqrt (sumSquares / totalSamples) : 0.0f;

        result.crestDb = juce::Decibels::gainToDecibels (peak, -100.0f)
                            - juce::Decibels::gainToDecibels (rms, -100.0f);

        const auto blockSamples = (int) (drBlockSeconds * sampleRate);
        const auto numBlocks = blockSamples > 0 ? numSamples / blockSamples : 0;

        if (numBlocks < 1)
        {
            result.dynamicRange = -1;
            return;
        }

        std::vector<float> blockRms (( size_t) numBlocks, 0.0f);

        for (int b = 0; b < numBlocks; ++b)
        {
            double blockSumSquares = 0.0;
            const auto start = b * blockSamples;
            const auto end = start + blockSamples;

            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = start; i < end; ++i)
                {
                    const auto s = (double) buffer.getSample (ch, i);
                    blockSumSquares += s * s;
                }

            // AES17-style RMS scaled by sqrt(2): a full-scale sine then reads
            // 0 dB crest against its own peak, which is what makes the TT DR
            // figure comparable across material.
            blockRms[(size_t) b] = (float) std::sqrt (2.0 * blockSumSquares / ((double) blockSamples * numChannels));
        }

        std::vector<float> sorted = blockRms;
        std::sort (sorted.begin(), sorted.end(), std::greater<float>());

        const auto topCount = juce::jmax (1, (int) std::ceil ((double) numBlocks * 0.2));
        double topSumSquares = 0.0;

        for (int i = 0; i < topCount; ++i)
            topSumSquares += (double) sorted[(size_t) i] * (double) sorted[(size_t) i];

        const auto rms20 = (float) std::sqrt (topSumSquares / (double) topCount);

        if (rms20 <= 0.0f || secondPeak <= 0.0f)
        {
            result.dynamicRange = 0;
            return;
        }

        const auto dr = 20.0f * std::log10 (secondPeak / rms20);
        result.dynamicRange = juce::jlimit (0, 20, juce::roundToInt (dr));
    }
};

} // namespace omix
