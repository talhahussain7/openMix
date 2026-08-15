#pragma once

#include "AnalysisEngine.h"
#include "BandIsolation.h"
#include "GuideStore.h"
#include "IconPaths.h"
#include "MiniSlotPromotable.h"
#include "Theme.h"

#include <juce_opengl/juce_opengl.h>

#include <functional>

namespace omix
{

/**
    The main analyzer scope: toolbar with the slope selector on top, spectrum
    well beneath. The mix-vs-reference comparison lives in the hover readout
    (paintCursorReadout()) rather than a separate delta strip - hovering the
    well shows frequency, MIX/REF level and their difference at that exact
    point, with a dot marking each curve (design §5 mock, "ANALYZE").

    Rendering rule from spec §2: the curve is a pre-built Path rebuilt only when
    a new snapshot lands or the slope changes — never per frame. The GL context
    then redraws the same geometry as often as it likes for free.
*/
class SpectrumView final : public juce::Component
{
public:
    /** `undoManagerIn` is the processor's own UndoManager (also LoopRegions'),
        so the target-line drag is one Cmd+Z away from gone the same way a
        loop-region drag is. `guideStoreIn` is the processor's own GuideStore,
        so a saved guide set outlives this editor. */
    SpectrumView (const Palette&, juce::UndoManager& undoManagerIn, GuideStore& guideStoreIn, BandIsolation& bandIsolationIn);
    ~SpectrumView() override;

    /** UI thread, once per timer tick. Rebuilds the curves and repaints only if
        the incoming data differs from what is already drawn. */
    void setSnapshot (const AnalysisEngine::Snapshot&);

    /** LINK, owned by the footer button. The reference curve and the delta are
        only meaningful while both spectra are being analysed, so this gates
        both of them. */
    void setLinkEnabled (bool);
    bool isLinkEnabled() const noexcept { return linkEnabled; }

    /** The name shown beside the reference swatch in the legend; empty when no
        clip is loaded. */
    void setReferenceName (const juce::String&);

    /** The captured target curve, drawn dashed over the mix. */
    void setTargetCurve (const TargetCurve&);

    /** Fires when CAPTURE CURVE is pressed with a live reference curve to take.
        The store lives on the processor, not here — a curve that vanished when
        the editor closed would not be a store. */
    std::function<void (const std::array<float, SpectrumEngine::numPoints>&)> onCaptureCurve;

    /** RANGE trim: the well's vertical span, spec-adjacent 60-120 dB (the
        HTML mock's own knob range). Ceiling stays 0 dB; only the floor moves. */
    void setDisplayRangeDb (float rangeDb);

    /** Gates the slope tilt: at rest (nothing playing) curveDb sits at a flat
        floor with no real signal behind it, so tilting it with slopeGainDb()
        would just be drawing a diagonal line over silence. Independent of
        whatever gates the setSnapshot() timer — a stale path from before
        playback stopped still needs to be rebuilt untilted. */
    void setSignalActive (bool isActive);

    /** Mirrors the processor's bypass parameter: while true, paint() draws
        with palette.bypassedDim() instead of the live palette (design match
        for the mock's workspace filter). Lifecycle (redundant-call guard,
        state) lives on `promotable`; the constructor registers a plain repaint
        as `promotable.onBypassedChanged` - the actual palette swap happens
        lazily in paint() from promotable.isBypassed(). */
    void setBypassed (bool shouldBeBypassed) { promotable.setBypassed (shouldBeBypassed); }

    /** Whether this view is currently the promoted main scope, as opposed to
        sitting demoted in a mini lower-row slot. Kept in sync by PluginEditor
        whenever the promoted scope changes or the layout recomputes. The
        constructor registers the GL context attach/detach (below) plus
        resized()/repaint() as `promotable.onPromotedChanged`. */
    void setPromoted (bool shouldBePromoted) { promotable.setPromoted (shouldBePromoted); }

    /** Fires when the user clicks this view while it is demoted to a mini
        slot - PluginEditor wires this to setMainScope() the same way the
        SPECTR/WAVE/VECTOR toolbar buttons already do. Never fires while this
        view is the main scope. Set directly: `spectrum.promotable.onRequestPromote = ...`. */
    void setFullViewEngaged (bool shouldBeEngaged) { promotable.setFullViewEngaged (shouldBeEngaged); }

