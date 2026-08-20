#include "OpenMixLookAndFeel.h"

#include "Fonts.h"
#include "IconPaths.h"

namespace omix
{

OpenMixLookAndFeel::OpenMixLookAndFeel()
{
    regeneratePalette();
}

void OpenMixLookAndFeel::setTheme (Theme newTheme)
{
    if (theme == newTheme)
        return;
    theme = newTheme;
    regeneratePalette();
}

void OpenMixLookAndFeel::setSkin (Skin newSkin)
{
    if (skin == newSkin)
        return;
    skin = newSkin;
    regeneratePalette();
}

void OpenMixLookAndFeel::regeneratePalette()
{
    palette = (theme == Theme::light) ? Palette::light (skin) : Palette::dark (skin);

    // Only the colours JUCE itself reaches for. Everything the design system
    // draws comes from the palette, not from this scheme.
    setColour (juce::ResizableWindow::backgroundColourId, palette.graphite800);
    setColour (juce::Label::textColourId,                 palette.slate100);
    setColour (juce::TextButton::textColourOffId,         palette.slate300);
    setColour (juce::TextButton::textColourOnId,          palette.graphite900);
    setColour (juce::Slider::textBoxTextColourId,         palette.copper);
    setColour (juce::Slider::textBoxOutlineColourId,      palette.hairline);
    setColour (juce::TooltipWindow::textColourId,         palette.slate100);
    setColour (juce::TooltipWindow::backgroundColourId,   palette.graphite700);
    setColour (juce::ComboBox::backgroundColourId,        palette.graphite700);
    setColour (juce::ComboBox::textColourId,              palette.copper);
    setColour (juce::ComboBox::outlineColourId,           palette.hairline);
    setColour (juce::PopupMenu::backgroundColourId,       palette.graphite700);
    setColour (juce::PopupMenu::textColourId,              palette.slate100);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, palette.copperDeep);
}

//==============================================================================
void OpenMixLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                               const juce::Colour&,
                                               bool shouldDrawButtonAsHighlighted,
                                               bool shouldDrawButtonAsDown)
{
    // The mock draws two button radii: 4px for a standalone bordered control
    // (FREEZE, Δ MIX-REF, CAPTURE CURVE - radius::control, the default here)
    // and 3px for a button living in a shared well-strip group with no border
    // of its own (SLOPE options, AVG/INST). A button opts into the smaller
    // one via a "cornerRadius" property rather than a second LookAndFeel
    // method - same draw call either way, just a different number.
    const auto radius = button.getProperties().contains ("cornerRadius")
                            ? (float) (double) button.getProperties()["cornerRadius"]
                            : radius::control;

    materials::drawButton (g, button.getLocalBounds().toFloat(), palette,
                           button.getToggleState(),
                           shouldDrawButtonAsHighlighted,
                           shouldDrawButtonAsDown,
                           radius);
}

void OpenMixLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                         bool, bool)
{
    const auto engaged = button.getToggleState();
    auto area          = button.getLocalBounds().toFloat().reduced (6.0f, 2.0f);
    const auto font    = getTextButtonFont (button, button.getHeight());

    // Labels are hardware-terse and uppercase (design §8).
    const auto text = button.getButtonText().toUpperCase();

    // A dark glyph/label on a lit copper face: engraving it would be
    // invisible, and illuminating it would fight the face it sits on.
    const auto foreground = engaged ? palette.graphite900 : palette.slate300;

    // A button opts into an icon the same way it opts into the smaller corner
    // radius - via a property, rather than a parallel button class. An icon
    // with no text takes the whole face; with text it leads and the label
    // follows, which is the order everything else in the UI reads in.
    if (button.getProperties().contains ("icon"))
    {
        const auto icon = (icons::Icon) (int) button.getProperties()["icon"];

        if (text.isEmpty())
        {
            icons::draw (g, icon, area, foreground, 0.82f);
            return;
        }

        auto iconBox = area.removeFromLeft (area.getHeight());
        icons::draw (g, icon, iconBox, foreground, 0.82f);
        area.removeFromLeft (4.0f);
    }

    if (engaged)
    {
        g.setFont (font);
        g.setColour (foreground);
        g.drawText (text, area, juce::Justification::centred, false);
    }
    else
    {
        materials::drawEngravedText (g, text, area, font, foreground,
                                     juce::Justification::centred);
    }
}

void OpenMixLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool shouldDrawButtonAsDown)
{
    // openMix has no tick boxes - a toggle is a button that latches.
    materials::drawButton (g, button.getLocalBounds().toFloat(), palette,
                           button.getToggleState(),
                           shouldDrawButtonAsHighlighted,
                           shouldDrawButtonAsDown);

    const auto area = button.getLocalBounds().toFloat().reduced (6.0f, 2.0f);
    const auto font = fonts::controlLabel (juce::jlimit (9.0f, 10.0f, (float) button.getHeight() * 0.36f));
    const auto text = button.getButtonText().toUpperCase();

    if (button.getToggleState())
    {
        g.setFont (font);
        g.setColour (palette.graphite900);
        g.drawText (text, area, juce::Justification::centred, false);
    }
    else
    {
        materials::drawEngravedText (g, text, area, font, palette.slate300,
                                     juce::Justification::centred);
    }
}

//==============================================================================
void OpenMixLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                           float sliderPosProportional, float rotaryStartAngle,
                                           float rotaryEndAngle, juce::Slider&)
{
    materials::drawKnob (g,
                         juce::Rectangle<int> (x, y, width, height).toFloat(),
                         palette, sliderPosProportional,
                         rotaryStartAngle, rotaryEndAngle);
}

void OpenMixLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                           float sliderPos, float minSliderPos, float maxSliderPos,
                                           juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style == juce::Slider::LinearHorizontal)
    {
        // The mock's trim slider (vectorscope zoom): a 4 px recessed track with
        // a copper fill up to the thumb, and a small copper cap on it. Not the
        // full ridged fader - that material is reserved for the big vertical
        // faders, and using it here would overstate a trim control.
        const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
        const auto track  = bounds.withSizeKeepingCentre (bounds.getWidth(), 4.0f);

        materials::drawWell (g, track, palette, 2.0f);

        g.setColour (palette.copper);
        g.fillRoundedRectangle (track.withRight (sliderPos), 2.0f);

        const auto cap = juce::Rectangle<float> (10.0f, juce::jmin (bounds.getHeight(), 14.0f))
                             .withCentre ({ sliderPos, bounds.getCentreY() });

        materials::drawButton (g, cap, palette, true, slider.isMouseOverOrDragging(), false, 2.0f);
        return;
    }

    if (style != juce::Slider::LinearVertical)
    {
        // Any other linear style is not part of the design system; fall back
        // rather than inventing a material that the mock does not show.
        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height,
                                          sliderPos, minSliderPos, maxSliderPos, style, slider);
        return;
    }

    // sliderPos runs top-to-bottom in screen coordinates; the fader measures
    // its travel from the bottom.
    const auto span       = maxSliderPos - minSliderPos;
    const auto proportion = juce::approximatelyEqual (span, 0.0f)
                                ? 0.0f
                                : 1.0f - (sliderPos - minSliderPos) / span;

    materials::drawFader (g, juce::Rectangle<int> (x, y, width, height).toFloat(),
                          palette, proportion);
}

//==============================================================================
void OpenMixLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool,
                                       int, int, int, int, juce::ComboBox&)
{
    auto bounds = juce::Rectangle<int> (0, 0, width, height).toFloat();

    // TARGET's own field in the mock (html "GENRE"/target selector) is a well
    // with a copper readout, not a bordered button - genreCombo gets the same
    // treatment PLACEMENT's other readouts use.
    materials::drawWell (g, bounds, palette, radius::control);

    auto arrowZone = bounds.removeFromRight (juce::jmin (22.0f, bounds.getWidth() * 0.28f))
                          .reduced (bounds.getHeight() * 0.3f);

    icons::draw (g, icons::Icon::chevronDown, arrowZone, palette.slate300);
}

//==============================================================================
juce::Font OpenMixLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return fonts::controlLabel (juce::jlimit (9.0f, 10.0f, (float) buttonHeight * 0.36f));
}

juce::Font OpenMixLookAndFeel::getLabelFont (juce::Label& label)
{
    return fonts::body ((float) juce::jmax (12, label.getHeight() / 2));
}

} // namespace omix
