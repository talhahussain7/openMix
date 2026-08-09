#pragma once

#include "AnalysisEngine.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <deque>

namespace omix
{

/**
    The OSCILLOSCOPE pane of the workspace: a live trace over a dashed trigger
    hairline, with phosphor persistence behind it.

    Persistence is the module's distinguishing move (design §6) — older traces
    decay through copper-deep to transparent over 400 ms. It is motion, so it
    goes away entirely when the user has asked for less of it (spec §5,
    `Desktop::isAnimationEnabled`).
*/
class WaveformView final : public juce::Component
{
public:
    explicit WaveformView (const Palette&);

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
    /** Design §6: traces fade to nothing over 400 ms. */
    static constexpr double persistenceMs = 400.0;

    /** Ceiling on the trail. At 60 fps 400 ms would be 24 paths; drawing that
        many costs more than the trail is worth, so the trail is sampled at
        roughly 25 ms intervals instead and each path keeps its own age. */
    static constexpr size_t maxTrailPaths = 16;
    static constexpr double trailIntervalMs = 25.0;

    juce::Path buildTrace (const WaveformEngine::Trace&) const;

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    const Palette& livePalette;
    Palette palette;
    bool bypassed = false;

    struct AgedTrace { juce::Path path; double timeMs; };
    std::deque<AgedTrace> trail;   // oldest first
    double lastTrailTimeMs = 0.0;

    juce::Path current;
    bool triggered = false;

    juce::Rectangle<int> headerArea, wellArea, plotArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformView)
};

} // namespace omix
