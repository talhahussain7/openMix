#pragma once

#include "AnalysisEngine.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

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

    // Density buckets, coolest first. A segment joining two points that landed
    // close together means the trace passed slowly through there, which is
    // where the cloud is dense - those warm towards ember (design §6).
    static constexpr int numDensityLayers = 4;
    std::array<juce::Path, numDensityLayers> cloudLayers;

    StereoEngine::Result stereo;

    // Width zoom of the mock: x1 to x4, one decimal.
    juce::Slider zoom { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };

    juce::Rectangle<int> headerArea, scopeArea, zoomArea, correlationArea, readoutArea;
    juce::Rectangle<float> scopeCircle;   // the square the goniometer draws in

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoView)
};

} // namespace omix
