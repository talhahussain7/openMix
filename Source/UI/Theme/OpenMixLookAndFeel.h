#pragma once

#include "Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace omix
{

/**
    Routes standard JUCE widgets through the openMix materials, and carries the
    active palette for components that draw themselves.

    Bespoke components (scopes, meters, readouts) should call omix::materials
    directly rather than pretending to be a Slider — the LookAndFeel exists so
    that ordinary buttons and sliders come out right for free, not as the only
    way to reach the design system.
*/
class OpenMixLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    OpenMixLookAndFeel();

    const Palette& getPalette() const noexcept { return palette; }

    /** Switch between dark and light themes. The skin is preserved. */
    void setTheme (Theme theme);

    /** Switch between copper and blue skins. The theme is preserved. */
    void setSkin (Skin skin);

    //== Buttons ==============================================================
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    void drawButtonText (juce::Graphics&, juce::TextButton&,
                         bool shouldDrawButtonAsHighlighted,
                         bool shouldDrawButtonAsDown) override;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;

    //== Sliders ==============================================================
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;

    //== Combo boxes ==========================================================
    // Unstyled, a ComboBox fell all the way back to LookAndFeel_V4's default
    // grey box and its own text-based arrow glyph - the source of the "PLACEMENT"
    // row's mis-rendered caret. Routed through the same well material and the
    // icon set's chevronDown() Path everything else in the drawer/gallery uses.
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox&) override;

    //== Type =================================================================
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getLabelFont (juce::Label&) override;

private:
    Theme theme = Theme::dark;
    Skin skin = Skin::copper;

    Palette palette;

    void regeneratePalette();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OpenMixLookAndFeel)
};

} // namespace omix
