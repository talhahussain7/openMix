#pragma once

#include "MonitorProcessor.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace omix
{

/**
    The MONITOR panel (design mock, lower-right column): STEREO / MONO / MID /
    SIDE as a four-way toggle row, plus a dedicated MONO SUM button beneath it
    (ticket "Monitor section").

    Pure UI - it owns no DSP state, just mirrors `MonitorProcessor`'s mode and
    mono-sum flag and reports gestures back through the two callbacks. The
    processor is still the source of truth, same pattern as `ABSwitch`
    reporting through `onSourceChanged` rather than owning playback state.
*/
class MonitorSection final : public juce::Component
{
public:
    explicit MonitorSection (const Palette&);

    /** Fired on every mode button press. */
    std::function<void (MonitorProcessor::Mode)> onModeChanged;

    /** Fired on every MONO SUM press. */
    std::function<void (bool)> onMonoSumChanged;

    void setMode (MonitorProcessor::Mode, juce::NotificationType);
    MonitorProcessor::Mode getMode() const noexcept { return mode; }

    void setMonoSumEnabled (bool, juce::NotificationType);
    bool isMonoSumEnabled() const noexcept { return monoSumEnabled; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    /** BYPASS dims and desaturates the whole workspace, not just the
        spectrum (design: html bypassFilter). Every colour this view draws with
        comes from `palette`, so swapping that one copy for the dimmed variant
        is the whole effect. */
    void setBypassed (bool shouldBeBypassed)
    {
        if (bypassed == shouldBeBypassed)
            return;

        bypassed = shouldBeBypassed;
        palette = bypassed ? livePalette.bypassedDim() : livePalette;
        repaint();
    }

private:
    static constexpr int numModes = 4;

    struct ModeEntry
    {
        MonitorProcessor::Mode mode;
        const char* label;
    };

    static const std::array<ModeEntry, numModes> modeButtons;

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    const Palette& livePalette;
    Palette palette;
    bool bypassed = false;
    MonitorProcessor::Mode mode = MonitorProcessor::Mode::stereo;
    bool monoSumEnabled = false;

    juce::Rectangle<int> headerArea;
    std::array<juce::Rectangle<int>, numModes> modeAreas;
    juce::Rectangle<int> monoSumArea;

    // Sized from the panel in resized(), not fixed at the call site - this
    // panel is scaled by the editor, and fixed point sizes overflowed it.
    float headerFontHeight = 11.0f, buttonFontHeight = 9.0f, monoSumFontHeight = 12.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonitorSection)
};

} // namespace omix
