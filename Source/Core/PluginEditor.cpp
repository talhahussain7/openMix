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
    spectrum.onRequestPromote     = [this] { setMainScope (MainScope::spectrum); };
    waveformView.onRequestPromote = [this] { setMainScope (MainScope::waveform); };
    stereoView.onRequestPromote   = [this] { setMainScope (MainScope::stereo); };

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
        repaint (footerArea);
    };

    referenceDrawer.onToggled = [this] { layOutReferenceDrawer(); };

    referenceDrawer.onActiveSlotChanged = [this]
    {
        const auto status = processorRef.getReferencePlayer().getStatus();
        abSwitch.setReferenceAvailable (status.loaded);
        updateWaveformPaneMode();
        repaint (footerArea);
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

        repaint (waveformArea);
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

    // Spec §4: a tempo or time-signature change re-resolves every set loop
    // region's seconds from its stored bar position.
    processorRef.getLoopRegions().setTransportInfo (transportInfo);

    // Oscilloscope bar-length time bases size their window from the host's
    // current tempo/time signature; the fast time base ignores this.
    processorRef.getAnalysisEngine().setWaveformTempo (transportInfo.bpm, transportInfo.numerator,
                                                        transportInfo.denominator);

    // Slope-tilts-silence fix: gate the spectrum's slope tilt on whether
    // there's an actual signal running, independent of whatever gates the
    // setSnapshot() call below.
    spectrum.setSignalActive (transportInfo.isPlaying);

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

            repaint (footerArea);
        }
    }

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

    // Automatic degrade to 30 fps if frame time exceeds 12 ms for 2 s running.
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto delta = now - lastTimerCallbackMs;
    lastTimerCallbackMs = now;

    if (frameBudget.tick (delta))
        startTimerHz (30);
}