    // Owns promoted/hover state, the expand button and its callbacks, and the
    // hover-affordance paint routine - see CONTEXT.md, "Promoted / demoted".
    MiniSlotPromotable promotable;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    /** GL context creation/attachment can block on window-server/GPU-driver
        setup, so it must not happen synchronously in the constructor (many
        hosts construct the editor on a thread they are themselves
        synchronously waiting on). Deferred here until the component is
        actually showing in a real top-level window, attached once. */
    void parentHierarchyChanged() override;

private:
    void rebuildPaths();
    void layOutWells();
    void layOutPlacementBar();
    void refreshMixCurve();

    void promptSaveGuideSet();
    juce::Rectangle<float> guideZoneBounds (const GuideZone&) const noexcept;
    void refreshGuideZoneAreas();

    void paintToolbar (juce::Graphics&);
    void paintScopeWell (juce::Graphics&);
    void paintBandFocusOverlay (juce::Graphics&);
    void paintLegend (juce::Graphics&);
    void paintCursorReadout (juce::Graphics&);
    void paintGuideZones (juce::Graphics&);
    void paintPlacementBar (juce::Graphics&);

    /** Display dB for point i: raw analysis plus the slope tilt. Delta is taken
        between two of these, per spec §3 — after correction, not before. */
    float displayDbAt (const std::array<float, SpectrumEngine::numPoints>&, int i) const noexcept;

    bool hasReferenceCurve() const noexcept { return linkEnabled && referenceValid; }

    float xForFrequency (float hz) const noexcept;
    float frequencyForX (float x) const noexcept;
    float yForDecibels (float db) const noexcept;
    float yForTargetLine (float db) const noexcept;

    bool isOverTargetHandle (juce::Point<float>) const noexcept;

    //== Undoable target-line drag =============================================
    class SetTargetLineAction;
    void setTargetLineDirect (float db);

    //== Undoable guide-zone drag (ticket "Placement guides") =================
    class SetGuideZoneAction;
    void setGuideZoneDirect (GuideZone);
    bool isOverSelectedZone (juce::Point<float>) const noexcept;

    juce::UndoManager& undoManager;
    GuideStore& guideStore;
    BandIsolation& bandIsolation;

    const Palette& palette;

    // The palette paint() actually draws with: a straight copy of `palette`
    // normally, `palette.bypassedDim()` while bypassed (see setBypassed()).
    // The bypassed bool itself lives on promotable (promotable.isBypassed()).
    Palette activePalette { Palette::dark() };

    // Slope options of spec §3, default +4.5 dB/oct (the perceptual tilt).
    static constexpr float slopeOptions[] { 0.0f, 1.0f, 3.0f, 4.5f, 6.0f };
    static constexpr size_t defaultSlopeIndex = 3;
    float slope = slopeOptions[defaultSlopeIndex];

    std::array<juce::TextButton, 5> slopeButtons;

    // "CAPTURE", not "CAPTURE CURVE" - the camera icon beside it already says
    // what is being captured, and the longer form clipped to "CAPTURE CURV".
    juce::TextButton captureButton { "CAPTURE" };

    // AVG / INST (ticket "Analyzer trims and readouts"): AVG is the default,
    // matching SPAN's own default analyzer type ("RT AVG") - SPAN's jagged,
    // high-resolution look comes from numPoints/SMOOTH=off, not from reading
    // unaveraged; SPAN's own default Avg Time is 1000 ms, not zero.
    juce::TextButton avgButton { "AVG" }, instButton { "INST" };
    bool useAveragedCurve = true;

    // FREEZE holds whichever curve (AVG or INST) is on screen at the moment
    // it's pressed - frozenCurveDb is a plain copy, not a mode, so releasing
    // it just resumes reading the live snapshot again.
    juce::TextButton freezeButton { "FREEZE" };
    bool frozen = false;
    std::array<float, SpectrumEngine::numPoints> frozenCurveDb;

