#include "PluginEditor.h"

#include "Fonts.h"
#include "IconPaths.h"
#include "Materials.h"

/** Perform/undo swap of one trim knob's drag proportion, the same shape as
    SpectrumView's own SetTargetLineAction — a drag calls setTrimProportionDirect()
    freely, then the gesture becomes one undo step once mouseUp closes the
    transaction. */
class OpenMixAudioProcessorEditor::SetTrimProportionAction final : public juce::UndoableAction
{
public:
    SetTrimProportionAction (OpenMixAudioProcessorEditor& ownerIn, int knobIndexIn, float beforeIn, float afterIn)
        : owner (ownerIn), knobIndex (knobIndexIn), before (beforeIn), after (afterIn) {}

    bool perform() override { owner.setTrimProportionDirect (knobIndex, after); return true; }
    bool undo() override    { owner.setTrimProportionDirect (knobIndex, before); return true; }

private:
    OpenMixAudioProcessorEditor& owner;
    int knobIndex;
    float before, after;
};

OpenMixAudioProcessorEditor::OpenMixAudioProcessorEditor (OpenMixAudioProcessor& p)
    : AudioProcessorEditor (&p), processorRef (p)
{
    setLookAndFeel (&lookAndFeel);

    // Fixed aspect, scaled 70-150% rather than reflowed (spec §1).
    setResizable (true, false);
    applySizeConstraints();

    addAndMakeVisible (spectrum);
    addAndMakeVisible (waveformView);
    addChildComponent (fullTrackWaveformView);

    // Oscilloscope timebase: the combo box is the source of a user gesture,
    // the engine on the processor is what actually changes what the trace
    // shows — same split as CAPTURE CURVE above.
    waveformView.onTimeBaseChanged = [this] (omix::WaveformEngine::TimeBase timeBase)
    {
        processorRef.getAnalysisEngine().setWaveformTimeBase (timeBase);
    };

    // Clicking a demoted/mini scope panel promotes it, the same effect as
    // the SPECTR/WAVE/VECTOR toolbar buttons.
    spectrum.promotable.onRequestPromote     = [this] { setMainScope (MainScope::spectrum); };
    waveformView.promotable.onRequestPromote = [this] { setMainScope (MainScope::waveform); };
    stereoView.promotable.onRequestPromote   = [this] { setMainScope (MainScope::stereo); };

    // Expand button, now inside each view's own frame (moved out of the
    // header, item "viewer expand button"): a mini view's click promotes it
    // and goes full in one gesture; the main scope's click just toggles FULL.
    const auto requestExpand = [this] (MainScope scope)
    {
        const auto wasMainScope = mainScope == scope;

        if (! wasMainScope)
            setMainScope (scope);

        // Promoting a demoted view always lands it full; already-main just
        // toggles, the same as the old FULL button did.
        setFullView (! wasMainScope || ! fullView);
    };

    spectrum.promotable.onRequestExpand     = [requestExpand] { requestExpand (MainScope::spectrum); };
    waveformView.promotable.onRequestExpand = [requestExpand] { requestExpand (MainScope::waveform); };
    stereoView.promotable.onRequestExpand   = [requestExpand] { requestExpand (MainScope::stereo); };

    addAndMakeVisible (stereoView);
    addAndMakeVisible (abSwitch);
    addAndMakeVisible (referenceDrawer);
    addAndMakeVisible (monitorSection);
    addAndMakeVisible (bandSoloView);
    addChildComponent (gallery);

    // Monitor section (ticket "Monitor section"): mirrors MonitorProcessor's
    // mode/mono-sum state and pushes UI gestures straight back to it. The
    // processor is the source of truth, same pattern as abSwitch above.
    monitorSection.setMode (processorRef.getMonitorProcessor().getMode(), juce::dontSendNotification);
    monitorSection.setMonoSumEnabled (processorRef.getMonitorProcessor().isMonoSumEnabled(), juce::dontSendNotification);

    monitorSection.onModeChanged = [this] (omix::MonitorProcessor::Mode mode)
    {
        processorRef.getMonitorProcessor().setMode (mode);
    };

    monitorSection.onMonoSumChanged = [this] (bool enabled)
    {
        processorRef.getMonitorProcessor().setMonoSumEnabled (enabled);
    };

    abSwitch.onSourceChanged = [this] (bool referenceSelected)
    {
        processorRef.getReferencePlayer().setReferenceSelected (referenceSelected);
        repaint (layout.footerArea);
    };

    // Every other layout-affecting interaction (compact toggle, full view,
    // lower-collapse, scope change) re-runs the complete resized() pass, which
    // recomputes layout.footerArea/layout.stereoArea/layout.bandSoloArea/layout.waveformArea from scratch.
    // Calling only layOutReferenceDrawer() here made this the one path that
    // trusted those cached rectangles instead of re-deriving them, so a
    // transition that left them stale (a mode switch racing the host's async
    // window resize) stayed stale until the next unrelated resize.
    referenceDrawer.onToggled = [this] { resized(); };

    referenceDrawer.onActiveSlotChanged = [this]
    {
        const auto status = processorRef.getReferencePlayer().getStatus();
        abSwitch.setReferenceAvailable (status.loaded);
        updateWaveformPaneMode();
        repaint (layout.footerArea);
    };

    // The processor already installed a callback here that republishes the
    // selected region into the atomics the audio thread reads — chain onto it
    // rather than replacing it, or selecting a loop point stops reaching
    // playback at all.
    auto& loops = processorRef.getLoopRegions();
    auto publishToPlayback = std::move (loops.onChanged);

    loops.onChanged = [this, publishToPlayback]
    {
        if (publishToPlayback != nullptr)
            publishToPlayback();

        repaint (layout.waveformArea);
    };

    // Capture hands the reference curve to the processor's target store, so it
    // outlives this editor.
    spectrum.onCaptureCurve = [this] (const std::array<float, omix::SpectrumEngine::numPoints>& curve)
    {
        processorRef.getTargetCurve().capture (curve);
        spectrum.setTargetCurve (processorRef.getTargetCurve());
    };

    spectrum.setTargetCurve (processorRef.getTargetCurve());
    setLinkEnabled (linkEnabled);
    updateExpandButtons();

    // Push the trim knobs' starting proportions into the engines they drive,
    // so RANGE/SMOOTH/AVG WIN read true from the first frame instead of only
    // taking effect after the first drag.
    applyTrimProportion (0, smoothProportion);
    applyTrimProportion (1, rangeProportion);
    applyTrimProportion (2, avgWinProportion);

    setWantsKeyboardFocus (true);
    setSize (baseWidth, baseHeight);

    lastTimerCallbackMs = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);

    vblankAttachment = std::make_unique<juce::VBlankAttachment> (this, [this] { repaintOnVBlank(); });
}

