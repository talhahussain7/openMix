/*
    ReferencePlayer checks (spec §8).

    The whole load path runs for real here — decode, resample to the session
    rate, gain match, install on the message thread — because the parts that can
    break are the seams between those steps, not any one of them alone. Then the
    A/B switch is flipped and the output is checked for the two things a switch
    has to get right: it arrives, and it does not click.

    Exit code is the result.
*/

#include "../Source/DSP/Playback/ReferencePlayer.h"

#include <cstdio>

namespace
{
    constexpr double fileRate    = 48000.0;   // deliberately not the session rate
    constexpr double sessionRate = 44100.0;
    constexpr int    blockSize   = 256;

    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }

    /** A 3 s 1 kHz sine at -6 dBFS. Loud enough to have a gated loudness
        measurement, and periodic so a click is obvious against it. */
    juce::File writeTestFile()
    {
        const auto file = juce::File::createTempFile (".wav");
        const auto numSamples = (int) (3.0 * fileRate);

        juce::AudioBuffer<float> buffer (2, numSamples);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto sample = 0.5f * std::sin (juce::MathConstants<float>::twoPi
                                                     * 1000.0f * (float) i / (float) fileRate);
            buffer.setSample (0, i, sample);
            buffer.setSample (1, i, sample);
        }

        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (new juce::FileOutputStream (file), fileRate, 2, 24, {}, 0));

        writer->writeFromAudioSampleBuffer (buffer, 0, numSamples);
        return file;
    }

    /** Runs the player over a silent mix and returns what comes out. */
    juce::AudioBuffer<float> render (omix::ReferencePlayer& player, int numBlocks)
    {
        juce::AudioBuffer<float> out (2, numBlocks * blockSize);
        juce::AudioBuffer<float> block (2, blockSize);

        for (int b = 0; b < numBlocks; ++b)
        {
            block.clear();
            player.process (block);

            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, b * blockSize, block, ch, 0, blockSize);
        }

        return out;
    }

    float largestStep (const juce::AudioBuffer<float>& buffer)
    {
        float largest = 0.0f;

        for (int i = 1; i < buffer.getNumSamples(); ++i)
            largest = juce::jmax (largest, std::abs (buffer.getSample (0, i) - buffer.getSample (0, i - 1)));

        return largest;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto file = writeTestFile();
    omix::ReferencePlayer player;
    player.prepare (sessionRate, 2, blockSize);
    player.load (file);

    // The decode runs on a pool thread and installs itself back here, so the
    // test has to let the message loop turn.
    const auto deadline = juce::Time::getMillisecondCounter() + 10000;

    while (! player.getStatus().loaded && juce::Time::getMillisecondCounter() < deadline)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

    const auto status = player.getStatus();
    file.deleteFile();

    check (status.loaded, "the file loads");

    if (! status.loaded)
    {
        std::printf ("      %s\n", status.message.toRawUTF8());
        return 1;
    }

    check (std::abs (status.lengthSeconds - 3.0) < 0.01,
           "resampling to the session rate preserves the duration: "
               + juce::String (status.lengthSeconds, 3) + " s");

    check (status.message.contains ("Sample rate mismatch"),
           "a rate mismatch is stated as a fact: " + status.message);

    // Gain match: the clip has to land under the peak ceiling, and it is a
    // -6 dBFS sine, so the matched gain is a real attenuation rather than 0.
    check (status.gainDb < 0.0f, "gain match attenuates a hot reference: "
                                     + juce::String (status.gainDb, 2) + " dB");

    {
        player.setReferenceSelected (true);

        // Long enough that the 10 ms crossfade is over well before the end.
        const auto crossfadeBlocks = (int) std::ceil (omix::ReferencePlayer::crossfadeSeconds
                                                          * sessionRate / blockSize) + 1;
        const auto rendered = render (player, crossfadeBlocks + 20);

        const auto tail = juce::AudioBuffer<float> (const_cast<float* const*> (rendered.getArrayOfReadPointers()),
                                                    2, crossfadeBlocks * blockSize,
                                                    rendered.getNumSamples() - crossfadeBlocks * blockSize);

        const auto tailPeakDb = juce::Decibels::gainToDecibels (tail.getMagnitude (0, tail.getNumSamples()));

        check (tailPeakDb <= omix::ReferencePlayer::peakCeilingDb + 0.5f,
               "the matched reference plays under the peak ceiling: "
                   + juce::String (tailPeakDb, 2) + " dBFS");

        // A click is a discontinuity. Against a 1 kHz sine at 44.1 kHz the
        // steady-state step is ~14% of the amplitude; the crossfade must not
        // introduce anything meaningfully larger.
        const auto fade = juce::AudioBuffer<float> (const_cast<float* const*> (rendered.getArrayOfReadPointers()),
                                                    2, crossfadeBlocks * blockSize);

        check (largestStep (fade) <= largestStep (tail) * 1.5f,
               "the crossfade in introduces no discontinuity");
    }

    {
        // Loop regions: the read position stays inside the active region and
        // wraps at its end, not the clip's — and moving the region (what
        // selecting a different loop point does) takes effect on playback.
        player.setReferenceSelected (true);
        player.setLoopRegion (true, 1.0, 1.5);
        render (player, 200);   // ~1.2 s, several wraps of a 0.5 s region

        auto inRegion = true;

        for (int b = 0; b < 100; ++b)
        {
            render (player, 1);
            const auto seconds = player.getActivePlayheadSeconds();
            inRegion = inRegion && seconds >= 1.0 && seconds <= 1.5 + (double) blockSize / sessionRate;
        }

        check (inRegion, "playback stays inside the active loop region");

        player.setLoopRegion (true, 2.0, 2.5);
        render (player, 100);

        const auto moved = player.getActivePlayheadSeconds();
        check (moved >= 2.0 && moved <= 2.5 + (double) blockSize / sessionRate,
               "selecting a different region moves playback into it: "
                   + juce::String (moved, 3) + " s");
    }

    {
        // ...and back. The mix is silent here, so returning to A must leave
        // nothing but silence behind once the crossfade has run out.
        player.setReferenceSelected (false);

        const auto rendered = render (player, 40);
        const auto endPeak = rendered.getMagnitude (0, rendered.getNumSamples() - blockSize, blockSize);

        check (endPeak == 0.0f, "switching back to the mix leaves the reference behind");
    }

    {
        // LUFS MATCH one-shot calibration (ticket "LUFS MATCH one-shot
        // calibration"): triggering it against a steady tone should
        // converge in a single feedback correction, since a fixed dB gain
        // shifts a steady signal's own loudness by exactly that many dB -
        // matchedGainDb + (mixLufs - (Lu + matchedGainDb)) cancels the
        // running estimate and lands directly on mixLufs - Lu.
        player.setActiveSlot (0);
        player.setReferenceSelected (true);
        render (player, 20);   // let the A/B crossfade fully settle first

        const auto autoGainDb = player.getSlotStatus (0).gainDb;

        // The clip's own unity-buffer loudness, backed out from the load-time
        // auto match (matchTargetLufs - autoGainDb), was established as
        // loudness-bound rather than peak-bound by the "gain match
        // attenuates a hot reference" check above, so this holds exactly.
        constexpr float mixTargetLufs = -10.0f;   // louder than the -14 LUFS auto-match target

        player.beginLufsMatchCalibration();

        const auto blocksPerSecond = (int) std::ceil (sessionRate / blockSize);
        juce::AudioBuffer<float> block (2, blockSize);

        // 5 s of both sides "playing" - comfortably past the 3 s window, so
        // the calibration has time to sample, correct, and finish.
        for (int b = 0; b < blocksPerSecond * 5; ++b)
        {
            player.setMixShortTermLufs (mixTargetLufs);
            block.clear();
            player.process (block);
        }

        check (player.getLufsMatchStatus (0) == omix::ReferencePlayer::LufsMatchStatus::applied,
               "the measurement window ends in the applied state");
        check (player.hasManualGain (0),
               "the calibrated offset is written through the same path as a manual gain");

        const auto calibratedDb = player.getSlotStatus (0).gainDb;
        const auto expectedDb = mixTargetLufs - omix::ReferencePlayer::matchTargetLufs + autoGainDb;

        check (std::abs (calibratedDb - expectedDb) < 1.0f,
               "calibration converges to the expected fixed gain: " + juce::String (calibratedDb, 2)
                   + " dB (expected " + juce::String (expectedDb, 2) + " dB)");

        // No further drift: even if the "mix" gets louder still, once the
        // window has closed nothing keeps adjusting the gain automatically.
        for (int b = 0; b < blocksPerSecond * 3; ++b)
        {
            player.setMixShortTermLufs (mixTargetLufs + 6.0f);
            block.clear();
            player.process (block);
        }

        check (std::abs (player.getSlotStatus (0).gainDb - calibratedDb) < 0.01f,
               "no further drift once the measurement window has ended");

        // A manual gain set afterwards overrides the calibrated value,
        // exactly as manual gain already overrides the load-time auto match.
        player.setManualGain (0, -2.0f);

        check (std::abs (player.getSlotStatus (0).gainDb - (-2.0f)) < 0.01f,
               "a manual gain set after calibration overrides it");
        check (player.getLufsMatchStatus (0) == omix::ReferencePlayer::LufsMatchStatus::idle,
               "the manual override afterwards clears the calibration's applied status");
    }

    std::printf ("\n%s\n", failures == 0
                                ? "all reference checks passed"
                                : (juce::String (failures) + " reference check(s) failed").toRawUTF8());
    return failures;
}
