#pragma once

#include "Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace omix
{

/**
    Scratch view: every material and typographic role in the design system,
    rendered side by side in each of its states so a screenshot can be held
    against `docs/openMix Plugin.dc.html`.

    This is a development surface, not a shipping one. It draws itself entirely
    in paint() with no child components and no timers, so a screenshot of it is
    deterministic — two runs produce identical pixels, which is the whole point
    of comparing against a static mock.

    Toggle it with Cmd+Shift+G from the editor.
*/
class GalleryView final : public juce::Component
{
public:
    explicit GalleryView (const Palette&);

    // The catalogue needs more room than the plugin window has, so it is laid
    // out at its own natural size and scaled to fit wherever it is shown.
    static constexpr int naturalWidth  = 1680;
    static constexpr int naturalHeight = 900;

    void paint (juce::Graphics&) override;

private:
    void paintMaterials   (juce::Graphics&, juce::Rectangle<float>);
    void paintControls    (juce::Graphics&, juce::Rectangle<float>);
    void paintMeters      (juce::Graphics&, juce::Rectangle<float>);
    void paintTypography  (juce::Graphics&, juce::Rectangle<float>);
    void paintColourTokens(juce::Graphics&, juce::Rectangle<float>);

    /** Section heading plus the rule under it, in the section-header role. */
    juce::Rectangle<float> heading (juce::Graphics&, juce::Rectangle<float> area, const juce::String&);

    /** Small caption under a specimen, so each state names itself. */
    void caption (juce::Graphics&, juce::Rectangle<float>, const juce::String&);

    const Palette& palette;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GalleryView)
};

} // namespace omix