void OpenMixAudioProcessorEditor::repaintOnVBlank()
{
    repaint (inputMeterArea);
    repaint (outputMeterArea);
    repaint (footerArea);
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

void OpenMixAudioProcessorEditor::layOutChassis()
{
    const auto margin = px (14);   // chassis padding, from the mock
    const auto gutter = px (12);

    auto content = getLocalBounds().reduced (margin);

    headerArea = content.removeFromTop (px (56));
    content.removeFromTop (gutter);

    footerArea = content.removeFromBottom (px (104));
    content.removeFromBottom (gutter);

    workspaceArea = content;

    // Both meters live in one panel down the right edge of the workspace, as
    // the mock has them — a single frame element, not two.
    //
    // The rail is wider than the mock's 104 px because we print a dB scale the
    // mock does not have: at 104 the scale gutter left the bars around 12 px,
    // which is a hairline rather than a meter.
    auto workspace = workspaceArea;

    // FULL hands the main scope the whole workspace, so the rail goes with the
    // lower row rather than bracketing a scope that has already swallowed
    // everything else.
    if (fullView)
    {
        meterRailArea = inputMeterArea = outputMeterArea = {};
    }
    else
    {
        meterRailArea = workspace.removeFromRight (px (152));
        workspace.removeFromRight (gutter);

        auto rail = meterRailArea.reduced (px (8));
        inputMeterArea  = rail.removeFromLeft ((rail.getWidth() - px (8)) / 2);
        outputMeterArea = rail.removeFromRight (inputMeterArea.getWidth());
    }

    if (fullView || lowerCollapsed)
    {
        lowerPaneArea = waveformArea = stereoArea = bandSoloArea = monitorArea = {};
        mainScopeArea = workspace;
    }
    else
    {
        // 252 rather than 238: the band-solo and monitor panels stack in this
        // row, and between them they need 14 px more than the row was giving
        // them before their contents start crowding the panel edges.
        lowerPaneArea = workspace.removeFromBottom (px (252));
        workspace.removeFromBottom (gutter);
        mainScopeArea = workspace;

        // Lower row: waveform takes what is left of a fixed stereo pane and a
        // fixed band-solo / monitor column.
        auto lower = lowerPaneArea;
        auto bandColumn = lower.removeFromRight (px (392));
        lower.removeFromRight (gutter);
        stereoArea = lower.removeFromRight (px (268));
        lower.removeFromRight (gutter);
        waveformArea = lower;

        monitorArea = bandColumn.removeFromBottom (px (108));
        bandColumn.removeFromBottom (px (12));
        bandSoloArea = bandColumn;
    }

    // Footer: the A/B switch leads, then the reference slot and its loops, the
    // analyzer trims, and the loudness readouts hard against the right edge.
    auto row = footerArea.reduced (px (14), 0);

    abSwitchArea = row.removeFromLeft (px (187)).withSizeKeepingCentre (px (187), px (86));
    row.removeFromLeft (px (14));

    auto slotColumn = row.removeFromLeft (px (210)).withSizeKeepingCentre (px (210), px (63));
    sourceFieldArea = slotColumn.removeFromTop (px (32));
    slotColumn.removeFromTop (px (5));
    loopRowArea = slotColumn;

    {
        // I / II / III / IV select which of the four loop regions the
        // waveform pane shows and edits (ticket "Full-track waveform and
        // loop regions"). LINK keeps its own rectangle at the row's right.
        auto cells = loopRowArea;
        cells.removeFromRight (px (30));   // LINK's width, carved off below too
        const auto gap = px (4);
        const auto cellWidth = (cells.getWidth() - gap * (int) loopCellAreas.size()) / (int) loopCellAreas.size();

        for (auto& cell : loopCellAreas)
        {
            cell = cells.removeFromLeft (cellWidth);
            cells.removeFromLeft (gap);
        }
    }

    // LINK sits at the right of the loop row, as the mock has it. It is a live
    // control, so its rectangle is owned by the layout rather than being
    // re-derived inside paintFooter where mouseDown could not see it.
    linkButtonArea = loopRowArea.removeFromRight (px (30));

    row.removeFromLeft (px (14));

    // 470, not 428: five cells across it, and at 428 "TRUE PEAK" clipped to
    // "TRUE PEA". The width comes out of the trim-knob row, which had the most
    // slack of anything in the footer.
    readoutArea = row.removeFromRight (px (470));
    row.removeFromRight (px (14));
    knobRowArea = row;

    // SMOOTH / RANGE / AVG WIN (ticket "Analyzer trims and readouts");
    // computed here rather than re-derived inside paintFooter so mouseDown
    // and mouseDrag can hit-test the same rectangles the paint uses.
    {
        auto knobs = knobRowArea;
        const auto groupWidth = (knobs.getWidth() - px (14) * ((int) trimKnobAreas.size() - 1))
                                    / (int) trimKnobAreas.size();

        for (size_t i = 0; i < trimKnobAreas.size(); ++i)
        {
            trimKnobAreas[i] = knobs.removeFromLeft (groupWidth);

            if (i + 1 < trimKnobAreas.size())
                knobs.removeFromLeft (px (14));
        }
    }

    layOutViewButtons();
}

void OpenMixAudioProcessorEditor::layOutViewButtons()
{
    // Right-aligned in the header. Three groups, separated by real gaps rather
    // than the uniform 4 px the row used to run at - the old spacing made
    // "which scope" and "how big" read as one undifferentiated strip of seven
    // buttons, and BYPASS sat inside it as if it were another view mode.
    //
    //   [ SPECTR WAVE VECTOR ] ....... [ full | lower | compact ] ... [ BYPASS ]
    //     what you are looking at        how it is arranged           global kill
    //
    // BYPASS is last and hard against the right edge, which is where the mock
    // puts it (html line 65: outside the view-mode div) and where every
    // analyser plugin an engineer already owns puts it.
    const auto buttonHeight = px (26);   // was 22; a 22 px target is a small one to hit mid-mix
    auto row = headerArea.reduced (px (14), 0).withSizeKeepingCentre (
                   headerArea.getWidth() - px (28), buttonHeight);

    const auto groupGap = px (16);   // between groups
    const auto itemGap  = px (4);    // within a group

    if (compactMode)
    {
        // A 344 px strip fits the way back out and the global kill, nothing
        // else - the mock's compact header carries exactly these two.
        scopeButtonAreas = {};
        fullButtonArea = lowerButtonArea = {};

        bypassButtonArea = row.removeFromRight (px (74));
        row.removeFromRight (groupGap);
        compactButtonArea = row.removeFromRight (px (34));
        return;
    }

    // BYPASS keeps a text label: it is the one control whose meaning must not
    // depend on reading an icon, and "BYPASS" is the word on every console.
    bypassButtonArea = row.removeFromRight (px (78));
    row.removeFromRight (groupGap);

    // View-mode group: all three are icons, so they get square buttons.
    compactButtonArea = row.removeFromRight (buttonHeight);
    row.removeFromRight (itemGap);
    lowerButtonArea = row.removeFromRight (buttonHeight);
    row.removeFromRight (itemGap);
    fullButtonArea = row.removeFromRight (buttonHeight);
    row.removeFromRight (groupGap);

    // Scope selector: text, and wide enough for the labels not to sit hard
    // against the button edges.
    for (auto it = scopeButtonAreas.rbegin(); it != scopeButtonAreas.rend(); ++it)
    {
        *it = row.removeFromRight (px (68));
        row.removeFromRight (itemGap);
    }
}

void OpenMixAudioProcessorEditor::layOutCompact()
{
    // The mock's COMPACT VERTICAL VIEW: header, meters + readouts, one
    // spectrum, monitor and band strips, then A/B anchored at the bottom.
    // Everything that needs width - the waveform, the vectorscope, the trim
    // knobs, the loop row - is dropped, exactly as the mock drops it.
    const auto gutter = px (8);
    auto content = getLocalBounds().reduced (px (10));

    headerArea = content.removeFromTop (px (38));
    content.removeFromTop (gutter);

    meterRailArea = content.removeFromTop (px (186));
    content.removeFromTop (gutter);

    auto meters = meterRailArea.reduced (px (12), px (8));
    inputMeterArea = meters.removeFromLeft (px (46));
    meters.removeFromLeft (px (8));
    outputMeterArea = meters.removeFromLeft (px (46));
    meters.removeFromLeft (px (8));
    readoutArea = meters;

    // A/B stays the largest control in the UI in either mode (design §6), so
    // it is anchored to the bottom and the scope takes what is left. Its panel
    // doubles as footerArea so the reference drawer still has something to
    // hang above.
    // 112 px, not the mock's 150: at 150 the A/B panel pushed the monitor and
    // band strips past the bottom edge in a host-sized compact window. Still
    // the largest control on screen, just no longer the reason the rest of the
    // strip is clipped.
    footerArea = content.removeFromBottom (px (112));
    abSwitchArea = footerArea.reduced (px (10));
    content.removeFromBottom (gutter);

    monitorArea = content.removeFromBottom (px (96));
    content.removeFromBottom (gutter);
    bandSoloArea = content.removeFromBottom (px (96));
    content.removeFromBottom (gutter);

    workspaceArea = mainScopeArea = content;

    lowerPaneArea = waveformArea = stereoArea = {};
    sourceFieldArea = loopRowArea = linkButtonArea = knobRowArea = {};
    loopCellAreas = {};
    trimKnobAreas = {};

    layOutViewButtons();
}

void OpenMixAudioProcessorEditor::paintHeader (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();
    auto header = headerArea.toFloat();

    omix::materials::drawPanel (g, header, pal);

    // The hairline copper underline of design §5.
    g.setColour (pal.copper.withAlpha (0.35f));
    g.fillRect (header.getX(), header.getBottom() - 1.0f, header.getWidth(), 1.0f);

    auto row = header.reduced (pxf (14.0f), 0.0f);

    const auto brandFont = omix::fonts::brand (pxf (25.0f));
    const auto openWidth = juce::GlyphArrangement::getStringWidth (brandFont, "open");

    omix::materials::drawEngravedText (g, "open", row.removeFromLeft (openWidth),
                                       brandFont, pal.slate100,
                                       juce::Justification::centredLeft);

    omix::materials::drawIlluminatedText (g, "Mix", row.removeFromLeft (pxf (54.0f)),
                                          brandFont, pal.copperBright,
                                          juce::Justification::centredLeft);

    row.removeFromLeft (pxf (12.0f));

    omix::materials::drawEngravedText (g, "ANALYSIS SUITE", row.removeFromLeft (pxf (140.0f)),
                                       omix::fonts::sectionHeader (pxf (10.0f)), pal.slate300,
                                       juce::Justification::centredLeft);

    omix::materials::drawEngravedText (g, "v" JucePlugin_VersionString,
                                       header.removeFromRight (pxf (60.0f)).reduced (pxf (14.0f), 0.0f),
                                       omix::fonts::controlLabel (pxf (9.0f)), pal.slate300,
                                       juce::Justification::centredRight);

    paintViewButtons (g);
}

void OpenMixAudioProcessorEditor::paintCompactHeader (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();
    auto header = headerArea.toFloat();

    omix::materials::drawPanel (g, header, pal);

    g.setColour (pal.copper.withAlpha (0.35f));
    g.fillRect (header.getX(), header.getBottom() - 1.0f, header.getWidth(), 1.0f);

    auto row = header.reduced (pxf (10.0f), 0.0f);

    const auto brandFont = omix::fonts::brand (pxf (16.0f));
    const auto openWidth = juce::GlyphArrangement::getStringWidth (brandFont, "open");

    omix::materials::drawEngravedText (g, "open", row.removeFromLeft (openWidth),
                                       brandFont, pal.slate100, juce::Justification::centredLeft);
    omix::materials::drawIlluminatedText (g, "Mix", row.removeFromLeft (pxf (36.0f)),
                                          brandFont, pal.copperBright, juce::Justification::centredLeft);

    paintViewButtons (g);
}

void OpenMixAudioProcessorEditor::paintViewButtons (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();

    const auto drawToggle = [&] (juce::Rectangle<int> area, const juce::String& text, bool engaged)
    {
        if (area.isEmpty())
            return;

        auto bounds = area.toFloat();
        omix::materials::drawButton (g, bounds, pal, engaged, false, false, radiusFor (omix::radius::control));

        if (engaged)
            omix::materials::drawIlluminatedText (g, text, bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                                  pal.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, text, bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                               pal.slate300, juce::Justification::centred);
    };

    // Icon toggles: same chrome as the text ones, glyph in place of the label.
    // 0.62 leaves the glyph reading as an icon inside a button rather than as
    // a button-shaped icon - Lucide's own artwork already carries padding, so
    // going much below this makes a 26 px button hold a 13 px mark.
    const auto drawIconToggle = [&] (juce::Rectangle<int> area, omix::icons::Icon icon, bool engaged)
    {
        if (area.isEmpty())
            return;

        auto bounds = area.toFloat();
        omix::materials::drawButton (g, bounds, pal, engaged, false, false, radiusFor (omix::radius::control));
        omix::icons::draw (g, icon, bounds, engaged ? pal.copperBright : pal.slate100, 0.62f);
    };

    // Compact drops everything but the way back out.
    if (! compactMode)
    {
        const char* scopeLabels[] { "SPECTR", "WAVE", "VECTOR" };
        const MainScope scopes[] { MainScope::spectrum, MainScope::waveform, MainScope::stereo };

        for (size_t i = 0; i < scopeButtonAreas.size(); ++i)
            drawToggle (scopeButtonAreas[i], scopeLabels[i], mainScope == scopes[i]);

        // FULL: the standard "expand to fill" glyph, which is the same one
        // every video player and OS window control uses - "FULL" as a word
        // was ambiguous next to COMPACT, since both sound like sizes.
        drawIconToggle (fullButtonArea, omix::icons::Icon::maximize, fullView);

        // The caret points the way the lower pane will move, as the mock's does.
        drawIconToggle (lowerButtonArea,
                        lowerCollapsed ? omix::icons::Icon::chevronUp : omix::icons::Icon::chevronDown,
                        lowerCollapsed);
    }

    // COMPACT and its inverse share one button, so the glyph has to say which
    // way it will go: minimize on the way into the vertical strip, maximize on
    // the way back out. The old text form could not fit "COMPACT" and "FULL
    // VIEW" in the same box and clipped the longer one.
    drawIconToggle (compactButtonArea,
                    compactMode ? omix::icons::Icon::maximize : omix::icons::Icon::minimize,
                    compactMode);

    // BYPASS keeps its word. A power glyph is the honest icon for it, but on a
    // control that silently takes the whole analyser out of circuit, "is that
    // power or standby or the plugin's own on/off?" is a question the user
    // should never have to ask mid-session - so this one stays text.
    if (! bypassButtonArea.isEmpty())
    {
        const auto engaged = isBypassed();
        auto bounds = bypassButtonArea.toFloat();

        // Red-filled when engaged, not the usual copper (mock html line 860:
        // #E2543A -> #8E2C18, "you're hearing raw passthrough"). correlationWarn
        // is already that exact #E2543A - reused rather than adding a colour
        // that would only ever be this one button's.
        omix::materials::drawButton (g, bounds, pal, engaged, false, false,
                                     radiusFor (omix::radius::control),
                                     engaged ? pal.correlationWarn : juce::Colour());

        // Dark text on the lit red face, same as every other engaged toggle's
        // dark-on-lit label (mock byp.fg: #140D07).
        if (engaged)
            omix::materials::drawIlluminatedText (g, "BYPASS", bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                                  pal.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, "BYPASS", bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                               pal.slate300, juce::Justification::centred);
    }
}

void OpenMixAudioProcessorEditor::paintFooter (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();

    omix::materials::drawPanel (g, footerArea.toFloat(), pal);

    //== Reference slot ========================================================
    {
        auto field = sourceFieldArea.toFloat();
        omix::materials::drawWell (g, field, pal, radiusFor (omix::radius::well));

        // A file hovering over the window is an offer; the slot says so before
        // the user lets go.
        g.setColour (fileDragActive ? pal.copperBright : pal.copper.withAlpha (0.45f));
        g.drawRoundedRectangle (field.reduced (0.5f), radiusFor (omix::radius::well),
                                fileDragActive ? 2.0f : 1.0f);

        // What you are hearing, in the mock's position: the clip name when the
        // reference is monitored, your mix when it is not, and the invitation
        // when there is nothing to compare against yet.
        // The slot is 210 mock px wide, which is not enough for the full
        // invitation - that clipped to "Drop an audio file to compar". The
        // long form still gets said once, in the note under the footer.
        const auto text = ! referenceStatus.loaded ? juce::String ("DROP REFERENCE")
                        : abSwitch.isReferenceSelected() ? referenceStatus.name
                                                         : juce::String ("YOUR MIX");

        omix::materials::drawIlluminatedText (g, text, field.reduced (pxf (10.0f), 0.0f),
                                              omix::fonts::readout (pxf (11.0f)),
                                              referenceStatus.loaded ? pal.copper : pal.slate300,
                                              juce::Justification::centredLeft,
                                              referenceStatus.loaded ? 1.0f : 0.0f);
    }

    {
        // I / II / III / IV select which loop region the waveform pane below
        // shows and edits; bar-position storage and pinned notes are
        // "Transport sync and bar-aligned loops".
        const auto selected = processorRef.getLoopRegions().getSelected();
        const auto hasPlayhead = processorRef.getLoopRegions().hasPlayhead();
        const char* labels[] { "I", "II", "III", "IV" };

        for (int i = 0; i < (int) loopCellAreas.size(); ++i)
        {
            auto cell = loopCellAreas[(size_t) i].toFloat();
            const auto engaged = i == selected;

            omix::materials::drawButton (g, cell, pal, engaged, false, false, radiusFor (omix::radius::control));

            // No playhead (standalone / offline render): bar alignment can't
            // mean anything, so the controls that pick a bar-stored loop
            // point grey out rather than pretend to still work (spec §4).
            if (engaged)
                omix::materials::drawIlluminatedText (g, labels[i], cell, omix::fonts::brand (pxf (12.0f)),
                                                      hasPlayhead ? pal.graphite900 : pal.graphite900.withAlpha (omix::alpha::dimmedNoPlayhead),
                                                      juce::Justification::centred);
            else
                omix::materials::drawEngravedText (g, labels[i], cell, omix::fonts::brand (pxf (12.0f)),
                                                   hasPlayhead ? pal.slate300 : pal.slate300.withAlpha (omix::alpha::dimmedNoPlayhead),
                                                   juce::Justification::centred);
        }

        // LINK: analyse the reference alongside the mix. Engaged is the loud
        // state here because it is what puts a second curve on the scope.
        auto link = linkButtonArea.toFloat();
        omix::materials::drawButton (g, link, pal, linkEnabled, false, false, radiusFor (omix::radius::control));

        // A real link glyph rather than the ⇄ arrows: those read as "swap",
        // which is what A/B does, and this button is the opposite - it puts
        // both curves on screen at once.
        omix::icons::draw (g, omix::icons::Icon::link, link,
                           linkEnabled ? pal.copperBright : pal.slate300, 0.6f);

        // LINK's alignment pass failed to find a confident match: spectrum
        // linking above still ran, but playback isn't following the
        // transport - a small warn-colored dot says so without a second
        // control to remember, same "additive, not a separate readout"
        // spirit as the rest of LINK.
        if (linkEnabled && alignmentFailed)
        {
            const auto dot = link.removeFromTop (link.getHeight() * 0.34f).removeFromRight (link.getWidth() * 0.34f);
            g.setColour (pal.correlationWarn);
            g.fillEllipse (dot.reduced (dot.getWidth() * 0.15f));
        }
    }

    //== Analyzer trims ========================================================
    // SMOOTH, RANGE and AVG WIN are live drags (ticket "Analyzer trims and
    // readouts"); trimKnobAreas is computed once in layOutChassis so this
    // paint and mouseDown/mouseDrag agree on where they are. TILT was removed
    // (it never had an engine parameter - the slope toolbar in the analyzer
    // already owns tilt, so the knob only looked interactive without doing
    // anything).
    {
        const struct { const char* label; juce::String value; float proportion; } trims[]
        {
            { "SMOOTH",  omix::SpectrumEngine::smoothOctaveLabel (smoothProportion), smoothProportion },
            { "RANGE",   juce::String (juce::roundToInt (omix::SpectrumEngine::rangeDbFor (rangeProportion))) + " dB", rangeProportion },
            { "AVG WIN", juce::String (omix::SpectrumEngine::averageWindowSecondsFor (avgWinProportion), 1) + " s", avgWinProportion }
        };

        for (size_t i = 0; i < std::size (trims); ++i)
        {
            const auto& trim = trims[i];
            auto group = trimKnobAreas[i].toFloat();

            // 48 rather than 38: these are drag targets, and at the default
            // window size a 38 mock-px knob lands at 30 real px - small for a
            // control you nudge by feel while listening. This is also the only
            // knob in the plugin, so there is room to give it presence.
            const auto knobSize = pxf (48.0f);
            auto knob = group.removeFromLeft (knobSize).withSizeKeepingCentre (knobSize, knobSize);
            omix::materials::drawKnob (g, knob, pal, trim.proportion);

            group.removeFromLeft (pxf (10.0f));   // knob-to-label gap, was folded into the text inset

            // Label over value, with a gap: the two used to share a 32 px box
            // split 14/18, which put the value's cap-height straight under the
            // label's baseline.
            auto text = group.withSizeKeepingCentre (group.getWidth(), pxf (38.0f));
            omix::materials::drawEngravedText (g, trim.label, text.removeFromTop (pxf (14.0f)),
                                               omix::fonts::controlLabel (pxf (9.5f)), pal.slate300,
                                               juce::Justification::centredLeft);
            text.removeFromTop (pxf (4.0f));
            omix::materials::drawIlluminatedText (g, trim.value, text.removeFromTop (pxf (16.0f)),
                                                  omix::fonts::readout (pxf (12.0f)), pal.copper,
                                                  juce::Justification::centredLeft);
        }
    }

    paintLoudnessReadouts (g, readoutArea.toFloat(), 5);

    //== Reference gain / sample-rate note =====================================
    if (referenceStatus.loaded || referenceStatus.message.isNotEmpty())
    {
        auto note = juce::Rectangle<float> (abSwitchArea.getX(), (float) footerArea.getBottom() - pxf (16.0f),
                                            (float) (readoutArea.getX() - abSwitchArea.getX()), pxf (12.0f));

        const auto text = referenceStatus.loaded
                            ? "GAIN " + juce::String (referenceStatus.gainDb, 1) + " dB"
                                  + (referenceStatus.message.isEmpty() ? juce::String()
                                                                       : "   " + referenceStatus.message)
                            : referenceStatus.message;

        omix::materials::drawEngravedText (g, text, note, omix::fonts::readout (pxf (9.0f)),
                                           pal.slate300, juce::Justification::centredRight);
    }
}

void OpenMixAudioProcessorEditor::paintLoudnessReadouts (juce::Graphics& g, juce::Rectangle<float> area, int columns)
{
    if (area.isEmpty())
        return;

    const auto& pal = lookAndFeel.getPalette();

    // A loudness figure only exists once the gate has something to measure;
    // until then the readout says so rather than inventing a number.
    const auto& loud = meterSnapshot.loudness;

    const auto lufs = [] (float value)
    {
        return value > omix::LoudnessEngine::silence ? juce::String (value, 1) : juce::String ("--.-");
    };

    const auto db = [] (float value)
    {
        return value > -100.0f ? juce::String (value, 1) : juce::String ("--.-");
    };

    const struct { const char* label; juce::String value; juce::Colour colour; } readouts[]
    {
        { "PEAK",      db (loud.samplePeakDb),     pal.copper        },
        { "TRUE PEAK", db (loud.truePeakDb),       pal.dataTertiary  },
        { "LUFS S",    lufs (loud.shortTermLufs),  pal.copper        },
        { "LUFS I",    lufs (loud.integratedLufs), pal.copper        },
        { "PLR",       juce::String (loud.plr, 1), pal.correlationOk }
    };

    // One row in the footer, a grid in compact - the figures are the same, only
    // the shape of the space they are given differs.
    if (columns >= (int) std::size (readouts))
    {
        auto well = area.withSizeKeepingCentre (area.getWidth(), pxf (58.0f));
        omix::materials::drawWell (g, well, pal, radiusFor (omix::radius::well));

        auto row = well.reduced (pxf (4.0f), pxf (9.0f));
        const auto cellWidth = row.getWidth() / (float) std::size (readouts);

        for (const auto& r : readouts)
        {
            // 10 px of side inset, not 14: five cells in one well were each
            // giving up 28 px to padding, which is what pushed "TRUE PEAK"
            // into wrapping distance of its own cell edge.
            auto cell = row.removeFromLeft (cellWidth).reduced (pxf (10.0f), 0.0f);

            omix::materials::drawEngravedText (g, r.label, cell.removeFromTop (pxf (12.0f)),
                                               omix::fonts::controlLabel (pxf (9.5f)), pal.slate300,
                                               juce::Justification::centredLeft);
            cell.removeFromTop (pxf (4.0f));   // label sat directly on the figure's cap-height
            omix::materials::drawIlluminatedText (g, r.value, cell,
                                                  omix::fonts::readout (pxf (16.0f)), r.colour,
                                                  juce::Justification::centredLeft);
        }

        return;
    }

    const auto gap = pxf (5.0f);
    const auto cellWidth = (area.getWidth() - gap * (float) (columns - 1)) / (float) columns;
    const auto cellHeight = pxf (34.0f);

    for (size_t i = 0; i < std::size (readouts); ++i)
    {
        const auto column = (int) i % columns;
        const auto rowIndex = (int) i / columns;

        juce::Rectangle<float> cell (area.getX() + (float) column * (cellWidth + gap),
                                     area.getY() + (float) rowIndex * (cellHeight + gap),
                                     cellWidth, cellHeight);

        if (cell.getBottom() > area.getBottom())
            break;

        omix::materials::drawWell (g, cell, pal, radiusFor (omix::radius::control));

        auto text = cell.reduced (pxf (8.0f), pxf (4.0f));
        omix::materials::drawEngravedText (g, readouts[i].label, text.removeFromTop (pxf (11.0f)),
                                           omix::fonts::controlLabel (pxf (9.0f)), pal.slate300,
                                           juce::Justification::centredLeft);
        omix::materials::drawIlluminatedText (g, readouts[i].value, text,
                                              omix::fonts::readout (pxf (13.0f)), readouts[i].colour,
                                              juce::Justification::centredLeft);
    }
}

void OpenMixAudioProcessorEditor::paintMeterRail (juce::Graphics& g)
{
    // FULL takes the rail's rectangle away entirely; nothing to draw.
    if (meterRailArea.isEmpty())
        return;

    // Bypassed: same desaturate-and-dim the mock applies to the whole
    // workspace (html bypassFilter). isBypassed() is a single param read, so
    // computing the dimmed copy here rather than caching it costs nothing.
    const auto pal = isBypassed() ? lookAndFeel.getPalette().bypassedDim() : lookAndFeel.getPalette();

    omix::materials::drawPanel (g, meterRailArea.toFloat(), pal);

    // The printed scale sits between the two bars so it reads for both, and it
    // is drawn from the same floor and ceiling the bars use — a scale that
    // disagrees with its meter is worse than no scale.
    const auto drawColumn = [&] (juce::Rectangle<int> area, const char* label,
                                 float levelDb, float holdDb, bool scaleOnLeft)
    {
        auto column = area.toFloat();

        omix::materials::drawEngravedText (g, label, column.removeFromTop (pxf (16.0f)),
                                           omix::fonts::controlLabel (pxf (9.0f)),
                                           pal.slate300, juce::Justification::centred);

        omix::materials::drawIlluminatedText (g, levelDb > -100.0f ? juce::String (levelDb, 1) : "--.-",
                                              column.removeFromBottom (pxf (14.0f)),
                                              omix::fonts::readout (pxf (10.0f)), pal.copper,
                                              juce::Justification::centred);

        omix::materials::drawWell (g, column, pal, radiusFor (omix::radius::control));

        auto scale = scaleOnLeft ? column.removeFromLeft (pxf (22.0f))
                                 : column.removeFromRight (pxf (22.0f));
        omix::materials::drawMeterScale (g, scale.reduced (pxf (2.0f), pxf (4.0f)), pal);
        omix::materials::drawMeter (g, column.reduced (pxf (4.0f)), pal, levelDb, holdDb);
    };

    drawColumn (inputMeterArea,  "IN",  meterSnapshot.inputLevelDb,  meterSnapshot.inputHoldDb,  true);
    drawColumn (outputMeterArea, "OUT", meterSnapshot.outputLevelDb, meterSnapshot.outputHoldDb, false);
}

void OpenMixAudioProcessorEditor::paintLowerPanePlaceholders (juce::Graphics&)
{
    // Band solo (ticket "Band isolation") and the monitor section (ticket
    // "Monitor section") are both real child components now (bandSoloView,
    // monitorSection), not placeholders - nothing left to draw here.
}

void OpenMixAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getPalette();

    // The chassis fills the editor; the wall texture behind it belongs to the
    // standalone shell only, never inside the plugin frame (design §2).
    omix::materials::drawChassis (g, getLocalBounds().toFloat(), pal);

    if (gallery.isVisible())
        return;

    if (compactMode)
    {
        // The vertical strip: header, meters + readouts, then the panel behind
        // A/B. Everything else in compact is a child component drawing itself.
        paintCompactHeader (g);
        paintMeterRail (g);
        paintLoudnessReadouts (g, readoutArea.toFloat(), 2);
        omix::materials::drawPanel (g, footerArea.toFloat(), pal, true);
        return;
    }

    const auto gutter = px (12);

    // Seams: between header/workspace, workspace/footer, and either side of the
    // panes the workspace is divided into. The rail's seam only exists while
    // the rail does (FULL takes it).
    drawSeam (g, { headerArea.getX(), headerArea.getBottom(), headerArea.getWidth(), gutter }, false);
    drawSeam (g, { footerArea.getX(), footerArea.getY() - gutter, footerArea.getWidth(), gutter }, false);

    if (! meterRailArea.isEmpty())
        drawSeam (g, { workspaceArea.getRight() - meterRailArea.getWidth() - gutter, workspaceArea.getY(),
                       gutter, workspaceArea.getHeight() }, true);

    paintHeader (g);
    paintMeterRail (g);
    paintLowerPanePlaceholders (g);
    paintFooter (g);

    // The rest of the workspace is drawn by its scope children: the spectrum on
    // top, oscilloscope and vectorscope sharing the lower row.
}