    juce::Rectangle<int> toolbarArea, wellArea, plotArea, placementBarArea, slopeLabelArea;

    // Below this width the toolbar's SLOPE/dB-oct/AVG/INST/CAPTURE controls
    // and the whole PLACEMENT bar no longer fit without clipping - matches
    // the mock's own compact breakpoint, which drops the same set. Computed
    // in resized() from getWidth(), not pushed in from PluginEditor: this
    // component is placed at whatever width the current view mode leaves it,
    // in both full and compact layouts, so measuring its own bounds is the
    // one place that is always right.
    static constexpr int narrowThresholdPx = 520;

    // Between the two thresholds the full toolbar overflows - the lower pane in
    // WAVE/VECTOR view leaves the spectrum around 520 px, where the wide row's
    // ~720 px of fixed-width controls used to overlap each other. That band
    // keeps every control and drops the words instead: tighter cells, no
    // "ANALYZE · SPECTRUM" sign-off, Δ and the camera as glyphs alone.
    static constexpr int wideThresholdPx = 720;

    bool narrow = false;
    bool tightToolbar = false;

    //== Placement guides (ticket "Placement guides") ==========================
    juce::TextButton guidesButton { "GUIDES" };
    // Icons, not the ◀ ▶ geometric-shape codepoints: those render at whatever
    // size and baseline the fallback font decides, which is why they sat high
    // in their buttons. See the constructor, which sets the icon property.
    juce::TextButton prevElementButton, nextElementButton;
    juce::TextButton saveGuideSetButton { "SAVE GUIDE SET" };
    juce::ComboBox genreCombo;
    juce::Rectangle<int> elementLabelArea;

    bool guidesEnabled = true;

    bool draggingZone = false;
    juce::Point<float> zoneDragStartMouse;
    GuideZone zoneDragStartZone;

    std::array<juce::Rectangle<float>, numGuideElements> guideZoneAreas;

    std::array<float, SpectrumEngine::numPoints> curveDb, referenceCurveDb;

    // AVG/INST and FREEZE are UI clicks with no new audio behind them, so
    // they re-derive curveDb from the last snapshot rather than waiting for
    // setSnapshot() to be called again with different data.
    AnalysisEngine::Snapshot lastSnapshot;

    bool referenceValid = false;
    bool linkEnabled = false;

    // RANGE trim: the well's vertical span. Ceiling is always 0 dB. Bounds
    // live in SpectrumEngine (single source of truth, ticket "Analysis graph
    // correctness"); only the default is view-local.
    static constexpr float defaultDisplayRangeDb = 60.0f;   // SPAN's own default (-78..-18 dB)
    float displayRangeDb = defaultDisplayRangeDb;

    // Gates the slope tilt in displayDbAt() — see setSignalActive().
    bool signalActive = false;

    juce::String referenceName;

    TargetCurve target;

    // The draggable target line (spec-adjacent mock control, distinct from
    // the multi-point captured TargetCurve above): one flat dB level, dragged
    // by its handle at the well's right edge. Default matches the mock.
    float targetLineDb = -22.0f;
    bool draggingTargetLine = false;
    juce::Rectangle<float> targetHandleArea;

    // Cursor readout position (ticket): frequency and level under the
    // pointer while it sits over the well. The hover boolean itself lives on
    // promotable, shared with the promote affordance.
    juce::Point<float> cursorPosition;

    juce::Path curveStroke, curveFill;
    juce::Path referenceStroke, referenceFill;
    juce::Path targetStroke;

    // Scope rendering is GL-backed per spec §2; the context owns this component's
    // repaints for as long as it is attached, which means paint() runs on the
    // GL thread rather than the message thread. setSnapshot()/refreshMixCurve()/
    // setTargetCurve()/setDisplayRangeDb() etc mutate curveDb/curveStroke/
    // curveFill/... on the message thread, so every one of those mutations and
    // paint() itself take this lock to stop the GL thread from reading a Path
    // or array the message thread is mid-write on.
    juce::CriticalSection stateLock;

    juce::OpenGLContext openGLContext;
    bool glContextAttached = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrumView)
};

} // namespace omix
