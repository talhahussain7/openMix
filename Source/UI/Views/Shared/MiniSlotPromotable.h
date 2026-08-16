#pragma once

#include "Fonts.h"
#include "IconPaths.h"
#include "Materials.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace omix
{

/**
    Shared promote/expand behaviour for the three lower-row scopes
    (SpectrumView, StereoView, WaveformView) - "Promoted /
    demoted (mini-slot promotion)".

    Composed (not inherited) into each view: JUCE requires the Component
    itself to receive mouse events, so the owning view still declares its own
    mouseEnter/mouseMove/mouseExit and just forwards into setHovering(), and
    still calls layOutButton()/paintAffordance() from its own resized()/
    paint(). The expandButton is built here but only becomes a real child
    Component once the owner calls attachTo().
*/
class MiniSlotPromotable
{
public:
    /** Owning view must call this once, in its constructor, so expandButton
        becomes a child of the actual juce::Component (a non-Component member
        can't addAndMakeVisible into itself). */
    void attachTo (juce::Component& owner)
    {
        expandButton.getProperties().set ("icon", (int) icons::Icon::maximize);
        expandButton.setButtonText ({});
        expandButton.setTooltip ("Expand this view to fill the workspace");
        expandButton.onClick = [this] { if (onRequestExpand != nullptr) onRequestExpand(); };
        owner.addAndMakeVisible (expandButton);
    }

    bool isPromoted() const noexcept { return promoted; }

    /** Whether this view is currently the promoted main scope, as opposed to
        sitting demoted in a mini lower-row slot. Guarded against redundant
        calls; fires `onPromotedChanged` (set once by the owning view, e.g. in
        its constructor) for whatever view-specific work follows - a plain
        repaint for WaveformView/StereoView, GL context attach/detach plus
        repaint for SpectrumView (see CONTEXT.md, "Promoted / demoted"). */
    void setPromoted (bool shouldBePromoted)
    {
        if (promoted == shouldBePromoted)
            return;

        promoted = shouldBePromoted;

        if (onPromotedChanged != nullptr)
            onPromotedChanged();
    }

    bool isBypassed() const noexcept { return bypassed; }

    /** Mirrors the processor's bypass parameter (design: html bypassFilter).
        Guarded against redundant calls; fires `onBypassedChanged` for the
        owning view's own dim-palette swap and repaint. */
    void setBypassed (bool shouldBeBypassed)
    {
        if (bypassed == shouldBeBypassed)
            return;

        bypassed = shouldBeBypassed;

        if (onBypassedChanged != nullptr)
            onBypassedChanged();
    }

    /** Fires after setPromoted() actually changes state. */
    std::function<void()> onPromotedChanged;

    /** Fires after setBypassed() actually changes state. */
    std::function<void()> onBypassedChanged;

    bool isHovering() const noexcept { return hovering; }
    void setHovering (bool shouldBeHovering) { hovering = shouldBeHovering; }

    /** Swaps the expand button's glyph between maximize/minimize so it always
        reads what a click will do next. */
    void setFullViewEngaged (bool shouldBeEngaged)
    {
        expandButton.getProperties().set ("icon", (int) (shouldBeEngaged ? icons::Icon::minimize : icons::Icon::maximize));
        expandButton.setToggleState (shouldBeEngaged, juce::dontSendNotification);
        expandButton.repaint();
    }

    /** Fires when the user clicks the owning view while it is demoted. */
    std::function<void()> onRequestPromote;

    /** Fires when expandButton is clicked. */
    std::function<void()> onRequestExpand;

    /** Top-right corner of `frameArea` (the view's own well/scope rect),
        clear of whatever else sits in that frame. */
    void layOutButton (juce::Rectangle<int> frameArea)
    {
        expandButton.setBounds (frameArea.getRight() - margin - buttonSize, frameArea.getY() + margin,
                                buttonSize, buttonSize);
        expandButton.toFront (false);
    }

    /** Hover-dim + "Click to expand", shown only while demoted and hovered.
        Call from the owning view's paint(). `textColour` is the view's own
        "bright text" colour (e.g. palette.slate100), so the affordance stays
        in step with whatever palette (dim/bypassed or not) the view is
        currently painting with. */
    void paintAffordance (juce::Graphics& g, juce::Rectangle<int> bounds, juce::Colour textColour) const
    {
        if (promoted || ! hovering)
            return;

        auto boundsF = bounds.toFloat();

        g.setColour (juce::Colours::black.withAlpha (alpha::miniHoverDim));
        g.fillRoundedRectangle (boundsF, radius::panel);

        materials::drawIlluminatedText (g, "Click to expand", boundsF,
                                        fonts::sectionHeader (12.0f), textColour,
                                        juce::Justification::centred);
    }

private:
    static constexpr int margin = 6;
    static constexpr int buttonSize = 20;

    bool promoted = false;
    bool bypassed = false;
    bool hovering = false;

    juce::TextButton expandButton;
};

} // namespace omix