void OpenMixAudioProcessorEditor::layOutReferenceDrawer()
{
    // Open, the drawer overlays the workspace above the footer — that's the
    // point of a drop-down. Collapsed, it used to keep the same full footer
    // width at a fixed 50 px tall, which opaquely painted over (and ate
    // clicks meant for) the last ~40 px of the meter rail, waveform and
    // stereo views sitting directly above it. Collapsed, it shrinks to just
    // the caret's own square instead, so it can't cover anything else.
    const auto isOpen = referenceDrawer.isOpen();
    juce::Rectangle<int> bounds;

    if (isOpen)
    {
        const auto height = omix::ReferenceDrawer::openHeightFor (footerArea.getWidth());
        bounds = { footerArea.getX(), footerArea.getY() - height, footerArea.getWidth(), height };
    }
    else
    {
        const auto square = omix::ReferenceDrawer::collapsedSquare();
        bounds = { footerArea.getX(), footerArea.getY() - square, square, square };
    }

    // Only an actual open/close toggle animates; a window resize while the
    // drawer is already open (or closed) just re-lays-out at the new size -
    // gliding it there too would fight the resize the user is doing by hand.
    if (isOpen != referenceDrawerWasOpen && getWidth() > 0)
        juce::Desktop::getInstance().getAnimator().animateComponent (&referenceDrawer, bounds, 1.0f, 150, false, 1.0, 1.0);
    else
        referenceDrawer.setBounds (bounds);

    referenceDrawerWasOpen = isOpen;
    referenceDrawer.toFront (false);
}