OpenMixAudioProcessorEditor::~OpenMixAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void OpenMixAudioProcessorEditor::timerCallback()
{
    const auto transportInfo = processorRef.getTransportInfo();

    pollTransport (transportInfo);
    pollTempo (transportInfo);
    pollBypassDimming();
    pollReferenceStatus();
    pollAlignment();
    pollAnalysisSnapshot (transportInfo);
    pollFrameBudget();
}

void OpenMixAudioProcessorEditor::pollTransport (const omix::TransportInfo& transportInfo)
{
    // Spec §4: a tempo or time-signature change re-resolves every set loop
    // region's seconds from its stored bar position.
    processorRef.getLoopRegions().setTransportInfo (transportInfo);

    // Slope-tilts-silence fix: gate the spectrum's slope tilt on whether
    // there's an actual signal running, independent of whatever gates the
    // setSnapshot() call in pollAnalysisSnapshot().
    spectrum.setSignalActive (transportInfo.isPlaying);
}

void OpenMixAudioProcessorEditor::pollTempo (const omix::TransportInfo& transportInfo)
{
    // Oscilloscope bar-length time bases size their window from the host's
    // current tempo/time signature; the fast time base ignores this.
    processorRef.getAnalysisEngine().setWaveformTempo (transportInfo.bpm, transportInfo.numerator,
                                                        transportInfo.denominator);
}

void OpenMixAudioProcessorEditor::pollBypassDimming()
{
    // Polled rather than only pushed from toggleBypass(): the host can flip
    // this parameter by automation with no click ever going through here.
    // BYPASS dims the whole workspace, not just the spectrum — every analysis
    // pane and the monitor strip go with it, which is what makes the bypassed
    // state readable at a glance rather than a detail in one panel.
    const auto bypassed = isBypassed();
    spectrum.setBypassed (bypassed);
    waveformView.setBypassed (bypassed);
    fullTrackWaveformView.setBypassed (bypassed);
    stereoView.setBypassed (bypassed);
    bandSoloView.setBypassed (bypassed);
    monitorSection.setBypassed (bypassed);
}

