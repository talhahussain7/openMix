#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <complex>
#include <memory>
#include <vector>

namespace omix
{

/**
    LINK alignment (spec "LINK / reference alignment").

    Same shape as the codebase's other analysis engines: prepare()/process()/
    a result struct, fed audio a block at a time and read back as a snapshot.
    Unlike the always-running engines (StereoEngine, SpectrumEngine, ...),
    this one only does anything while a capture is armed — engaging LINK
    arms it once, it accumulates a few seconds of live session audio, then
    scores that capture against the loaded reference and goes quiet again
    until the next LINK engage/reference load re-arms it.

    The question it answers: "if the DAW's current transport position were
    also a position in the reference clip, would the two sound like the same
    moment of the song?" It is not a general audio-fingerprint search of the
    whole reference — the search is bounded to +/- maxLagSeconds around the
    transport-implied position, on the working assumption (true for the
    "compare a bounce against the current mix" use case this exists for)
    that the two are already roughly time-aligned and only need a bounded
    correction, not a search of the entire track. A different song, or a
    reference with no usable correlation nearby, is exactly what the
    confidence threshold is for.
*/
class AlignmentEngine
{
public:
    /** How much live audio one alignment pass captures before scoring. A
        few seconds is enough material that a spurious match is unlikely,
        without making LINK feel like it hangs. */
    static constexpr double captureSeconds = 3.0;

    /** Half-width of the bounded lag search, either side of the transport-
        implied reference position. */
    static constexpr double maxLagSeconds = 10.0;

    /** Normalized cross-correlation peak below this reads as "different
        song, or not enough correlated material" rather than a confident
        match. */
    static constexpr float confidenceThreshold = 0.4f;

    struct Result
    {
        bool complete = false;       // a capture + correlation pass has finished
        bool matchFound = false;     // peak cleared confidenceThreshold
        double offsetSeconds = 0.0;  // add to the DAW transport seconds to get the reference position
        float confidence = 0.0f;     // 0..1 normalized peak correlation
    };

    void prepare (double sampleRateIn)
    {
        sampleRate = sampleRateIn;
        captureBuffer.assign ((size_t) juce::jmax (1, (int) (captureSeconds * sampleRateIn)), 0.0f);

        // Worst-case search region: +/- maxLagSeconds either side of the anchor,
        // plus the capture itself. correlate() may use a smaller region (when
        // clipped by a short reference) but never a larger one, so this sizes
        // the FFT once instead of reallocating per pass.
        const auto lagSamples = (int) (maxLagSeconds * sampleRateIn);
        const auto worstRegion = 2 * lagSamples + (int) captureBuffer.size();
        const auto linearConvLength = worstRegion + (int) captureBuffer.size() - 1;

        fftOrder = 1;
        while ((1 << fftOrder) < linearConvLength)
            ++fftOrder;

        fft = std::make_unique<juce::dsp::FFT> (fftOrder);
        const auto n = (size_t) (1 << fftOrder);
        refSpectrum.assign (n, {});
        capSpectrum.assign (n, {});
        productSpectrum.assign (n, {});

        reset();
    }

    /** Arms a fresh capture against `referenceBuffer` (already at the
        session's sample rate - ReferencePlayer resamples on load), anchored
        on `transportSecondsNow`, the DAW's transport position at the moment
        the capture begins. Copies the reference into engine-owned mono
        storage once; this only happens on a LINK engage/re-engage or a new
        reference load, never per block, so the allocation here is not on
        the audio thread's hot path (same allowance prepare() already has). */
    void beginAlignment (const juce::AudioBuffer<float>& referenceBuffer, double transportSecondsNow)
    {
        referenceMono = toMono (referenceBuffer);
        anchorSeconds = transportSecondsNow;
        capturedSamples = 0;
        result = Result {};
        capturing = ! captureBuffer.empty() && ! referenceMono.empty();

        // Running sum-of-squares of the reference, so correlate() can read any
        // window's energy in O(1) instead of re-summing it per lag candidate.
        refPrefixSqSum.assign (referenceMono.size() + 1, 0.0);
        for (size_t n = 0; n < referenceMono.size(); ++n)
            refPrefixSqSum[n + 1] = refPrefixSqSum[n] + (double) referenceMono[n] * referenceMono[n];
    }

    /** Drops any capture in progress without producing a result - LINK
        disengaging mid-capture should not leave a stale pass to finish. */
    void cancel() noexcept
    {
        capturing = false;
        capturedSamples = 0;
    }

    /** Fed continuously; a no-op whenever no capture is armed or the current
        one has already finished. Mono-sums whatever channel count arrives,
        since alignment only cares about the correlated content, not the
        stereo field. */
    void process (const juce::AudioBuffer<float>& buffer, int numSamples) noexcept
    {
        if (! capturing)
            return;

        const auto numChannels = buffer.getNumChannels();
        const auto capacity = (int) captureBuffer.size();

        for (int n = 0; n < numSamples && capturedSamples < capacity; ++n)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += buffer.getSample (ch, n);

            captureBuffer[(size_t) capturedSamples++] = numChannels > 0 ? sum / (float) numChannels : 0.0f;
        }

        if (capturedSamples >= capacity)
        {
            capturing = false;
            correlate();
        }
    }

    Result getResult() const noexcept { return result; }
    bool isCapturing() const noexcept { return capturing; }

