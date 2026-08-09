#pragma once

#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace omix
{

/**
    The A/B source switch: the largest button in the UI (design §6).

    Two halves of one pill — A is your mix in copper, B is the reference in
    `--data-reference`. The whole control is one hit target: pressing anywhere
    flips the source, because the point of an A/B is that you do not have to
    aim while you are listening.
*/
class ABSwitch final : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    explicit ABSwitch (const Palette&);

    /** Called on every flip, with true meaning "monitor the reference". */
    std::function<void (bool)> onSourceChanged;

    void setReferenceSelected (bool, juce::NotificationType);
    bool isReferenceSelected() const noexcept { return referenceSelected; }

    /** With no clip loaded B has nothing to play, so it stays unlit and the
        switch refuses to move rather than silently doing nothing. */
    void setReferenceAvailable (bool);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit  (const juce::MouseEvent&) override { repaint(); }
    bool keyPressed (const juce::KeyPress&) override;

private:
    void toggle();
    void drawHalf (juce::Graphics&, juce::Rectangle<float>, const juce::String& letter,
                   juce::Colour accent, bool lit, bool roundedOnLeft) const;

    const Palette& palette;
    bool referenceSelected = false;
    bool referenceAvailable = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ABSwitch)
};

} // namespace omix