void OpenMixAudioProcessorEditor::pollReferenceStatus()
{
    if (const auto status = processorRef.getReferencePlayer().getStatus();
        status.loaded != referenceStatus.loaded || status.name != referenceStatus.name
            || status.message != referenceStatus.message || status.gainDb != referenceStatus.gainDb)
    {
        const auto wasLoaded = referenceStatus.loaded;
        const auto previousName = referenceStatus.name;
        referenceStatus = status;
        abSwitch.setReferenceAvailable (status.loaded);
        spectrum.setReferenceName (status.loaded ? status.name : juce::String());

        if (status.loaded != wasLoaded)
            updateWaveformPaneMode();

        // Loading a new reference while LINK is on re-runs alignment rather
        // than leaving it locked to whatever the previous clip's offset was.
        if (linkEnabled && status.loaded && (! wasLoaded || status.name != previousName))
            triggerAlignment();
    }
}

void OpenMixAudioProcessorEditor::pollAlignment()
{
    // Poll the alignment engine's latest pass: once it reports complete,
    // lock (or fail to lock) transport-following exactly once per pass
    // rather than every timer tick.
    if (alignmentPending)
    {
        if (const auto alignmentResult = processorRef.getAnalysisEngine().getSnapshot().alignment;
            alignmentResult.complete)
        {
            alignmentPending = false;

            if (alignmentResult.matchFound)
            {
                processorRef.getReferencePlayer().setAlignmentLock (true, alignmentResult.offsetSeconds);
                alignmentFailed = false;
            }
            else
            {
                // Failed match: spectrum analysis (enabled above) still runs,
                // but playback stays unlocked from the transport, and the
                // footer reports the failure.
                processorRef.getReferencePlayer().setAlignmentLock (false);
                alignmentFailed = true;
            }

            repaint (layout.footerArea);
        }
    }
}

void OpenMixAudioProcessorEditor::pollAnalysisSnapshot (const omix::TransportInfo& transportInfo)
{
    // Transport stop resets the analysis rather than freezing it: correlation,
    // LUFS, meters and the scopes all go back to rest, so what's on screen is
    // never the last frame of a take you've since stopped listening to.
    if (wasPlaying && ! transportInfo.isPlaying)
    {
        processorRef.getAnalysisEngine().requestReset();

        meterSnapshot = omix::AnalysisEngine::Snapshot {};
        spectrum.setSnapshot (meterSnapshot);
        stereoView.setSnapshot (meterSnapshot);
        waveformView.setSnapshot (meterSnapshot);
        repaint();
    }

    wasPlaying = transportInfo.isPlaying;

    // While stopped, nothing new is arriving from the analysis engine — hold
    // the zeroed state above rather than re-pushing 60x/sec for no reason.
    if (transportInfo.isPlaying)
    {
        // UI thread reads the analysis engine's latest snapshot without
        // blocking the analysis thread (lock-free double buffer).
        meterSnapshot = processorRef.getAnalysisEngine().getSnapshot();

        // The scope rebuilds its curve here, once per snapshot, rather than in
        // its own paint() — the GL context redraws far more often than data
        // arrives.
        spectrum.setSnapshot (meterSnapshot);
        stereoView.setSnapshot (meterSnapshot);
        waveformView.setSnapshot (meterSnapshot);
    }
}

void OpenMixAudioProcessorEditor::pollFrameBudget()
{
    // Automatic degrade to 30 fps if frame time exceeds 12 ms for 2 s running.
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto delta = now - lastTimerCallbackMs;
    lastTimerCallbackMs = now;

    if (frameBudget.tick (delta))
        startTimerHz (30);
}

void OpenMixAudioProcessorEditor::repaintOnVBlank()
{
    repaint (layout.inputMeterArea);
    repaint (layout.outputMeterArea);
    repaint (layout.footerArea);
}

