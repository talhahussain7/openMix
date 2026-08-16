#pragma once

#include "ABSwitch.h"
#include "BandSoloView.h"
#include "ChassisLayout.h"
#include "ChassisPainter.h"
#include "FrameBudgetTracker.h"
#include "PluginProcessor.h"
#include "FullTrackWaveformView.h"
#include "GalleryView.h"
#include "MonitorSection.h"
#include "ReferenceDrawer.h"
#include "OpenMixLookAndFeel.h"
#include "SpectrumView.h"
#include "StereoView.h"
#include "WaveformView.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <array>

/**
    The chassis: establishes the frame, fixed aspect, and scale range that
    panels, wells and scopes are laid out on top of.
*/
class OpenMixAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                          public juce::FileDragAndDropTarget,
                                          private juce::Timer
{
public:
    explicit OpenMixAudioProcessorEditor (OpenMixAudioProcessor&);
    ~OpenMixAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    //== Reference drop target (spec §5) ======================================
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    // Base size from spec §1; the window scales rather than reflowing.
    //
    // 1280x800 is the mock's 1.6 aspect (it frames at 1600x1000) at a size that
    // fits a laptop screen at 100%. The old 1680x1060 base was larger than a
    // 14" display in logical points, so the plugin opened clipped before the
    // user had touched the scale control.
    static constexpr int baseWidth  = 1280;
    static constexpr int baseHeight = 800;

    // The mock's own frame. Every dimension in this file is quoted in its
    // pixels and scaled through px() below, so the layout is the mock's at any
    // window size rather than the mock's only at 100%.
    static constexpr float mockWidth  = 1600.0f;
    static constexpr float mockHeight = 1000.0f;

    // The mock's COMPACT VERTICAL VIEW frame: a 344 px strip. Compact is a
    // different arrangement at a different aspect, not the wide layout squeezed,
    // so it gets its own base size and its own mock width to scale against.
    static constexpr float compactMockWidth  = 344.0f;
    static constexpr float compactMockHeight = 1000.0f;
    static constexpr int compactBaseWidth  = 310;
    static constexpr int compactBaseHeight = 900;

    //== View modes (ticket "Scope arrangement and view modes") ===============
    /** Which scope owns the main pane; the other two fall back to the lower
        row's slots in this order. */
    enum class MainScope { spectrum, waveform, stereo };

private:
    /** A mock pixel in this window's pixels. */
    float pxf (float mockPixels) const noexcept
    {
        return mockPixels * (float) getWidth() / (compactMode ? compactMockWidth : mockWidth);
    }
    int   px  (float mockPixels) const noexcept { return juce::roundToInt (pxf (mockPixels)); }

    /** Corner radii are quoted in mock pixels too (design §5, "never larger"),
        so they have to scale with everything else or the milled read breaks at
        150%. */
    float radiusFor (float mockRadius) const noexcept { return pxf (mockRadius); }

    void timerCallback() override;

    //== timerCallback() sub-polls, one concern each (see timerCallback() itself
    //   for the fixed order they run in — do not reorder without checking for
    //   dependencies between them, e.g. pollReferenceStatus() feeding LINK
    //   re-alignment). ====================================================
    /** Concern 1: republish host transport into LoopRegions (spec §4), plus
        the spectrum's slope-tilt gate, which rides the same transport read. */
    void pollTransport (const omix::TransportInfo& transportInfo);
    /** Concern 2: push the host's tempo/time-signature into the waveform
        engine, which sizes bar-length oscilloscope time bases from it. */
    void pollTempo (const omix::TransportInfo& transportInfo);
    /** Concern 3: fan the (host-automatable) bypass parameter out to every
        view that dims for it. Polled rather than only pushed from
        toggleBypass() since automation can flip it with no click here. */
    void pollBypassDimming();
    /** Concern 4: diff the reference player's status against the last-seen
        copy and propagate any change (loaded/name/message/gain), including
        re-arming LINK alignment on a reference swap. */
    void pollReferenceStatus();
    /** Concern 5: once an armed alignment pass reports complete, lock (or
        fail to lock) transport-following exactly once per pass. */
    void pollAlignment();
    /** Concern 6 + snapshot pull: reset analysis state on transport stop,
        then (while playing) pull the analysis engine's latest snapshot into
        the scopes. Kept as one method since both branches key off the same
        transportInfo.isPlaying edge. */
    void pollAnalysisSnapshot (const omix::TransportInfo& transportInfo);
    /** Concern 7: automatic 60->30 fps degrade once frame time stays over
        budget for 2 s running. */
    void pollFrameBudget();

    /** State ChassisPainter::paintFooter() needs beyond the ChassisRects it
        already gets - assembled fresh each paint() from the editor's own
        member state (loop selection, reference status, trim proportions...). */
    ChassisFooterState footerState() const;

    //== View modes ===========================================================
    /** Where a scope lives right now: the main pane if it is promoted,
        otherwise one of the lower row's slots. Empty means "not shown in this
        view mode", which is also what drives visibility. */
    juce::Rectangle<int> areaForScope (MainScope) const;
    void applyViewVisibility();
    void setMainScope (MainScope);
    void setFullView (bool);

    /** Each scope's own expand button (top-right of its frame) reads FULL
        engaged only while it is both the promoted main scope and FULL is on -
        a demoted mini view's button always means "promote and go full". */
    void updateExpandButtons();

    void setCompactMode (bool);
    void applySizeConstraints();

    void loadReference (const juce::File&);
    void setLinkEnabled (bool);

    //== Analyzer trim knob drags (ticket "Analyzer trims and readouts") ======
    // SMOOTH/RANGE/AVG WIN share one undoable drag gesture, keyed by their
    // index into trimKnobAreas. TILT was removed - it never had an engine
    // parameter behind it (the analyzer's own slope toolbar owns tilt).
    class SetTrimProportionAction;
    void setTrimProportionDirect (int knobIndex, float proportion);
    void applyTrimProportion (int knobIndex, float proportion);
    int draggingTrimKnob = -1;
    float trimDragStartProportion = 0.0f;

    OpenMixAudioProcessor& processorRef;

    omix::OpenMixLookAndFeel lookAndFeel;

    // Several controls now carry an icon instead of a word (FREEZE, the
    // view-mode group, LINK), which only works if hovering tells you what they
    // are. Nothing showed tooltips before this - the components had already
    // been calling setTooltip() into a void.
    //
    // Declared after lookAndFeel so it is destroyed first: it is a Component
    // and would otherwise outlive the LookAndFeel it draws itself with.
    juce::TooltipWindow tooltipWindow { this, 600 };

    // Every rect layOutChassis()/layOutCompact() used to compute and stash as
    // separate member fields, now one struct computed once per resize by
    // ChassisLayout - see resized(). paint() only reads it through
    // ChassisPainter; it never re-derives a rectangle resized() already owns.
    ChassisRects layout;

    // BYPASS (ticket): a real host-automatable APVTS bool, so it lives in the
    // header next to the other global toggles rather than owning its own
    // bool here — engaged state is always read straight off the parameter.
    bool isBypassed() const noexcept;
    void toggleBypass();

    MainScope mainScope = MainScope::spectrum;

    // FULL gives the main scope the whole workspace, meter rail included -
    // that is what "over the workspace" means. COMPACT switches to the mock's
    // vertical strip.
    bool fullView = false;
    bool compactMode = false;

    // Edge-detects transport stop, which resets the analysis to zero.
    bool wasPlaying = false;

    // SMOOTH, RANGE, AVG WIN knobs in the footer (design §5), each a drag
    // proportion in [0, 1]. TILT was removed (never had an engine parameter).
    // Their rects live on layout.trimKnobAreas.
    // Off by default: confirmed against SPAN's own Spectrum Mode Editor
    // (Smooth: OFF) that this matches SPAN's real shipped default - the
    // earlier "spikier than SPAN" comparison was INST vs SPAN's default
    // RT AVG type, not a frequency-smoothing mismatch (see avgButton default
    // in SpectrumView.h).
    float smoothProportion = 0.0f;

    // 0.0 -> 60 dB (SpectrumEngine::rangeDbFor's bottom of its 60-120 range),
    // matching SPAN's own default -78..-18 dB (60 dB) span.
    float rangeProportion = 0.0f;

    // ~0.0526 -> 1.0 s (SpectrumEngine::averageWindowSecondsFor's 0.5-10 s
    // range), matching SPAN's own default "Avg Time" of 1000 ms.
    float avgWinProportion = 0.5f / 9.5f;

    // LINK, drawn in the footer and read by the scope. Off by default: the
    // second analyser only earns its keep once you are actually comparing.
    bool linkEnabled = false;

    // LINK alignment (ticket "LINK: cross-correlation alignment"). `pending`
    // is true from the moment LINK arms a pass until the engine reports
    // complete; `failed` is true once a completed pass came back with no
    // confident match, so the footer can say alignment didn't succeed
    // rather than silently leaving playback unlocked. Reset whenever a new
    // pass is armed.
    bool alignmentPending = false;
    bool alignmentFailed = false;

    /** Arms (or re-arms) one alignment pass against the active reference,
        anchored on the DAW's current transport position. No-op if LINK is
        off or nothing is loaded. */
    void triggerAlignment();

    // UI timer reads the analysis engine's latest snapshot without blocking
    // it (design: analysis pipeline). Starts at 60 fps and steps down to 30
    // if frame time stays over budget for 2 s running.
    omix::AnalysisEngine::Snapshot meterSnapshot;
    double lastTimerCallbackMs = 0.0;
    omix::FrameBudgetTracker frameBudget;

    // Meter rail and footer repaints are triggered on the display's actual
    // vblank rather than off the data timer above - the timer's own period
    // drifts against the compositor's, which is what reads as stutter on the
    // meters even though the data underneath is arriving on schedule.
    std::unique_ptr<juce::VBlankAttachment> vblankAttachment;
    void repaintOnVBlank();

    // The hero view: fills the workspace until the oscilloscope and vectorscope
    // land beneath it.
    omix::SpectrumView spectrum { lookAndFeel.getPalette(), processorRef.getUndoManager(), processorRef.getGuideStore(), processorRef.getBandIsolation() };

    // Lower pane: oscilloscope on the left, vectorscope on the right
    // (design §5 layout). The oscilloscope pane shows the live mix until a
    // reference loads, then swaps to the full-track view over the same
    // rectangle - the mock's "WAVEFORM / TIME" pane is one view, not two.
    omix::WaveformView waveformView { lookAndFeel.getPalette() };
    omix::FullTrackWaveformView fullTrackWaveformView { processorRef.getReferencePlayer(),
                                                        processorRef.getLoopRegions(), lookAndFeel.getPalette() };
    omix::StereoView stereoView { lookAndFeel.getPalette() };

    void updateWaveformPaneMode();

    // The largest control in the UI (design §6), and the slot it switches to.
    omix::ABSwitch abSwitch { lookAndFeel.getPalette() };
    omix::ReferencePlayer::Status referenceStatus;
    std::unique_ptr<juce::FileChooser> fileChooser;
    bool fileDragActive = false;

    // Slots, blind A/B and level matching: a collapsible strip anchored just
    // above the footer so it does not disturb the chassis layout when closed.
    omix::ReferenceDrawer referenceDrawer { processorRef.getReferencePlayer(), lookAndFeel.getPalette() };
    void layOutReferenceDrawer();

    // Tracks the drawer's open/closed state across layout calls so only an
    // actual toggle animates (juce::ComponentAnimator) - a window resize
    // while the drawer is already open just re-lays-out at the new size.
    bool referenceDrawerWasOpen = false;

    // Stereo / mono / mid / side monitor toggles plus MONO SUM (ticket
    // "Monitor section"). Lands in the mock's MONITOR panel, below band
    // solo; monitorArea is computed in layOutChassis() same as every other
    // fixed region.
    omix::MonitorSection monitorSection { lookAndFeel.getPalette() };

    // Band solo (ticket "Band isolation"). Hotkeys 1-8 are handled in
    // keyPressed(); the view owns clicks, right-click range editing and edge
    // drags. Lands in the mock's BAND SOLO panel, above the monitor section;
    // bandSoloArea is computed in layOutChassis() same as every other fixed
    // region.
    omix::BandSoloView bandSoloView { lookAndFeel.getPalette(), processorRef.getBandIsolation() };

    // Development surface for checking the design system against the mock.
    // Hidden by default; Cmd+Shift+G toggles it.
    omix::GalleryView gallery { lookAndFeel.getPalette() };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OpenMixAudioProcessorEditor)
};
