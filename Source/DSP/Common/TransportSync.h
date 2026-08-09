#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace omix
{

/**
    Host transport info (spec §4, "Transport sync and bar-aligned loops").

    Read straight off `AudioPlayHead::PositionInfo` on the audio thread every
    block, and handed to the message thread as a plain value - there is
    nothing here an atomic can't carry, so no lock-free ring is needed the
    way the analysis snapshots need one.

    `hasPlayhead` is false whenever the host gives us nothing to read
    (standalone, or an offline render) - per spec §4, that is the fallback
    signal the UI greys bar controls on and the loop points a plain seconds
    editor instead of bars.
*/
struct TransportInfo
{
    double bpm = 120.0;
    int numerator = 4;
    int denominator = 4;
    double ppqPosition = 0.0;
    double timeInSeconds = 0.0;
    bool isPlaying = false;
    bool hasPlayhead = false;

    double secondsPerBar() const noexcept
    {
        const auto quarterNoteSeconds = 60.0 / juce::jmax (1.0, bpm);
        return quarterNoteSeconds * (double) juce::jmax (1, numerator) * 4.0 / (double) juce::jmax (1, denominator);
    }

    double barsToSeconds (double bars) const noexcept { return bars * secondsPerBar(); }

    double secondsToBars (double seconds) const noexcept
    {
        const auto spb = secondsPerBar();
        return spb > 0.0 ? seconds / spb : 0.0;
    }

    /** Reads the host's current position, or the all-default/no-playhead
        state when there is none to read. */
    static TransportInfo readFrom (juce::AudioPlayHead* playHead)
    {
        TransportInfo info;

        if (playHead == nullptr)
            return info;

        const auto position = playHead->getPosition();

        if (! position.hasValue())
            return info;

        info.hasPlayhead = true;
        info.bpm = position->getBpm().orFallback (120.0);

        if (const auto ts = position->getTimeSignature())
        {
            info.numerator = ts->numerator;
            info.denominator = ts->denominator;
        }

        info.ppqPosition = position->getPpqPosition().orFallback (0.0);
        info.timeInSeconds = position->getTimeInSeconds().orFallback (0.0);
        info.isPlaying = position->getIsPlaying();
        return info;
    }
};

} // namespace omix