namespace
{
    // 150 px of vertical drag sweeps a knob across its whole 0-1 range - the
    // same "drag distance maps to a proportion" convention the reference
    // drawer's own GAIN readout uses, just tuned for a coarser knob rather
    // than a 1 dB/4 px fine drag.
    constexpr float knobDragPixelsForFullSweep = 150.0f;

    // 12 px gutters carry a 1 px seam hairline at their midpoint wherever they
    // sit between two frame elements (design §5). Wells are recessed and don't
    // get one — the seam reads the chassis showing through, not a display edge.
    void drawSeam (juce::Graphics& g, juce::Rectangle<int> gutter, bool vertical)
    {
        g.setColour (juce::Colour::fromFloatRGBA (1.0f, 1.0f, 1.0f, 0.03f));

        if (vertical)
            g.fillRect (gutter.getCentreX(), gutter.getY(), 1, gutter.getHeight());
        else
            g.fillRect (gutter.getX(), gutter.getCentreY(), gutter.getWidth(), 1);
    }
}

void OpenMixAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();

    // The chassis fills the editor; the wall texture behind it belongs to the
    // standalone shell only, never inside the plugin frame (design §2).
    omix::materials::drawChassis (g, getLocalBounds().toFloat(), pal);

    if (gallery.isVisible())
        return;

    const ChassisPainter chassisPainter (pal, pxf (1.0f), layout);

    if (compactMode)
    {
        // The vertical strip: header, meters + readouts, then the panel behind
        // A/B. Everything else in compact is a child component drawing itself.
        chassisPainter.paintCompactHeader (g, isBypassed());
        chassisPainter.paintMeterRail (g, meterSnapshot, isBypassed());
        chassisPainter.paintLoudnessReadouts (g, layout.readoutArea.toFloat(), 2, meterSnapshot.loudness);
        omix::materials::drawPanel (g, layout.footerArea.toFloat(), pal, true);
        return;
    }

    const auto gutter = px (12);

    // Seams: between header/workspace, workspace/footer, and either side of the
    // panes the workspace is divided into. The rail's seam only exists while
    // the rail does (FULL takes it).
    drawSeam (g, { layout.headerArea.getX(), layout.headerArea.getBottom(), layout.headerArea.getWidth(), gutter }, false);
    drawSeam (g, { layout.footerArea.getX(), layout.footerArea.getY() - gutter, layout.footerArea.getWidth(), gutter }, false);

    if (! layout.meterRailArea.isEmpty())
        drawSeam (g, { layout.workspaceArea.getRight() - layout.meterRailArea.getWidth() - gutter, layout.workspaceArea.getY(),
                       gutter, layout.workspaceArea.getHeight() }, true);

    const std::array<bool, 3> scopeEngaged { mainScope == MainScope::spectrum,
                                             mainScope == MainScope::waveform,
                                             mainScope == MainScope::stereo };

    chassisPainter.paintHeader (g, isBypassed(), scopeEngaged);
    chassisPainter.paintMeterRail (g, meterSnapshot, isBypassed());
    chassisPainter.paintFooter (g, footerState(), meterSnapshot);

    // The rest of the workspace is drawn by its scope children: the spectrum on
    // top, oscilloscope and vectorscope sharing the lower row.
}

void OpenMixAudioProcessorEditor::layOutReferenceDrawer()
{
    // Open, the drawer overlays the workspace above the footer — that's the
    // point of a drop-down. Closed, it's hidden entirely (see
    // ReferenceDrawer::setOpen), so there's nothing to lay out.
    const auto isOpen = referenceDrawer.isOpen();

    if (isOpen)
    {
        const auto height = omix::ReferenceDrawer::openHeightFor (layout.footerArea.getWidth());
        juce::Rectangle<int> bounds { layout.footerArea.getX(), layout.footerArea.getY() - height,
                                      layout.footerArea.getWidth(), height };

        // Only an actual open/close toggle animates; a window resize while
        // the drawer is already open just re-lays-out at the new size -
        // gliding it there too would fight the resize the user is doing by
        // hand.
        if (isOpen != referenceDrawerWasOpen && getWidth() > 0)
            juce::Desktop::getInstance().getAnimator().animateComponent (&referenceDrawer, bounds, 1.0f, 150, false, 1.0, 1.0);
        else
            referenceDrawer.setBounds (bounds);

        referenceDrawer.toFront (false);
    }

    referenceDrawerWasOpen = isOpen;
}

