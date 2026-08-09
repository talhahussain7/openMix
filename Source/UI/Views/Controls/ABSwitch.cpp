#include "ABSwitch.h"

#include "Fonts.h"
#include "Materials.h"

namespace omix
{

ABSwitch::ABSwitch (const Palette& p) : palette (p)
{
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("A monitors your mix, B the reference.");
}

void ABSwitch::setReferenceSelected (bool shouldSelectReference, juce::NotificationType notify)
{
    if (referenceSelected == shouldSelectReference)
        return;

    referenceSelected = shouldSelectReference;
    repaint();

    if (notify != juce::dontSendNotification && onSourceChanged != nullptr)
        onSourceChanged (referenceSelected);
}

void ABSwitch::setReferenceAvailable (bool available)
{
    if (referenceAvailable == available)
        return;

    referenceAvailable = available;

    // Losing the clip cannot leave the user monitoring silence.
    if (! available)
        setReferenceSelected (false, juce::sendNotification);

    repaint();
}

void ABSwitch::toggle()
{
    if (referenceAvailable)
        setReferenceSelected (! referenceSelected, juce::sendNotification);
}

void ABSwitch::mouseDown (const juce::MouseEvent&) { toggle(); }

bool ABSwitch::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::spaceKey && key != juce::KeyPress::returnKey)
        return false;

    toggle();
    return true;
}

void ABSwitch::drawHalf (juce::Graphics& g, juce::Rectangle<float> half, const juce::String& letter,
                         juce::Colour accent, bool lit, bool roundedOnLeft) const
{
    // The mock's halves are a full pill radius on the outer edge and a control
    // radius on the inner one, so the two read as one switch rather than two
    // buttons that happen to touch.
    // ponytail: the mock softens the inner corners by 6 px as well; a single
    // corner-flagged rounded rect gets everything but that, and mixed radii
    // would cost a hand-built path for a detail invisible at this size.
    const auto outer = half.getHeight() * 0.5f;

    juce::Path path;
    path.addRoundedRectangle (half.getX(), half.getY(), half.getWidth(), half.getHeight(),
                              outer, outer,
                              roundedOnLeft, ! roundedOnLeft,   // top left / top right
                              roundedOnLeft, ! roundedOnLeft);  // bottom left / bottom right

    if (lit)
    {
        g.setGradientFill ({ accent.brighter (0.22f), half.getX(), half.getY(),
                             accent.darker (0.32f),   half.getX(), half.getBottom(), false });
        g.fillPath (path);

        // inset 0 1px 0 rgba(255,255,255,.35)
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.saveState();
        g.reduceClipRegion (path);
        g.fillRect (half.withHeight (1.0f));
        g.restoreState();
    }
    else
    {
        g.setGradientFill ({ palette.buttonTop,    half.getX(), half.getY(),
                             palette.buttonBottom, half.getX(), half.getBottom(), false });
        g.fillPath (path);
    }

    // The letter is the whole point of the control, so it gets the largest
    // type in the plugin: 40 px at the mock's 86 px switch.
    const auto font = fonts::brand (half.getHeight() * (40.0f / 74.0f));

    if (lit)
        materials::drawIlluminatedText (g, letter, half, font, palette.graphite900,
                                        juce::Justification::centred, 0.0f);
    else
        materials::drawEngravedText (g, letter, half, font, palette.slate100.withAlpha (0.35f),
                                     juce::Justification::centred);
}

void ABSwitch::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    // Mock proportions: 6 px of body padding and a 3 px divider on an 86 px
    // switch, so both scale with the control rather than being pinned to px.
    const auto padding  = bounds.getHeight() * (6.0f / 86.0f);
    const auto divider  = bounds.getHeight() * (3.0f / 86.0f);
    const auto bodyPath = [&] { juce::Path p; p.addRoundedRectangle (bounds, bounds.getHeight() * 0.5f); return p; }();

    // The ring is the state indicator you can read across the room: copper for
    // your mix, the reference data colour for the reference.
    const auto accent = referenceSelected ? palette.dataReference : palette.copperBright;

    if (referenceAvailable)
        materials::drawGlow (g, bodyPath, accent, 0.9f);

    g.setGradientFill ({ palette.graphite500, bounds.getX(), bounds.getY(),
                         palette.graphite700, bounds.getX(), bounds.getBottom(), false });
    g.fillPath (bodyPath);

    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.strokePath (bodyPath, juce::PathStrokeType (1.0f));

    if (referenceAvailable)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.strokePath (bodyPath, juce::PathStrokeType (2.0f));
    }

    auto inner = bounds.reduced (padding);
    auto left  = inner.removeFromLeft ((inner.getWidth() - divider) * 0.5f);
    inner.removeFromLeft (divider);

    drawHalf (g, left,  "A", palette.copperBright,   ! referenceSelected, true);
    drawHalf (g, inner, "B", palette.dataReference,    referenceSelected, false);

    // The divider is the seam between the two halves, not a gap in the chassis.
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (juce::Rectangle<float> (divider, bounds.getHeight() * (48.0f / 86.0f))
                    .withCentre (bounds.getCentre()));

    if (hasKeyboardFocus (false))
    {
        g.setColour (palette.ember.withAlpha (0.6f));
        g.strokePath (bodyPath, juce::PathStrokeType (1.5f));
    }
}

} // namespace omix
