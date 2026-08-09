#pragma once

#include "BandIsolation.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

namespace omix
{

/**
    The BAND SOLO panel (ticket "Band isolation", mock's "BAND SOLO" strip).

    Eight numbered buttons, hotkeys 1-8 owned by the editor (press again to
    clear), and a thin position strip beneath them that shows the soloed
    band's span across 20 Hz - 20 kHz. Right-click a button to type an exact
    range; drag either edge of the highlighted span to resize it by ear.
*/
class BandSoloView final : public juce::Component
{
public:
    BandSoloView (const Palette&, BandIsolation&);
    ~BandSoloView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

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
    static constexpr float stripLoHz = 20.0f;
    static constexpr float stripHiHz = 20000.0f;

    /** log-frequency position, 0-1, across the strip. */
    static float xForHz (float hz) noexcept;
    static float hzForX (float x) noexcept;

    int edgeHitTest (juce::Point<float> stripLocal) const;   // -1 none, 0 lo edge, 1 hi edge
    int buttonHitTest (juce::Point<float> local) const;      // -1 none, else band index
    void showRangeEditor (int bandIndex);
    juce::String shortLabel (int bandIndex) const;

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    const Palette& livePalette;
    Palette palette;
    bool bypassed = false;
    BandIsolation& bandIsolation;

    // Every rectangle is computed once in resized() and only read afterwards.
    // stripArea() used to re-derive itself from getLocalBounds() on each paint
    // and each hit-test with its own copy of the padding numbers, which is how
    // it drifted out of step with the button row above it.
    std::array<juce::Rectangle<float>, BandIsolation::numBands> buttonAreas;
    juce::Rectangle<float> headerArea, buttonRowArea, strip;

    // Font sizes follow the panel, since the panel is scaled by the editor and
    // fixed point sizes were what made the labels collide at the default
    // window size.
    float headerFontHeight = 10.0f, numberFontHeight = 15.0f, labelFontHeight = 9.0f;

    // Which band's edges the strip is currently showing/dragging - the
    // soloed band while one is soloed, otherwise the last one interacted
    // with, so right-clicking a band you have not soloed still lets you drag
    // its edges on the strip immediately after.
    int editingBand = 0;
    int draggingEdge = -1;   // -1 none, 0 lo, 1 hi
    bool dragGestureOpen = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BandSoloView)
};

} // namespace omix