juce::Rectangle<int> OpenMixAudioProcessorEditor::areaForScope (MainScope scope) const
{
    // Compact has room for one scope, and the mock gives it to the spectrum.
    if (compactMode)
        return scope == MainScope::spectrum ? layout.mainScopeArea : juce::Rectangle<int>();

    if (scope == mainScope)
        return layout.mainScopeArea;

    // The two scopes that were not promoted fill the lower row's slots in
    // their default order, so promoting a mini drops the old main into the
    // slot the promoted one vacated.
    const MainScope order[] { MainScope::spectrum, MainScope::waveform, MainScope::stereo };
    const juce::Rectangle<int> slots[] { layout.waveformArea, layout.stereoArea };
    size_t slot = 0;

    for (const auto candidate : order)
    {
        if (candidate == mainScope)
            continue;

        if (candidate == scope)
            return slots[slot];

        ++slot;
    }

    return {};
}

void OpenMixAudioProcessorEditor::applyViewVisibility()
{
    if (gallery.isVisible())
        return;

    // A view mode expresses itself as an empty rectangle; nothing needs a
    // second flag saying the same thing.
    spectrum.setVisible (! areaForScope (MainScope::spectrum).isEmpty());
    stereoView.setVisible (! areaForScope (MainScope::stereo).isEmpty());
    updateWaveformPaneMode();

    bandSoloView.setVisible (! layout.bandSoloArea.isEmpty());
    monitorSection.setVisible (! layout.monitorArea.isEmpty());
}

void OpenMixAudioProcessorEditor::setMainScope (MainScope scope)
{
    if (mainScope == scope)
        return;

    mainScope = scope;
    resized();
    repaint();
    updateExpandButtons();
}

void OpenMixAudioProcessorEditor::setFullView (bool shouldBeFull)
{
    fullView = shouldBeFull;
    resized();
    repaint();
    updateExpandButtons();
}

void OpenMixAudioProcessorEditor::updateExpandButtons()
{
    spectrum.setFullViewEngaged (fullView && mainScope == MainScope::spectrum);
    waveformView.setFullViewEngaged (fullView && mainScope == MainScope::waveform);
    stereoView.setFullViewEngaged (fullView && mainScope == MainScope::stereo);
}

void OpenMixAudioProcessorEditor::setCompactMode (bool shouldBeCompact)
{
    if (compactMode == shouldBeCompact)
        return;

    compactMode = shouldBeCompact;

    // Compact is a different aspect, not a narrower crop of the wide layout,
    // so the constrainer has to be told before the window is resized into it.
    applySizeConstraints();
    setSize (compactMode ? compactBaseWidth : baseWidth,
             compactMode ? compactBaseHeight : baseHeight);
    resized();
    repaint();
}

void OpenMixAudioProcessorEditor::applySizeConstraints()
{
    auto* constrainer = getConstrainer();

    if (constrainer == nullptr)
        return;

    const auto width  = compactMode ? compactBaseWidth  : baseWidth;
    const auto height = compactMode ? compactBaseHeight : baseHeight;

    constrainer->setFixedAspectRatio ((double) width / (double) height);
    constrainer->setSizeLimits (juce::roundToInt (width  * 0.7), juce::roundToInt (height * 0.7),
                                juce::roundToInt (width  * 1.5), juce::roundToInt (height * 1.5));
}

void OpenMixAudioProcessorEditor::resized()
{
    layout = compactMode ? computeCompactLayout (getLocalBounds(), pxf (1.0f))
                         : computeChassisLayout (getLocalBounds(), pxf (1.0f), fullView);

    spectrum.setBounds (areaForScope (MainScope::spectrum));
    spectrum.setPromoted (mainScope == MainScope::spectrum);

    const auto waveformSlot = areaForScope (MainScope::waveform);
    waveformView.setBounds (waveformSlot);
    fullTrackWaveformView.setBounds (waveformSlot);
    waveformView.setPromoted (mainScope == MainScope::waveform);

    stereoView.setBounds (areaForScope (MainScope::stereo));
    stereoView.setPromoted (mainScope == MainScope::stereo);
    abSwitch.setBounds (layout.abSwitchArea);
    monitorSection.setBounds (layout.monitorArea);
    bandSoloView.setBounds (layout.bandSoloArea);
    applyViewVisibility();
    layOutReferenceDrawer();

    // The gallery is laid out at its own natural size and scaled down to fit,
    // because the catalogue needs more room than the plugin window has.
    gallery.setBounds (0, 0, omix::GalleryView::naturalWidth, omix::GalleryView::naturalHeight);

    const auto fit = juce::jmin ((float) getWidth()  / (float) omix::GalleryView::naturalWidth,
                                 (float) getHeight() / (float) omix::GalleryView::naturalHeight);

    gallery.setTransform (juce::AffineTransform::scale (fit));
}

