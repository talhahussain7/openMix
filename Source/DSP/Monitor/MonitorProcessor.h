#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>

namespace omix
{

/**
    Monitor path processing (ticket "Monitor section"): stereo / mono /
    mid / side listening modes plus a dedicated MONO SUM button.

    This is the one place the analysis and monitor paths diverge (spec
    §5, "Monitoring") — process() must be called only on the buffer the
    host actually hears, *after* the analysis engine has already read the
    output (`AudioProcessor::processBlock` pushes to `AnalysisEngine`
    first, then calls this). Never call it before `pushOutput()`, or the
    meters and curves will show what you're listening to rather than what
    the mix actually is.

    Mode and mono-sum are set from the UI (message thread) and read on
    the audio thread via atomics — no locks, no allocation, matching the
    rest of the monitor path (`ReferencePlayer`, `TransportSync`).
*/
class MonitorProcessor
{
public:
    enum class Mode
    {
        stereo,
        mono,
        mid,
        side
    };

    void setMode (Mode newMode) noexcept { mode.store (newMode, std::memory_order_relaxed); }
    Mode getMode() const noexcept { return mode.load (std::memory_order_relaxed); }

    /** MONO SUM is independent of the mode toggles above: engaging it folds
        whatever the mode produced down to (L+R)/2 in both channels, on top
        of mode processing rather than instead of it. */
    void setMonoSumEnabled (bool shouldSum) noexcept { monoSumEnabled.store (shouldSum, std::memory_order_relaxed); }
    bool isMonoSumEnabled() const noexcept { return monoSumEnabled.load (std::memory_order_relaxed); }

    /** Audio-thread only. Operates in place on stereo buffers; anything else
        is left untouched (the plugin is stereo in/out per spec §1, but a
        defensive check costs nothing here and no allocation either way). */
    void process (juce::AudioBuffer<float>& buffer) const noexcept
    {
        if (buffer.getNumChannels() < 2)
            return;

        auto* left  = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);
        const auto numSamples = buffer.getNumSamples();

        switch (mode.load (std::memory_order_relaxed))
        {
            case Mode::mono:
                for (int i = 0; i < numSamples; ++i)
                {
                    const auto sum = 0.5f * (left[i] + right[i]);
                    left[i] = sum;
                    right[i] = sum;
                }
                break;

            case Mode::mid:
                for (int i = 0; i < numSamples; ++i)
                {
                    const auto mid = 0.5f * (left[i] + right[i]);
                    left[i] = mid;
                    right[i] = mid;
                }
                break;

            case Mode::side:
                for (int i = 0; i < numSamples; ++i)
                {
                    const auto side = 0.5f * (left[i] - right[i]);
                    left[i] = side;
                    right[i] = side;
                }
                break;

            case Mode::stereo:
            default:
                break;
        }

        // MONO SUM applies after the mode above, so it always reads as
        // (L+R)/2 of whatever's currently in the buffer — the unit test
        // (spec §8) checks this directly against a plain stereo signal.
        if (monoSumEnabled.load (std::memory_order_relaxed))
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const auto sum = 0.5f * (left[i] + right[i]);
                left[i] = sum;
                right[i] = sum;
            }
        }
    }

private:
    std::atomic<Mode> mode { Mode::stereo };
    std::atomic<bool> monoSumEnabled { false };
};

} // namespace omix
