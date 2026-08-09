/*
    FullTrackWaveform checks (ticket "Full-track waveform and loop regions").

    Two things can break here: the pyramid's reduceTo() could average a
    transient out of existence, and the crest/DR maths could silently drift
    from the TT DR method it is supposed to follow. Both are checked against
    signals whose answer is known by construction.

    Exit code is the result.
*/

#include "../Source/DSP/Analysis/Waveform/FullTrackWaveform.h"

#include <cstdio>

namespace
{
    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }

    constexpr double rate = 48000.0;
}

int main()
{
    // A track long enough to force a multi-level pyramid: at 512 samples/bin
    // the base level alone would need ~4700 bins, well past maxTopLevelBins.
    const auto lengthSeconds = 60.0;
    const auto numSamples = (int) (lengthSeconds * rate);

    juce::AudioBuffer<float> buffer (2, numSamples);
    buffer.clear();

    // One full-scale impulse buried in silence, 3/4 of the way through.
    const auto impulseSample = (int) (numSamples * 0.75);
    buffer.setSample (0, impulseSample, 1.0f);
    buffer.setSample (1, impulseSample, 1.0f);

    const auto analysis = omix::FullTrackWaveform::analyse (buffer, rate);

    check (analysis.levels.size() > 1, "a 60 s track builds more than one pyramid level: "
                                           + juce::String ((int) analysis.levels.size()));

    check (analysis.levels.back().bins.size() <= (size_t) omix::FullTrackWaveform::maxTopLevelBins,
           "the top level stays within the bin cap: " + juce::String ((int) analysis.levels.back().bins.size()));

    // Reduce the whole track to a modest display width and confirm the
    // impulse still shows up as a full-height bin, whatever level was chosen.
    {
        std::vector<omix::FullTrackWaveform::Bin> reduced;
        analysis.reduceTo (0.0, lengthSeconds, 800, reduced);

        auto peak = 0.0f;
        for (const auto& bin : reduced)
            peak = juce::jmax (peak, bin.hi);

        check (peak > 0.99f, "reduceTo() at full-track zoom preserves a single-sample impulse: "
                                 + juce::String (peak, 3));
    }

    // Reducing a narrow window right around the impulse should find it too -
    // exercises picking a much finer pyramid level.
    {
        std::vector<omix::FullTrackWaveform::Bin> reduced;
        const auto impulseSeconds = (double) impulseSample / rate;
        analysis.reduceTo (impulseSeconds - 0.01, impulseSeconds + 0.01, 100, reduced);

        auto peak = 0.0f;
        for (const auto& bin : reduced)
            peak = juce::jmax (peak, bin.hi);

        check (peak > 0.99f, "reduceTo() at a narrow zoom still finds the impulse: " + juce::String (peak, 3));
    }

    // A full-scale sine, several DR blocks long: AES17 scaling puts a sine's
    // RMS at unity, so crest should read close to 0 dB and DR should be low
    // - the signal never varies in level, so there is nothing dynamic to
    // measure.
    {
        const auto sineSamples = (int) (omix::FullTrackWaveform::drBlockSeconds * 4.0 * rate);
        juce::AudioBuffer<float> sine (1, sineSamples);

        for (int i = 0; i < sineSamples; ++i)
            sine.setSample (0, i, std::sin (juce::MathConstants<float>::twoPi * 1000.0f * (float) i / (float) rate));

        const auto sineAnalysis = omix::FullTrackWaveform::analyse (sine, rate);

        check (std::abs (sineAnalysis.crestDb) < 3.5f, "a full-scale sine's crest is close to 0 dB: "
                                                            + juce::String (sineAnalysis.crestDb, 2) + " dB");
        check (sineAnalysis.dynamicRange >= 0 && sineAnalysis.dynamicRange <= 3,
               "a constant-level sine measures a low DR: " + juce::String (sineAnalysis.dynamicRange));
    }

    // Transient-heavy material - one full-scale spike per block, otherwise
    // silent - should measure a much larger DR than the sustained sine
    // above: TT DR compares peak against the *loudest blocks' RMS*, so a
    // signal with high peaks but low sustained energy (uncompressed,
    // spikey) reads as wide range, exactly where a brickwalled, constant-
    // level signal reads as none.
    {
        const auto blockSamples = (int) (omix::FullTrackWaveform::drBlockSeconds * rate);
        const auto numBlocks = 10;
        juce::AudioBuffer<float> bursty (1, blockSamples * numBlocks);
        bursty.clear();

        for (int b = 0; b < numBlocks; ++b)
            bursty.setSample (0, b * blockSamples + 10, 1.0f);

        const auto burstyAnalysis = omix::FullTrackWaveform::analyse (bursty, rate);

        check (burstyAnalysis.dynamicRange > 6, "transient-heavy material measures a large DR: "
                                                    + juce::String (burstyAnalysis.dynamicRange));
    }

    // Below one DR block, the figure is unavailable rather than a fabricated
    // number.
    {
        juce::AudioBuffer<float> tooShort (1, (int) (rate * 0.5));
        tooShort.clear();
        const auto shortAnalysis = omix::FullTrackWaveform::analyse (tooShort, rate);

        check (shortAnalysis.dynamicRange == -1, "a track under one DR block reports no DR figure");
    }

    std::printf ("\n%s\n", failures == 0
                                ? "all full-track waveform checks passed"
                                : (juce::String (failures) + " full-track waveform check(s) failed").toRawUTF8());
    return failures;
}