//==============================================================================
void OpenMixAudioProcessorEditor::mouseDown (const juce::MouseEvent& event)
{
    // Hand-rolled hit-testing over layout.*Area rects (a full Component per
    // region is out of scope here) — an ordered chain of early returns, one
    // region per block, checked in this fixed order. None of these rects
    // overlap in the current chassis layout, so order doesn't change which
    // one wins; it's kept stable anyway so a future overlapping rect fails
    // loud rather than silently picking the wrong handler.

    //== Scope selector and view modes ========================================
    {
        const MainScope scopes[] { MainScope::spectrum, MainScope::waveform, MainScope::stereo };

        for (size_t i = 0; i < layout.scopeButtonAreas.size(); ++i)
        {
            if (layout.scopeButtonAreas[i].contains (event.getPosition()))
            {
                setMainScope (scopes[i]);
                return;
            }
        }
    }

    //== Header toggles ========================================================
    if (layout.compactButtonArea.contains (event.getPosition()))
    {
        setCompactMode (! compactMode);
        return;
    }

    if (layout.bypassButtonArea.contains (event.getPosition()))
    {
        toggleBypass();
        return;
    }

    //== Footer: reference source, LINK, loop cells ===========================
    if (layout.sourceFieldArea.contains (event.getPosition()))
    {
        referenceDrawer.setOpen (! referenceDrawer.isOpen());
        return;
    }

    if (layout.linkButtonArea.contains (event.getPosition()))
    {
        setLinkEnabled (! linkEnabled);
        return;
    }

    for (int i = 0; i < (int) layout.loopCellAreas.size(); ++i)
    {
        if (layout.loopCellAreas[(size_t) i].contains (event.getPosition()))
        {
            processorRef.getLoopRegions().setSelected (i);
            repaint (layout.footerArea);
            repaint (layout.waveformArea);
            return;
        }
    }

    //== Analyzer trims: SMOOTH (0), RANGE (1), AVG WIN (2) ====================
    for (int i = 0; i < (int) layout.trimKnobAreas.size(); ++i)
    {
        if (layout.trimKnobAreas[(size_t) i].contains (event.getPosition()))
        {
            draggingTrimKnob = i;
            trimDragStartProportion = i == 0 ? smoothProportion : i == 1 ? rangeProportion : avgWinProportion;
            processorRef.getUndoManager().beginNewTransaction ("Adjust analyzer trim");
            return;
        }
    }
}

void OpenMixAudioProcessorEditor::mouseDrag (const juce::MouseEvent& event)
{
    if (draggingTrimKnob < 0)
        return;

    // Vertical drag sweeps the knob's full 0-1 range, the same convention as
    // the reference drawer's own GAIN readout.
    const auto delta = -(float) event.getDistanceFromDragStartY() / knobDragPixelsForFullSweep;
    const auto proportion = juce::jlimit (0.0f, 1.0f, trimDragStartProportion + delta);

    // Coalesced into the one transaction mouseDown opened, the same
    // gesture-drag-is-one-undo-step convention SpectrumView's target line uses.
    const auto before = draggingTrimKnob == 0 ? smoothProportion
                       : draggingTrimKnob == 1 ? rangeProportion
                                                : avgWinProportion;
    processorRef.getUndoManager().perform (new SetTrimProportionAction (*this, draggingTrimKnob, before, proportion));

    repaint (layout.footerArea);
}

void OpenMixAudioProcessorEditor::mouseUp (const juce::MouseEvent&)
{
    draggingTrimKnob = -1;
}

void OpenMixAudioProcessorEditor::setTrimProportionDirect (int knobIndex, float proportion)
{
    if (knobIndex == 0)      smoothProportion = proportion;
    else if (knobIndex == 1) rangeProportion  = proportion;
    else if (knobIndex == 2) avgWinProportion = proportion;
    else                     return;

    applyTrimProportion (knobIndex, proportion);
    repaint (layout.footerArea);
}

