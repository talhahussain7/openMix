#pragma once

#include "AnalysisEngine.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace omix
{

/**
    The STEREO panel of the mock: goniometer well, zoom slider, correlation bar
    and the bass-mono / width readouts beneath it.

    Same rendering rule as the spectrum — the Lissajous geometry is built into
    Paths when a snapshot lands, never inside paint().
*/
class StereoView final : public juce::Component
{
public:
    explicit StereoView (const Palette&);

    /** UI thread, once per timer tick. */
    void setSnapshot (const AnalysisEngine::Snapshot&);

    void paint (juce::Graphics&) override;
    void resized() override;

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
    void rebuildCloud();

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    const Palette& livePalette;
    Palette palette;
    bool bypassed = false;

    // Each analysis point stamped as its own screen-space position. Density
    // reads visually through natural overlap of alpha-blended dots when
    // painted, rather than a separate density calculation (design §6).
    std::vector<juce::Point<float>> cloudPoints;

    StereoEngine::Result stereo;

    // Width zoom of the mock: x1 to x4, one decimal.
    juce::Slider zoom { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };

    juce::Rectangle<int> headerArea, scopeArea, zoomArea, correlationArea, readoutArea;
    juce::Rectangle<float> scopeCircle;   // the square the goniometer draws in

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoView)
};

} // namespace omix
