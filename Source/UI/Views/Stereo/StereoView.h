#pragma once

#include "AnalysisEngine.h"
#include "IconPaths.h"
#include "MiniSlotPromotable.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace omix
{

/**
    The STEREO panel of the mock: goniometer well, correlation bar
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

    /** LINK, owned by the footer button. The reference cloud is only drawn
        while both fields are being analysed, so this gates it - same pattern
        as SpectrumView::setLinkEnabled(). */
    void setLinkEnabled (bool);
    bool isLinkEnabled() const noexcept { return linkEnabled; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    /** BYPASS dims and desaturates the whole workspace, not just the
        spectrum (design: html bypassFilter). Every colour this view draws with
        comes from `palette`, so swapping that one copy for the dimmed variant
        is the whole effect. Lifecycle (redundant-call guard, state) lives on
        `promotable`; the constructor registers the dim-palette-swap-and-repaint
        side effect as `promotable.onBypassedChanged`. */
    void setBypassed (bool shouldBeBypassed) { promotable.setBypassed (shouldBeBypassed); }

    /** Whether this view is currently the promoted main scope, as opposed to
        sitting demoted in a mini lower-row slot. Kept in sync by PluginEditor
        whenever the promoted scope changes or the layout recomputes. */
    void setPromoted (bool shouldBePromoted) { promotable.setPromoted (shouldBePromoted); }

    /** Fires when the user clicks this view while it is demoted to a mini
        slot - PluginEditor wires this to setMainScope() the same way the
        SPECTR/WAVE/VECTOR toolbar buttons already do. Never fires while this
        view is the main scope. Set directly: `stereoView.promotable.onRequestPromote = ...`. */
    void setFullViewEngaged (bool shouldBeEngaged) { promotable.setFullViewEngaged (shouldBeEngaged); }

    // Owns promoted/hover state, the expand button and its callbacks, and the
    // hover-affordance paint routine - see CONTEXT.md, "Promoted / demoted".
    MiniSlotPromotable promotable;

private:
    void rebuildCloud();

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    // The bypassed bool itself lives on promotable (promotable.isBypassed()).
    const Palette& livePalette;
    Palette palette;

    // Each analysis point stamped as its own screen-space position. Density
    // reads visually through natural overlap of alpha-blended dots when
    // painted, rather than a separate density calculation (design §6).
    std::vector<juce::Point<float>> cloudPoints;

    // The reference clip's cloud, built and drawn the same way, in
    // activePalette.dataReference rather than dataPrimary - only populated
    // while hasReferenceCloud() is true.
    std::vector<juce::Point<float>> referenceCloudPoints;

    bool hasReferenceCloud() const noexcept { return linkEnabled && referenceValid; }

    StereoEngine::Result stereo;
    StereoEngine::Result referenceStereo;
    bool referenceValid = false;
    bool linkEnabled = false;

    juce::Rectangle<int> headerArea, scopeArea, correlationArea, readoutArea;
    juce::Rectangle<float> scopeCircle;   // the square the goniometer draws in

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoView)
};

} // namespace omix
