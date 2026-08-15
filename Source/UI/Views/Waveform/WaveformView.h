#pragma once

#include "AnalysisEngine.h"
#include "IconPaths.h"
#include "MiniSlotPromotable.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <deque>
#include <functional>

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

    /** LINK, owned by the footer button. The reference trace is only drawn
        while both signals are being analysed, so this gates it - same
        pattern as SpectrumView::setLinkEnabled(). */
    void setLinkEnabled (bool);
    bool isLinkEnabled() const noexcept { return linkEnabled; }

    /** The timebase control's current selection, so PluginEditor can seed it
        from (and keep it in sync with) the engine it drives. */
    void setTimeBase (WaveformEngine::TimeBase, juce::NotificationType = juce::sendNotificationSync);
    WaveformEngine::TimeBase getTimeBase() const noexcept { return timeBase; }

    /** Fires when the user picks a different entry in the timebase control.
        The engine itself lives on the processor, not here — same reason
        SpectrumView's CAPTURE CURVE hands its result back up rather than
        touching the engine directly. */
    std::function<void (WaveformEngine::TimeBase)> onTimeBaseChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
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
        view is the main scope. Set directly: `waveformView.promotable.onRequestPromote = ...`. */
    void setFullViewEngaged (bool shouldBeEngaged) { promotable.setFullViewEngaged (shouldBeEngaged); }

    // Owns promoted/hover state, the expand button and its callbacks, and the
    // hover-affordance paint routine - see CONTEXT.md, "Promoted / demoted".
    MiniSlotPromotable promotable;

private:
    /** Design §6: traces fade to nothing over 400 ms. */
    static constexpr double persistenceMs = 400.0;

    /** Ceiling on the trail. At 60 fps 400 ms would be 24 paths; drawing that
        many costs more than the trail is worth, so the trail is sampled at
        roughly 25 ms intervals instead and each path keeps its own age. */
    static constexpr size_t maxTrailPaths = 16;
    static constexpr double trailIntervalMs = 25.0;

    juce::Path buildTrace (const WaveformEngine::Trace&) const;
    static juce::String labelFor (WaveformEngine::TimeBase);
    void paintCursorReadout (juce::Graphics&);

    /** Amplitude (-1..1) to dBFS, floored the same as SpectrumEngine::floorDb. */
    static float amplitudeToDb (float amplitude) noexcept;

        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    // The bypassed bool itself lives on promotable (promotable.isBypassed()).
    const Palette& livePalette;
    Palette palette;

    // Timebase control (spec: "The view exposes a control for picking the
    // timebase"). A combo box rather than a cycling button — four options
    // read better as a picker than as repeated clicks.
    juce::ComboBox timeBaseCombo;
    WaveformEngine::TimeBase timeBase = WaveformEngine::TimeBase::fast;

    struct AgedTrace { juce::Path path; double timeMs; };
    std::deque<AgedTrace> trail;   // oldest first
    double lastTrailTimeMs = 0.0;

    juce::Path current;
    bool triggered = false;

    // The reference clip's own trace, overlaid while LINK is engaged - no
    // phosphor trail of its own, just the live outline, in
    // palette.dataReference rather than dataPrimary.
    juce::Path referenceCurrent;
    bool referenceValid = false;
    bool linkEnabled = false;
    bool hasReferenceTrace() const noexcept { return linkEnabled && referenceValid; }

    // Cached raw per-column data behind `current`/`referenceCurrent`, so the
    // hover readout can look up an exact amplitude at a column without
    // re-deriving it from the Path (mirrors SpectrumView's curveDb arrays).
    WaveformEngine::Trace snapshotTrace {}, referenceSnapshotTrace {};

    // Cursor readout position (mirrors SpectrumView's cursorPosition); the
    // hover boolean itself lives on promotable, shared with the promote
    // affordance.
    juce::Point<float> cursorPosition;

    juce::Rectangle<int> headerArea, titleArea, readoutArea, wellArea, plotArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformView)
};

} // namespace omix
