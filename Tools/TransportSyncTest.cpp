/*
    Transport sync checks (ticket "Transport sync and bar-aligned loops",
    spec §4 and §8: "bar-position maths across tempo changes and
    sample-rate mismatches").

    Bar<->seconds maths, the no-playhead fallback, and the sample-position
    arithmetic the time-aligned A/B seek and the reference engine both use
    to turn a host timeline position into a sample index — checked at two
    different session rates, since that's the "sample-rate mismatch" half
    of the ticket's own testing bullet.

    Exit code is the result.
*/

#include "../Source/DSP/Common/TransportSync.h"

#include <cmath>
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

    bool nearlyEqual (double a, double b, double tolerance = 1.0e-9)
    {
        return std::abs (a - b) <= tolerance;
    }

    /** A fake host that reports a fixed position, so readFrom() can be
        checked without a real DAW. */
    struct FakePlayHead final : public juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            info.setTimeSignature (juce::AudioPlayHead::TimeSignature { numerator, denominator });
            info.setPpqPosition (ppq);
            info.setTimeInSeconds (seconds);
            info.setIsPlaying (true);
            return info;
        }

        double bpm = 120.0;
        int numerator = 4, denominator = 4;
        double ppq = 0.0, seconds = 0.0;
    };

    /** The same wrap-to-sample-index maths ReferencePlayer's time-aligned
        seek performs, extracted so both sample rates can be checked without
        decoding a real audio file. */
    int seekPosition (double timeInSeconds, double sampleRate, int lengthSamples)
    {
        const auto samplePos = (juce::int64) (timeInSeconds * sampleRate);
        return (int) (((samplePos % lengthSamples) + lengthSamples) % lengthSamples);
    }
}

int main()
{
    // Bar<->seconds maths at a plain 120 bpm 4/4: one bar is 2 seconds.
    {
        omix::TransportInfo info;
        info.hasPlayhead = true;
        info.bpm = 120.0;
        info.numerator = 4;
        info.denominator = 4;

        check (nearlyEqual (info.secondsPerBar(), 2.0), "120 bpm 4/4: one bar is 2 s");
        check (nearlyEqual (info.barsToSeconds (4.0), 8.0), "bar 4 lands at 8 s");
        check (nearlyEqual (info.secondsToBars (info.barsToSeconds (3.5)), 3.5), "bars round-trip through seconds");
    }

    // A 3/4 bar is shorter than a 4/4 bar at the same tempo.
    {
        omix::TransportInfo info;
        info.hasPlayhead = true;
        info.bpm = 120.0;
        info.numerator = 3;
        info.denominator = 4;

        check (nearlyEqual (info.secondsPerBar(), 1.5), "120 bpm 3/4: one bar is 1.5 s");
    }

    // The actual ticket bullet: a loop point stored as a bar survives a
    // tempo change by landing on a different second, not the same one -
    // exactly what LoopRegions::setTransportInfo re-resolves on a tempo
    // change (bar is canonical; seconds is derived).
    {
        constexpr double bar = 8.0;

        omix::TransportInfo before;
        before.hasPlayhead = true;
        before.bpm = 120.0;
        before.numerator = 4;
        before.denominator = 4;
        const auto secondsBefore = before.barsToSeconds (bar);

        omix::TransportInfo after = before;
        after.bpm = 90.0;
        const auto secondsAfter = after.barsToSeconds (bar);

        check (nearlyEqual (secondsBefore, 16.0), "bar 8 at 120 bpm 4/4 is 16 s");
        check (nearlyEqual (secondsAfter, 16.0 * 120.0 / 90.0), "the same bar re-resolves to a later second at 90 bpm");
        check (! nearlyEqual (secondsBefore, secondsAfter), "a tempo change actually moves the resolved second");
    }

    // No playhead at all (standalone / offline render, spec §4): readFrom()
    // reports the fallback state rather than inventing a position.
    {
        const auto info = omix::TransportInfo::readFrom (nullptr);
        check (! info.hasPlayhead, "no playhead at all falls back to hasPlayhead == false");
        check (nearlyEqual (info.secondsPerBar(), 2.0), "the fallback still has sane bar maths (120 bpm default)");
    }

    // A playhead that answers: readFrom() picks up bpm, time signature and
    // the transport position it reports.
    {
        FakePlayHead fake;
        fake.bpm = 140.0;
        fake.numerator = 6;
        fake.denominator = 8;
        fake.seconds = 12.5;

        const auto info = omix::TransportInfo::readFrom (&fake);
        check (info.hasPlayhead, "a real playhead reports hasPlayhead == true");
        check (nearlyEqual (info.bpm, 140.0), "bpm is read from the host");
        check (info.numerator == 6 && info.denominator == 8, "time signature is read from the host");
        check (nearlyEqual (info.timeInSeconds, 12.5), "transport position is read from the host");
    }

    // Sample-rate mismatch: the same host time has to land at a
    // proportionally different sample index at two different session
    // rates, and back at the same time once divided out again - the exact
    // maths the time-aligned A/B seek and a resampled reference clip both
    // depend on.
    {
        constexpr double timeInSeconds = 7.25;
        constexpr int lengthSamples44 = 44100 * 10;   // a 10 s clip at 44.1 kHz
        constexpr int lengthSamples48 = 48000 * 10;   // the same clip resampled to 48 kHz

        const auto pos44 = seekPosition (timeInSeconds, 44100.0, lengthSamples44);
        const auto pos48 = seekPosition (timeInSeconds, 48000.0, lengthSamples48);

        check (nearlyEqual ((double) pos44 / 44100.0, timeInSeconds, 1.0 / 44100.0),
               "44.1 kHz sample index converts back to the same second");
        check (nearlyEqual ((double) pos48 / 48000.0, timeInSeconds, 1.0 / 48000.0),
               "48 kHz sample index converts back to the same second");
        check (pos44 != pos48, "the two rates land on different raw sample indices for the same time");

        // Wrap-around: a position past the clip's end has to wrap, not
        // walk off the end of the buffer.
        const auto wrapped = seekPosition (11.0, 44100.0, lengthSamples44);
        check (wrapped >= 0 && wrapped < lengthSamples44, "a position past the clip length wraps in range");
        check (nearlyEqual ((double) wrapped / 44100.0, 1.0, 1.0 / 44100.0), "11 s wraps to 1 s into a 10 s clip");
    }

    std::printf ("\n%s\n", failures == 0
                                ? "all transport sync checks passed"
                                : (juce::String (failures) + " transport sync check(s) failed").toRawUTF8());
    return failures;
}