void OpenMixAudioProcessorEditor::applyTrimProportion (int knobIndex, float proportion)
{
    // SMOOTH and AVG WIN drive the analysis-thread engines directly (mix and
    // reference alike, so the comparison stays meaningful); RANGE only ever
    // affected how the scope draws, so it goes straight to the view.
    if (knobIndex == 0)
        processorRef.getAnalysisEngine().setSpectrumSmoothingFractionOctave (
            omix::SpectrumEngine::smoothFractionOctaveFor (proportion));
    else if (knobIndex == 1)
        spectrum.setDisplayRangeDb (omix::SpectrumEngine::rangeDbFor (proportion));
    else if (knobIndex == 2)
        processorRef.getAnalysisEngine().setSpectrumAverageWindowSeconds (
            omix::SpectrumEngine::averageWindowSecondsFor (proportion));
}

void OpenMixAudioProcessorEditor::updateWaveformPaneMode()
{
    const auto loaded = processorRef.getReferencePlayer().getStatus().loaded;

    // The pane is one slot showing one of two views - and in a view mode that
    // dropped the slot, neither.
    const auto slotVisible = ! areaForScope (MainScope::waveform).isEmpty() && ! gallery.isVisible();

    waveformView.setVisible (slotVisible && ! loaded);
    fullTrackWaveformView.setVisible (slotVisible && loaded);

    if (! loaded)
        return;

    fullTrackWaveformView.refreshWaveform();

    // A freshly loaded reference gets all four loop points seeded with a
    // quarter of the track each, so I-IV are four sections you can audition
    // straight away and then drag where you actually want them. Only fills in
    // a loop that has never been set; a real edit always wins.
    if (const auto length = processorRef.getReferencePlayer().getStatus().lengthSeconds; length > 0.0)
    {
        auto& loops = processorRef.getLoopRegions();

        for (int i = 0; i < omix::LoopRegions::numLoops; ++i)
        {
            omix::LoopRegion region;
            region.startSeconds = length * (double) i / omix::LoopRegions::numLoops;
            region.endSeconds   = length * (double) (i + 1) / omix::LoopRegions::numLoops;
            region.isSet = true;

            loops.initialiseIfUnset (i, region);
        }
    }

    repaint (layout.waveformArea);
}

bool OpenMixAudioProcessorEditor::isBypassed() const noexcept
{
    return processorRef.getAPVTS().getRawParameterValue (OpenMixAudioProcessor::bypassParamID)->load() > 0.5f;
}

void OpenMixAudioProcessorEditor::toggleBypass()
{
    // Routed through the parameter itself (not a local bool) so the host
    // sees the automation gesture — this is a real APVTS parameter, not a
    // UI-only toggle.
    auto* param = processorRef.getAPVTS().getParameter (OpenMixAudioProcessor::bypassParamID);
    param->beginChangeGesture();
    param->setValueNotifyingHost (isBypassed() ? 0.0f : 1.0f);
    param->endChangeGesture();

    repaint (layout.headerArea);
}

ChassisFooterState OpenMixAudioProcessorEditor::footerState() const
{
    ChassisFooterState state;

    state.fileDragActive = fileDragActive;

    state.referenceLoaded = referenceStatus.loaded;
    state.referenceName = referenceStatus.name;
    state.referenceMessage = referenceStatus.message;
    state.referenceGainDb = referenceStatus.gainDb;
    state.referenceSelected = abSwitch.isReferenceSelected();

    state.selectedLoop = processorRef.getLoopRegions().getSelected();
    state.hasPlayhead = processorRef.getLoopRegions().hasPlayhead();

    state.linkEnabled = linkEnabled;
    state.alignmentFailed = alignmentFailed;

    state.smoothProportion = smoothProportion;
    state.rangeProportion = rangeProportion;
    state.avgWinProportion = avgWinProportion;

    return state;
}