juce::Rectangle<int> OpenMixAudioProcessorEditor::areaForScope (MainScope scope) const
{
    // Compact has room for one scope, and the mock gives it to the spectrum.
    if (compactMode)
        return scope == MainScope::spectrum ? mainScopeArea : juce::Rectangle<int>();

    if (scope == mainScope)
        return mainScopeArea;

    // The two scopes that were not promoted fill the lower row's slots in
    // their default order, so promoting a mini drops the old main into the
    // slot the promoted one vacated.
    const MainScope order[] { MainScope::spectrum, MainScope::waveform, MainScope::stereo };
    const juce::Rectangle<int> slots[] { waveformArea, stereoArea };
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

    bandSoloView.setVisible (! bandSoloArea.isEmpty());
    monitorSection.setVisible (! monitorArea.isEmpty());
}

void OpenMixAudioProcessorEditor::setMainScope (MainScope scope)
{
    if (mainScope == scope)
        return;

    mainScope = scope;
    resized();
    repaint();
}

void OpenMixAudioProcessorEditor::setFullView (bool shouldBeFull)
{
    fullView = shouldBeFull;
    resized();
    repaint();
}

void OpenMixAudioProcessorEditor::setLowerCollapsed (bool shouldCollapse)
{
    lowerCollapsed = shouldCollapse;
    resized();
    repaint();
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
    if (compactMode)
        layOutCompact();
    else
        layOutChassis();

    spectrum.setBounds (areaForScope (MainScope::spectrum));
    spectrum.setIsMainScope (mainScope == MainScope::spectrum);

    const auto waveformSlot = areaForScope (MainScope::waveform);
    waveformView.setBounds (waveformSlot);
    fullTrackWaveformView.setBounds (waveformSlot);
    waveformView.setIsMainScope (mainScope == MainScope::waveform);

    stereoView.setBounds (areaForScope (MainScope::stereo));
    stereoView.setIsMainScope (mainScope == MainScope::stereo);
    abSwitch.setBounds (abSwitchArea);
    monitorSection.setBounds (monitorArea);
    bandSoloView.setBounds (bandSoloArea);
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
    //== Scope selector and view modes ========================================
    {
        const MainScope scopes[] { MainScope::spectrum, MainScope::waveform, MainScope::stereo };

        for (size_t i = 0; i < scopeButtonAreas.size(); ++i)
        {
            if (scopeButtonAreas[i].contains (event.getPosition()))
            {
                setMainScope (scopes[i]);
                return;
            }
        }
    }

    if (fullButtonArea.contains (event.getPosition()))
    {
        setFullView (! fullView);
        return;
    }

    if (lowerButtonArea.contains (event.getPosition()))
    {
        setLowerCollapsed (! lowerCollapsed);
        return;
    }

    if (compactButtonArea.contains (event.getPosition()))
    {
        setCompactMode (! compactMode);
        return;
    }

    if (bypassButtonArea.contains (event.getPosition()))
    {
        toggleBypass();
        return;
    }

    if (sourceFieldArea.contains (event.getPosition()))
    {
        chooseReferenceFile();
        return;
    }

    if (linkButtonArea.contains (event.getPosition()))
    {
        setLinkEnabled (! linkEnabled);
        return;
    }

    for (int i = 0; i < (int) loopCellAreas.size(); ++i)
    {
        if (loopCellAreas[(size_t) i].contains (event.getPosition()))
        {
            processorRef.getLoopRegions().setSelected (i);
            repaint (footerArea);
            repaint (waveformArea);
            return;
        }
    }

    // Analyzer trims: SMOOTH (0), RANGE (1), AVG WIN (2).
    for (int i = 0; i < (int) trimKnobAreas.size(); ++i)
    {
        if (trimKnobAreas[(size_t) i].contains (event.getPosition()))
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

    repaint (footerArea);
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
    repaint (footerArea);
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

    repaint (waveformArea);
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

    repaint (headerArea);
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

    repaint (footerArea);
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

void OpenMixAudioProcessorEditor::chooseReferenceFile()
{
    auto& player = processorRef.getReferencePlayer();

    fileChooser = std::make_unique<juce::FileChooser> ("Load reference",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       player.getReadableFormatsWildcard());

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  if (const auto file = chooser.getResult(); file != juce::File())
                                      loadReference (file);
                              });
}

void OpenMixAudioProcessorEditor::loadReference (const juce::File& file)
{
    processorRef.getReferencePlayer().load (file);
    repaint (footerArea);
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
    repaint (footerArea);
}

void OpenMixAudioProcessorEditor::fileDragExit (const juce::StringArray&)
{
    fileDragActive = false;
    repaint (footerArea);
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

    repaint (footerArea);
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