    /** Normalized cross-correlation of two equal-length blocks: 1.0 for
        identical shapes regardless of level, -1.0 inverted, ~0 uncorrelated.
        Shared with the unit test so the test checks the engine's own maths,
        the same idiom StereoEngine::correlationOf uses. */
    static float normalizedCorrelation (const float* a, const float* b, int numSamples) noexcept
    {
        double aa = 0.0, bb = 0.0, ab = 0.0;

        for (int n = 0; n < numSamples; ++n)
        {
            aa += (double) a[n] * a[n];
            bb += (double) b[n] * b[n];
            ab += (double) a[n] * b[n];
        }

        const auto denominator = std::sqrt (aa * bb);
        return denominator > 1.0e-9 ? (float) (ab / denominator) : 0.0f;
    }

private:
    static std::vector<float> toMono (const juce::AudioBuffer<float>& buffer)
    {
        std::vector<float> mono ((size_t) juce::jmax (0, buffer.getNumSamples()), 0.0f);
        const auto numChannels = buffer.getNumChannels();

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const auto* src = buffer.getReadPointer (ch);
            for (int n = 0; n < buffer.getNumSamples(); ++n)
                mono[(size_t) n] += src[n];
        }

        if (numChannels > 1)
            for (auto& s : mono)
                s /= (float) numChannels;

        return mono;
    }

    void reset()
    {
        capturing = false;
        capturedSamples = 0;
        referenceMono.clear();
        anchorSeconds = 0.0;
        result = Result {};
    }

    /** FFT-based search over the bounded lag range: scores every candidate
        reference start position within +/- maxLagSeconds of the transport-
        implied position in one O(N log N) pass instead of the O(lagRange *
        capLength) brute-force sweep, then picks the best normalized score.

        Cross-correlation(p) = sum_n capture[n] * reference[p+n] is a linear
        convolution of the *reversed* capture against the reference: with
        g[n] = capture[capLength-1-n], conv(m) = sum_n g[n]*reference[m-n]
        equals correlation(p) at m = p + capLength - 1. FFT-convolving g and
        the reference window gets every lag's numerator at once; the
        denominator (per-lag reference energy) comes from the prefix-sum
        table built once in beginAlignment(). */
    void correlate()
    {
        result.complete = true;

        const auto refLength = (int) referenceMono.size();
        const auto capLength = (int) captureBuffer.size();

        if (refLength < capLength || capLength <= 0 || fft == nullptr)
        {
            result.matchFound = false;
            result.confidence = 0.0f;
            return;
        }

        const auto anchorSample = (int) std::llround (anchorSeconds * sampleRate);
        const auto lagSamples = (int) (maxLagSeconds * sampleRate);

        const auto lowest  = juce::jlimit (0, refLength - capLength, anchorSample - lagSamples);
        const auto highest = juce::jlimit (0, refLength - capLength, anchorSample + lagSamples);
        const auto regionLen = highest - lowest + capLength;

        const auto n = refSpectrum.size();
        jassert (regionLen + capLength - 1 <= (int) n);

        std::fill (refSpectrum.begin(), refSpectrum.end(), std::complex<float> {});
        std::fill (capSpectrum.begin(), capSpectrum.end(), std::complex<float> {});

        for (int i = 0; i < regionLen; ++i)
            refSpectrum[(size_t) i] = { referenceMono[(size_t) (lowest + i)], 0.0f };

        for (int i = 0; i < capLength; ++i)
            capSpectrum[(size_t) i] = { captureBuffer[(size_t) (capLength - 1 - i)], 0.0f };

        fft->perform (refSpectrum.data(), refSpectrum.data(), false);
        fft->perform (capSpectrum.data(), capSpectrum.data(), false);

        for (size_t i = 0; i < n; ++i)
            productSpectrum[i] = refSpectrum[i] * capSpectrum[i];

        fft->perform (productSpectrum.data(), productSpectrum.data(), true);

        double capEnergy = 0.0;
        for (const auto s : captureBuffer)
            capEnergy += (double) s * s;

        float bestScore = -1.0f;
        int bestPosition = juce::jlimit (0, refLength - capLength, anchorSample);

        for (int p = 0; p <= highest - lowest; ++p)
        {
            const auto position = lowest + p;
            const auto ab = (double) productSpectrum[(size_t) (p + capLength - 1)].real();
            const auto refEnergy = refPrefixSqSum[(size_t) (position + capLength)] - refPrefixSqSum[(size_t) position];
            const auto denominator = std::sqrt (capEnergy * refEnergy);
            const auto score = denominator > 1.0e-9 ? (float) (ab / denominator) : 0.0f;

            if (score > bestScore)
            {
                bestScore = score;
                bestPosition = position;
            }
        }

        result.confidence    = juce::jlimit (0.0f, 1.0f, bestScore);
        result.matchFound    = bestScore >= confidenceThreshold;
        result.offsetSeconds = (double) bestPosition / sampleRate - anchorSeconds;
    }

    double sampleRate = 44100.0;

    std::vector<float> captureBuffer;   // mono, captureSeconds long once prepared
    std::vector<float> referenceMono;   // owned copy of the reference, mono
    std::vector<double> refPrefixSqSum; // referenceMono.size()+1, running sum of squares

    bool capturing = false;
    int capturedSamples = 0;
    double anchorSeconds = 0.0;

    int fftOrder = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<std::complex<float>> refSpectrum, capSpectrum, productSpectrum;

    Result result;
};

} // namespace omix