void OpenMixAudioProcessorEditor::setLinkEnabled (bool shouldLink)
{
    linkEnabled = shouldLink;

    // The audio thread has to keep the clip running for there to be anything to
    // analyse, and the scope has to know whether the curve it holds is live.
    // This is additive to alignment below, not replaced by it - LINK still
    // gates spectrum comparison exactly as it always has, confident match or not.
    processorRef.getReferencePlayer().setAnalysisEnabled (shouldLink);
    spectrum.setLinkEnabled (shouldLink);
    stereoView.setLinkEnabled (shouldLink);
    waveformView.setLinkEnabled (shouldLink);

    if (shouldLink)
        triggerAlignment();
    else
    {
        // Disengaging stops both spectrum linking (above) and transport-
        // following: drop any capture in progress and unlock playback
        // position back to the plain A/B seek behavior.
        processorRef.getAnalysisEngine().cancelAlignment();
        processorRef.getReferencePlayer().setAlignmentLock (false);
        alignmentPending = false;
        alignmentFailed = false;
    }

    repaint (layout.footerArea);
}

void OpenMixAudioProcessorEditor::triggerAlignment()
{
    // LINK with nothing loaded stays a no-op (spec: out of scope to handle
    // a reference-less LINK any differently than today).
    if (! linkEnabled || ! processorRef.getReferencePlayer().getStatus().loaded)
        return;

    auto referenceBuffer = processorRef.getReferencePlayer().getActiveReferenceAudioBuffer();
    if (referenceBuffer == nullptr)
        return;

    // Re-engaging LINK or loading a new reference while LINK is on re-runs
    // alignment rather than reusing a stale offset/lock.
    processorRef.getReferencePlayer().setAlignmentLock (false);
    alignmentPending = true;
    alignmentFailed = false;

    processorRef.getAnalysisEngine().requestAlignment (std::move (referenceBuffer),
                                                        processorRef.getTransportInfo().timeInSeconds);
}

void OpenMixAudioProcessorEditor::loadReference (const juce::File& file)
{
    processorRef.getReferencePlayer().load (file);
    repaint (layout.footerArea);
}

bool OpenMixAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    const auto& player = processorRef.getReferencePlayer();

    for (const auto& path : files)
        if (player.canLoad (juce::File (path)))
            return true;

    return false;
}

void OpenMixAudioProcessorEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    fileDragActive = true;
    repaint (layout.footerArea);
}

void OpenMixAudioProcessorEditor::fileDragExit (const juce::StringArray&)
{
    fileDragActive = false;
    repaint (layout.footerArea);
}

void OpenMixAudioProcessorEditor::filesDropped (const juce::StringArray& files, int, int)
{
    fileDragActive = false;

    const auto& player = processorRef.getReferencePlayer();

    // One slot, so the first thing we can actually read wins.
    for (const auto& path : files)
    {
        if (const juce::File file (path); player.canLoad (file))
        {
            loadReference (file);
            return;
        }
    }

    repaint (layout.footerArea);
}

bool OpenMixAudioProcessorEditor::keyPressed (const juce::KeyPress& key)
{
    // Cmd+Shift+G: design system gallery. Deliberately awkward - it is a
    // development surface.
    if (key == juce::KeyPress ('g', juce::ModifierKeys::commandModifier
                                        | juce::ModifierKeys::shiftModifier, 0))
    {
        gallery.setVisible (! gallery.isVisible());

        // The scope is GL-backed, so it renders above ordinary children
        // whatever the z-order says; hiding it is the only way the gallery
        // gets the window to itself. Coming back out, the current view mode
        // decides what is visible - not a blanket setVisible (true), which
        // would put back panes that FULL or COMPACT had dropped.
        abSwitch.setVisible (! gallery.isVisible());

        if (gallery.isVisible())
        {
            spectrum.setVisible (false);
            stereoView.setVisible (false);
            waveformView.setVisible (false);
            fullTrackWaveformView.setVisible (false);
            monitorSection.setVisible (false);
            bandSoloView.setVisible (false);
        }
        else
        {
            applyViewVisibility();
        }

        repaint();
        return true;
    }

    // 1-8: band solo, press again to clear (ticket "Band isolation"). The
    // top-row digits and the numeric keypad both read as the same character.
    for (int i = 0; i < omix::BandIsolation::numBands; ++i)
    {
        if (key == juce::KeyPress ('1' + i) || key == juce::KeyPress (juce::KeyPress::numberPad0 + 1 + i))
        {
            processorRef.getBandIsolation().toggleSolo (i);
            return true;
        }
    }

    return false;
}