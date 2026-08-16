#include "SpectrumView.h"

#include "Fonts.h"
#include "IconPaths.h"
#include "Materials.h"

namespace omix
{

namespace
{
    // Gridlines of the mock: decade anchors plus the 2/3/5 subdivisions, with
    // 100 / 1k / 10k drawn in the major colour.
    struct GridLine { float hz; const char* label; bool major; };

    constexpr GridLine frequencyGrid[]
    {
        {    20.0f, "20",   false }, {    30.0f, "30",  false }, {    50.0f, "50",  false },
        {   100.0f, "100",  true  }, {   200.0f, "200", false }, {   300.0f, "300", false },
        {   500.0f, "500",  false }, {  1000.0f, "1k",  true  }, {  2000.0f, "2k",  false },
        {  3000.0f, "3k",   false }, {  5000.0f, "5k",  false }, { 10000.0f, "10k", true  },
        { 20000.0f, "20k",  false }
    };

    constexpr float displayCeilingDb =   0.0f;

    juce::String slopeLabel (float slope)
    {
        return juce::String (slope, juce::exactlyEqual (slope, std::floor (slope)) ? 0 : 1);
    }

}

/** Perform/undo swap the target-line dB level, the same shape as
    LoopRegions' own SetRegionAction - a drag calls setTargetLineDirect()
    freely, then the gesture becomes one undo step once mouseUp closes the
    transaction. */
class SpectrumView::SetTargetLineAction final : public juce::UndoableAction
{
public:
    SetTargetLineAction (SpectrumView& ownerIn, float beforeIn, float afterIn)
        : owner (ownerIn), before (beforeIn), after (afterIn) {}

    bool perform() override { owner.setTargetLineDirect (after); return true; }
    bool undo() override    { owner.setTargetLineDirect (before); return true; }

private:
    SpectrumView& owner;
    float before, after;
};

/** Perform/undo swap of the selected guide zone, the same shape as
    SetTargetLineAction - a drag calls setGuideZoneDirect() freely, then the
    gesture becomes one undo step once mouseUp closes the transaction. */
class SpectrumView::SetGuideZoneAction final : public juce::UndoableAction
{
public:
    SetGuideZoneAction (SpectrumView& ownerIn, GuideZone beforeIn, GuideZone afterIn)
        : owner (ownerIn), before (beforeIn), after (afterIn) {}

    bool perform() override { owner.setGuideZoneDirect (after); return true; }
    bool undo() override    { owner.setGuideZoneDirect (before); return true; }

private:
    SpectrumView& owner;
    GuideZone before, after;
};

SpectrumView::SpectrumView (const Palette& p, juce::UndoManager& undoManagerIn, GuideStore& guideStoreIn, BandIsolation& bandIsolationIn)
    : undoManager (undoManagerIn), guideStore (guideStoreIn), bandIsolation (bandIsolationIn), palette (p)
{
    curveDb.fill (SpectrumEngine::floorDb);
    referenceCurveDb.fill (SpectrumEngine::floorDb);
    frozenCurveDb.fill (SpectrumEngine::floorDb);

    for (size_t i = 0; i < slopeButtons.size(); ++i)
    {
        auto& button = slopeButtons[i];

        button.setButtonText (slopeLabel (slopeOptions[i]));
        button.setClickingTogglesState (true);
        button.setRadioGroupId (1);
        button.setToggleState (i == defaultSlopeIndex, juce::dontSendNotification);
        button.getProperties().set ("cornerRadius", 3.0);   // mock line 88: 3px pill-group button

        button.onClick = [this, i]
        {
            slope = slopeOptions[i];

            // The tilt is a display transform, so a slope change re-tilts the
            // curve already on screen rather than waiting for new audio
            // (spec §3).
            rebuildPaths();
            repaint();
        };

        addAndMakeVisible (button);
    }

    // AVG / INST: which curve setSnapshot() reads out of the snapshot.
    // Radio-grouped, same convention as the slope buttons above.
    avgButton.setClickingTogglesState (true);
    avgButton.setRadioGroupId (2);
    avgButton.setToggleState (useAveragedCurve, juce::dontSendNotification);
    avgButton.getProperties().set ("cornerRadius", 3.0);   // mock line 96: 3px pill-group button
    avgButton.onClick = [this] { useAveragedCurve = true; refreshMixCurve(); };

    instButton.setClickingTogglesState (true);
    instButton.setRadioGroupId (2);
    instButton.setToggleState (! useAveragedCurve, juce::dontSendNotification);
    instButton.getProperties().set ("cornerRadius", 3.0);
    instButton.onClick = [this] { useAveragedCurve = false; refreshMixCurve(); };

    // FREEZE holds whatever curve is on screen right now - a plain copy, not
    // a mode switch, so releasing it just resumes reading the live snapshot.
    //
    // A snowflake and no word: the toolbar is the most crowded strip in the
    // plugin, "FREEZE" was costing 66 px next to two more text buttons, and
    // frozen-as-ice is the one metaphor nobody needs explaining. The tooltip
    // carries the word for anyone who wants it.
    freezeButton.getProperties().set ("icon", (int) icons::Icon::snowflake);
    freezeButton.setButtonText ({});
    freezeButton.setTooltip ("Freeze the displayed curve");
    freezeButton.setClickingTogglesState (true);
    freezeButton.onClick = [this]
    {
        frozen = freezeButton.getToggleState();

        if (frozen)
            frozenCurveDb = curveDb;

        refreshMixCurve();
    };

    // Capture takes what is on screen now. With no reference curve there is
    // nothing to take, so the button says so by being unavailable rather than
    // by capturing silence.
    captureButton.getProperties().set ("icon", (int) icons::Icon::camera);
    captureButton.setTooltip ("Store the reference curve as a target");
    captureButton.onClick = [this]
    {
        if (hasReferenceCurve() && onCaptureCurve != nullptr)
            onCaptureCurve (referenceCurveDb);
    };

    addAndMakeVisible (avgButton);
    addAndMakeVisible (instButton);
    addAndMakeVisible (freezeButton);
    addAndMakeVisible (captureButton);

    // Promoted by default: SpectrumView is the main scope at startup. Set
    // directly rather than via setPromoted() so this doesn't fire the
    // GL-attach side effect below before the callbacks are even registered -
    // GL attachment is deferred to parentHierarchyChanged() regardless.
    promotable.setPromoted (true);
    promotable.attachTo (*this);

    promotable.onBypassedChanged = [this] { repaint(); };

    promotable.onPromotedChanged = [this]
    {
        // A GL-attached component composites on its own hardware layer above
        // every plain-painted sibling regardless of z-order (JUCE/OS quirk) -
        // that is what let this preview paint over the reference drawer while
        // demoted. Falling back to software painting while demoted fixes the
        // z-order and costs nothing worth noticing at mini-panel size.
        if (glContextAttached && ! promotable.isPromoted())
        {
            openGLContext.detach();
            glContextAttached = false;
        }
        else if (! glContextAttached && promotable.isPromoted() && isShowing())
        {
            openGLContext.attachTo (*this);
            glContextAttached = true;
        }

        resized();
        repaint();
    };

    //== Placement guides (ticket "Placement guides") ======================
    guidesButton.setClickingTogglesState (true);
    guidesButton.setToggleState (guidesEnabled, juce::dontSendNotification);
    guidesButton.onClick = [this]
    {
        guidesEnabled = guidesButton.getToggleState();
        repaint (plotArea);
    };

    for (int i = 0; i < guideStore.getNumSets(); ++i)
        genreCombo.addItem (guideStore.getSet (i).name, i + 1);
    genreCombo.setSelectedId (guideStore.getSelectedSetIndex() + 1, juce::dontSendNotification);
    genreCombo.onChange = [this]
    {
        guideStore.setSelectedSetIndex (genreCombo.getSelectedId() - 1);
        refreshGuideZoneAreas();
        repaint (plotArea);
    };

    prevElementButton.getProperties().set ("icon", (int) icons::Icon::chevronLeft);
    prevElementButton.setTooltip ("Previous element");
    prevElementButton.onClick = [this]
    {
        guideStore.setSelectedElementIndex (guideStore.getSelectedElementIndex() - 1);
        refreshGuideZoneAreas();
        repaint (plotArea);
        repaint (placementBarArea);
    };

    nextElementButton.getProperties().set ("icon", (int) icons::Icon::chevronRight);
    nextElementButton.setTooltip ("Next element");
    nextElementButton.onClick = [this]
    {
        guideStore.setSelectedElementIndex (guideStore.getSelectedElementIndex() + 1);
        refreshGuideZoneAreas();
        repaint (plotArea);
        repaint (placementBarArea);
    };

    saveGuideSetButton.getProperties().set ("icon", (int) icons::Icon::save);
    saveGuideSetButton.setButtonText ("SAVE SET");   // the icon carries "save"; the word said it twice
    saveGuideSetButton.onClick = [this] { promptSaveGuideSet(); };

    addAndMakeVisible (guidesButton);
    addAndMakeVisible (genreCombo);
    addAndMakeVisible (prevElementButton);
    addAndMakeVisible (nextElementButton);
    addAndMakeVisible (saveGuideSetButton);
}

SpectrumView::~SpectrumView()
{
    if (glContextAttached)
        openGLContext.detach();
}

/** GL context creation/attachment can block on window-server/GPU-driver
    setup (a well-documented JUCE gotcha), so it must not run synchronously
    while this component is being constructed as a child of the editor -
    many hosts (Logic's out-of-process AU extension, sandboxed AAX hosts,
    etc.) construct the editor on a thread they are themselves synchronously
    waiting on, and a stall here reads as the plugin hanging as soon as it's
    applied. Deferred until the component is actually showing in a real
    top-level window, and attached only once. */
void SpectrumView::parentHierarchyChanged()
{
    if (! glContextAttached && isShowing())
    {
        glContextAttached = true;
        openGLContext.attachTo (*this);
    }
}

//==============================================================================
void SpectrumView::setSnapshot (const AnalysisEngine::Snapshot& snapshot)
{
    const juce::ScopedLock sl (stateLock);

    lastSnapshot = snapshot;

    // FREEZE holds the mix curve at whatever it was the moment it was
    // pressed - the reference (and so the delta and the advice) still
    // updates live, since freezing your own mix is the point, not blinding
    // yourself to what you're comparing it against.
    const auto& incomingMixDb = useAveragedCurve ? snapshot.spectrumAvgDb : snapshot.spectrumDb;
    const auto& mixDb = frozen ? frozenCurveDb : incomingMixDb;

    if (mixDb == curveDb
        && snapshot.referenceDb == referenceCurveDb
        && snapshot.referenceValid == referenceValid)
        return;

    curveDb = mixDb;
    referenceCurveDb = snapshot.referenceDb;
    referenceValid = snapshot.referenceValid;

    captureButton.setEnabled (hasReferenceCurve());

    rebuildPaths();
    repaint();
}

/** Re-picks the mix curve from the last snapshot without waiting for new
    audio - AVG/INST and FREEZE are UI clicks, and a click has to redraw
    immediately even against a silent, unchanging input. */
void SpectrumView::refreshMixCurve()
{
    const juce::ScopedLock sl (stateLock);

    const auto& incomingMixDb = useAveragedCurve ? lastSnapshot.spectrumAvgDb : lastSnapshot.spectrumDb;
    curveDb = frozen ? frozenCurveDb : incomingMixDb;

    rebuildPaths();
    repaint();
}

void SpectrumView::setLinkEnabled (bool shouldLink)
{
    const juce::ScopedLock sl (stateLock);

    if (linkEnabled == shouldLink)
        return;

    linkEnabled = shouldLink;
    captureButton.setEnabled (hasReferenceCurve());

    rebuildPaths();
    repaint();
}

void SpectrumView::setReferenceName (const juce::String& name)
{
    const juce::ScopedLock sl (stateLock);

    if (referenceName == name)
        return;

    referenceName = name;
    repaint();
}

void SpectrumView::setTargetCurve (const TargetCurve& newTarget)
{
    const juce::ScopedLock sl (stateLock);

    if (target.captured == newTarget.captured && target.db == newTarget.db)
        return;

    target = newTarget;
    rebuildPaths();
    repaint();
}

void SpectrumView::setDisplayRangeDb (float rangeDb)
{
    const juce::ScopedLock sl (stateLock);

    rangeDb = juce::jlimit (SpectrumEngine::minDisplayRangeDb, SpectrumEngine::maxDisplayRangeDb, rangeDb);

    if (juce::exactlyEqual (rangeDb, displayRangeDb))
        return;

    displayRangeDb = rangeDb;
    rebuildPaths();
    repaint();
}

void SpectrumView::setSignalActive (bool isActive)
{
    const juce::ScopedLock sl (stateLock);

    if (signalActive == isActive)
        return;

    signalActive = isActive;
    rebuildPaths();
    repaint();
}

void SpectrumView::setTargetLineDirect (float db)
{
    const juce::ScopedLock sl (stateLock);

    targetLineDb = db;
    repaint();
}

void SpectrumView::setGuideZoneDirect (GuideZone zone)
{
    guideStore.setSelectedZone (zone);
    refreshGuideZoneAreas();
    repaint (plotArea);
}

/** Text prompt for the guide-set name (ticket "Placement guides",
    "save the result as your own guide set") - a modal AlertWindow rather
    than a custom dialog component, since JUCE already provides one. */
void SpectrumView::promptSaveGuideSet()
{
    auto* window = new juce::AlertWindow ("Save Guide Set",
                                          "Name for this guide set:",
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", guideStore.getSelectedSet().name);
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, window] (int result)
        {
            if (result == 1)
            {
                const auto name = window->getTextEditorContents ("name").trim();

                if (name.isNotEmpty())
                {
                    guideStore.saveCurrentSetAsCustom (name);

                    // Rebuild rather than diff - saveCurrentSetAsCustom() may
                    // have appended a new set or overwritten an existing one,
                    // and either way the combo has to read back the store's
                    // current names and count.
                    genreCombo.clear (juce::dontSendNotification);
                    for (int i = 0; i < guideStore.getNumSets(); ++i)
                        genreCombo.addItem (guideStore.getSet (i).name, i + 1);
                    genreCombo.setSelectedId (guideStore.getSelectedSetIndex() + 1, juce::dontSendNotification);
                }
            }
        }), true);
}

//==============================================================================
float SpectrumView::displayDbAt (const std::array<float, SpectrumEngine::numPoints>& source,
                                 int i) const noexcept
{
    // At rest there is no real signal behind curveDb — just its flat floor —
    // so tilting it would draw a diagonal line over silence rather than the
    // slope actually meaning anything.
    const auto tiltDb = signalActive
                           ? SpectrumEngine::slopeGainDb (SpectrumEngine::pointFrequency (i), slope)
                           : 0.0f;
    return source[(size_t) i] + tiltDb;
}

float SpectrumView::xForFrequency (float hz) const noexcept
{
    // Three decades, 20 Hz to 20 kHz, linear in log f.
    const auto proportion = std::log10 (hz / SpectrumEngine::minHz) / 3.0f;
    return (float) plotArea.getX() + proportion * (float) plotArea.getWidth();
}

float SpectrumView::frequencyForX (float x) const noexcept
{
    if (plotArea.getWidth() <= 0)
        return SpectrumEngine::minHz;

    const auto proportion = ((float) x - (float) plotArea.getX()) / (float) plotArea.getWidth();
    return SpectrumEngine::minHz * std::pow (10.0f, juce::jlimit (0.0f, 1.0f, proportion) * 3.0f);
}

float SpectrumView::yForDecibels (float db) const noexcept
{
    const auto proportion = juce::jlimit (0.0f, 1.0f,
                                          (displayCeilingDb - db) / (displayCeilingDb - (-displayRangeDb)));
    return (float) plotArea.getY() + proportion * (float) plotArea.getHeight();
}

float SpectrumView::yForTargetLine (float db) const noexcept
{
    return yForDecibels (db);
}

bool SpectrumView::isOverTargetHandle (juce::Point<float> p) const noexcept
{
    return targetHandleArea.expanded (2.0f).contains (p);
}

/** A guide zone's rectangle in plot coordinates: x from its frequency range,
    y from its level range - the same xForFrequency()/yForDecibels() mapping
    the curve itself is drawn with, so a zone always sits under the level it
    names regardless of slope or RANGE trim. Levels aren't slope-corrected
    (a target level is absolute, not tilted display), so this reads
    displayRangeDb directly rather than going through displayDbAt(). */
juce::Rectangle<float> SpectrumView::guideZoneBounds (const GuideZone& zone) const noexcept
{
    const auto x0 = xForFrequency (zone.loHz);
    const auto x1 = xForFrequency (zone.hiHz);
    const auto y0 = yForDecibels (zone.hiDb);
    const auto y1 = yForDecibels (zone.loDb);

    return { x0, y0, x1 - x0, y1 - y0 };
}

bool SpectrumView::isOverSelectedZone (juce::Point<float> p) const noexcept
{
    return guidesEnabled && guideZoneAreas[(size_t) guideStore.getSelectedElementIndex()].contains (p);
}

//==============================================================================
void SpectrumView::rebuildPaths()
{
    // CriticalSection is recursive, so this is safe whether the caller
    // already holds stateLock (setSnapshot etc) or not (resized()).
    const juce::ScopedLock sl (stateLock);

    curveStroke.clear();
    curveFill.clear();
    referenceStroke.clear();
    referenceFill.clear();
    targetStroke.clear();

    if (plotArea.isEmpty())
        return;

    // One walk over the display points builds every curve in the well, since
    // they all share the same x positions and the same tilt.
    const auto buildCurve = [this] (const std::array<float, SpectrumEngine::numPoints>& source,
                                    juce::Path& stroke, juce::Path* fill)
    {
        stroke.preallocateSpace (SpectrumEngine::numPoints * 3);

        for (int i = 0; i < SpectrumEngine::numPoints; ++i)
        {
            const auto x = xForFrequency (SpectrumEngine::pointFrequency (i));
            const auto y = yForDecibels (displayDbAt (source, i));

            if (i == 0)
                stroke.startNewSubPath (x, y);
            else
                stroke.lineTo (x, y);
        }

        if (fill == nullptr)
            return;

        *fill = stroke;
        fill->lineTo ((float) plotArea.getRight(), (float) plotArea.getBottom());
        fill->lineTo ((float) plotArea.getX(),     (float) plotArea.getBottom());
        fill->closeSubPath();
    };

    buildCurve (curveDb, curveStroke, &curveFill);

    if (hasReferenceCurve())
        buildCurve (referenceCurveDb, referenceStroke, &referenceFill);

    if (target.captured)
        buildCurve (target.db, targetStroke, nullptr);
}

//==============================================================================
void SpectrumView::paintToolbar (juce::Graphics& g)
{
    auto row = toolbarArea.toFloat();

    if (narrow)
    {
        // Mock's compact panel caption: just "SPECTRUM", no SLOPE selector,
        // dB/oct, or the ANALYZE · SPECTRUM sign-off - there is no room left
        // once FREEZE and Δ have theirs (html line 574).
        materials::drawEngravedText (g, "SPECTRUM", row.removeFromLeft (68.0f),
                                     fonts::controlLabel (9.0f), activePalette.slate300,
                                     juce::Justification::centredLeft);
        return;
    }

    if (! promotable.isPromoted())
        return;

    materials::drawEngravedText (g, "SPECTRUM", row.removeFromLeft (tightToolbar ? 70.0f : 84.0f),
                                 fonts::sectionHeader (10.0f), activePalette.slate300,
                                 juce::Justification::centredLeft);

    materials::drawEngravedText (g, "SLOPE", slopeLabelArea.toFloat(),
                                 fonts::controlLabel (9.0f), activePalette.slate300,
                                 juce::Justification::centredLeft);

    materials::drawEngravedText (g, "dB/oct",
                                 row.withX ((float) slopeButtons.back().getRight() + (tightToolbar ? 5.0f : 8.0f))
                                    .withWidth (tightToolbar ? 34.0f : 44.0f),
                                 fonts::readout (9.0f), activePalette.slate300,
                                 juce::Justification::centredLeft);
}

void SpectrumView::paintLegend (juce::Graphics& g)
{
    // Which colour is which, in the mock's position — a two-curve display
    // without a key is a puzzle.
    const auto font = fonts::readout (9.0f);
    auto legend = juce::Rectangle<float> ((float) plotArea.getX() + 8.0f,
                                          (float) plotArea.getY() + 4.0f,
                                          (float) plotArea.getWidth() - 16.0f, 14.0f);

    const auto entry = [&] (juce::Colour colour, const juce::String& text)
    {
        const auto width = juce::GlyphArrangement::getStringWidth (font, text) + 24.0f;
        auto cell = legend.removeFromLeft (width);

        g.setColour (colour);
        g.fillRect (cell.getX(), cell.getCentreY() - 1.0f, 14.0f, 2.0f);

        g.setFont (font);
        g.drawText (text, cell.withTrimmedLeft (18.0f), juce::Justification::centredLeft, false);
    };

    entry (activePalette.dataPrimary, "MIX");

    if (hasReferenceCurve())
        entry (activePalette.dataReference, referenceName.isNotEmpty() ? referenceName : juce::String ("REFERENCE"));

    if (target.captured)
        entry (activePalette.dataTertiary, "TARGET");
}

/** Point-in-time mix-vs-reference comparison (replaces the old always-on
    delta strip, per the ticket: the strip's own space was mostly wasted
    reading "LINK a reference..." whenever nothing was linked, and its
    fixed ±6 dB gutter clipped anything bigger). Hovering the well now shows
    frequency, each curve's level at that exact x, and their difference,
    with a dot dropped on each curve so the numbers have somewhere to point. */
void SpectrumView::paintCursorReadout (juce::Graphics& g)
{
    // Demoted to a mini slot, hovering is a plain "this is clickable" cue
    // (see the pointing-hand cursor in mouseMove()), not an invitation to
    // inspect data in a box too small to hold it - the readout is a main-
    // scope-only feature.
    if (! promotable.isPromoted() || ! promotable.isHovering() || ! plotArea.contains (cursorPosition.toInt()))
        return;

    const auto hz = frequencyForX (cursorPosition.x);
    const auto frequencyText = hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + " kHz"
                                             : juce::String (juce::roundToInt (hz)) + " Hz";

    // Nearest display point to the cursor's x, the same index space
    // pointFrequency()/displayDbAt() already use.
    const auto proportion = juce::jlimit (0.0f, 1.0f,
                                          ((float) cursorPosition.x - (float) plotArea.getX()) / (float) plotArea.getWidth());
    const auto index = juce::jlimit (0, SpectrumEngine::numPoints - 1,
                                     juce::roundToInt (proportion * (float) (SpectrumEngine::numPoints - 1)));

    const auto x = xForFrequency (SpectrumEngine::pointFrequency (index));
    const auto mixDb = displayDbAt (curveDb, index);
    const auto mixY = yForDecibels (mixDb);
    const auto showsReference = hasReferenceCurve();
    const auto refDb = showsReference ? displayDbAt (referenceCurveDb, index) : 0.0f;

    juce::StringArray lines;
    juce::Array<juce::Colour> colours;

    lines.add (frequencyText);                                      colours.add (activePalette.slate100);
    lines.add ("MIX " + juce::String (mixDb, 1) + " dB");            colours.add (activePalette.dataPrimary);

    if (showsReference)
    {
        lines.add ("REF " + juce::String (refDb, 1) + " dB");
        colours.add (activePalette.dataReference);

        // Sign always shown, same convention as the old delta strip's own
        // readout - "+2.3" and "-2.3" read at a glance, "2.3" does not say
        // which way.
        const auto diff = mixDb - refDb;
        lines.add (juce::String (juce::CharPointer_UTF8 ("\xce\x94")) + " "
                       + (diff >= 0.0f ? "+" : "") + juce::String (diff, 1) + " dB");
        colours.add (activePalette.ember);
    }

    const auto font = fonts::readout (10.0f);
    const auto lineHeight = 14.0f;
    const auto width = 96.0f;
    const auto height = (float) lines.size() * lineHeight + 8.0f;

    // Crosshair, then the readout box offset to the right of the pointer so
    // it never sits under the thing being pointed at.
    g.setColour (activePalette.slate300.withAlpha (0.3f));
    g.drawLine (cursorPosition.x, (float) plotArea.getY(), cursorPosition.x, (float) plotArea.getBottom(), 1.0f);

    // A dot on each curve at this exact x, so the numbers in the box read as
    // pointing at something rather than floating free of the plot.
    constexpr float dotRadius = 3.0f;

    g.setColour (activePalette.dataPrimary);
    g.fillEllipse (x - dotRadius, mixY - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);

    if (showsReference)
    {
        const auto refY = yForDecibels (refDb);
        g.setColour (activePalette.dataReference);
        g.fillEllipse (x - dotRadius, refY - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);
    }

    auto box = juce::Rectangle<float> (cursorPosition.x + 10.0f, cursorPosition.y - height * 0.5f, width, height);
    box = box.constrainedWithin (plotArea.toFloat());

    g.setColour (juce::Colour::fromFloatRGBA (0.04f, 0.05f, 0.06f, 0.88f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (activePalette.grid);
    g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.0f);

    auto textArea = box.reduced (8.0f, 4.0f);

    for (int i = 0; i < lines.size(); ++i)
    {
        g.setColour (colours[i]);
        g.setFont (i == 0 ? font.boldened() : font);
        g.drawText (lines[i], textArea.removeFromTop (lineHeight), juce::Justification::centredLeft, false);
    }
}

void SpectrumView::paintGuideZones (juce::Graphics& g)
{
    // Zone boxes carry a fixed-width label regardless of how narrow their own
    // box has become - below the threshold that box is narrower than the
    // label, so all eight collapse into one another. The mock's own compact
    // mini-spectrum drops the zone overlay entirely rather than cram it in.
    if (! guidesEnabled || narrow)
        return;

    const auto selected = guideStore.getSelectedElementIndex();
    const auto& names = guideElementNames();
    const auto labelFont = fonts::controlLabel (9.0f);

    for (int i = 0; i < numGuideElements; ++i)
    {
        const auto on = i == selected;
        const auto area = guideZoneAreas[(size_t) i];

        g.setColour (on ? activePalette.dataPrimary.withAlpha (0.10f) : activePalette.graphite900.withAlpha (0.10f));
        g.fillRoundedRectangle (area, 2.0f);

        const float dashes[] { 4.0f, 3.0f };
        juce::Path outline;
        outline.addRoundedRectangle (area, 2.0f);
        juce::Path dashed;
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);

        g.setColour (on ? activePalette.dataPrimary.withAlpha (0.75f) : activePalette.slate300.withAlpha (0.32f));
        g.fillPath (dashed);

        g.setColour (on ? activePalette.dataPrimary.withAlpha (0.75f) : activePalette.slate300.withAlpha (0.6f));
        g.setFont (labelFont);
        g.drawText (names[(size_t) i],
                    juce::Rectangle<float> (area.getX() + 2.0f, area.getY() + 2.0f, 80.0f, 11.0f),
                    juce::Justification::topLeft, false);

        // While this zone is being dragged, a pill above it gives the exact
        // frequency and dB span - the box alone only shows the rough shape of
        // the move. Same "X - Y (middot) A to B dB" convention and dark
        // floating-box style as the cursor readout in paintCursorReadout().
        if (on && draggingZone)
        {
            const auto zone = guideStore.getSelectedZone();
            const auto formatHz = [] (float hz)
            {
                return hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + "k" : juce::String (hz, 1);
            };

            const auto text = formatHz (zone.loHz) + " "
                             + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + " "
                             + formatHz (zone.hiHz) + " "
                             + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " "
                             + juce::String (juce::roundToInt (zone.loDb)) + " to "
                             + juce::String (juce::roundToInt (zone.hiDb)) + " dB";

            const auto font = fonts::readout (10.0f);
            const auto pillWidth = juce::jmax (80.0f, juce::GlyphArrangement::getStringWidth (font, text) + 16.0f);
            const auto pill = juce::Rectangle<float> (pillWidth, 18.0f)
                                   .withCentre ({ area.getCentreX(), area.getY() - 14.0f })
                                   .constrainedWithin (plotArea.toFloat());

            g.setColour (juce::Colour::fromFloatRGBA (0.04f, 0.05f, 0.06f, 0.88f));
            g.fillRoundedRectangle (pill, 3.0f);
            g.setColour (activePalette.grid);
            g.drawRoundedRectangle (pill.reduced (0.5f), 3.0f, 1.0f);

            g.setColour (activePalette.slate100);
            g.setFont (font);
            g.drawText (text, pill, juce::Justification::centred, false);
        }
    }
}

void SpectrumView::paintScopeWell (juce::Graphics& g)
{
    materials::drawWell (g, wellArea.toFloat(), activePalette);

    // Subtle radial vignette, layered on top of drawWell's linear fill and
    // underneath the grid/curves - softly darkens the corners.
    {
        const auto bounds = wellArea.toFloat();
        const auto centreX = bounds.getCentreX();
        const auto centreY = bounds.getCentreY();
        juce::ColourGradient vignette (activePalette.graphite900.withAlpha (0.0f), centreX, centreY,
                                        activePalette.graphite900.withAlpha (0.3f),
                                        bounds.getRight(), bounds.getBottom(), true);
        g.setGradientFill (vignette);
        g.fillRect (bounds);
    }

    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (wellArea.reduced (1));

    const auto labelFont = fonts::readout (8.0f);

    // Frequency grid, log-spaced, labelled along the bottom.
    for (const auto& line : frequencyGrid)
    {
        const auto x = xForFrequency (line.hz);

        g.setColour (line.major ? activePalette.gridMajor : activePalette.grid);
        g.fillRect (x, (float) plotArea.getY(), 1.0f, (float) plotArea.getHeight());

        g.setColour (activePalette.slate300);
        g.setFont (labelFont);
        g.drawText (line.label,
                    juce::Rectangle<float> (x + 3.0f, (float) plotArea.getBottom() - 12.0f, 34.0f, 10.0f),
                    juce::Justification::centredLeft, false);
    }

    // Amplitude grid every 10 dB, 0 dB in the major colour.
    for (float db = displayCeilingDb; db >= -displayRangeDb; db -= 10.0f)
    {
        const auto y = yForDecibels (db);

        g.setColour (db >= displayCeilingDb ? activePalette.gridMajor : activePalette.grid);
        g.fillRect ((float) plotArea.getX(), y, (float) plotArea.getWidth(), 1.0f);

        g.setColour (activePalette.slate300);
        g.setFont (labelFont);
        // The bottom gridline sits on the plot's own edge, so its label has to
        // move up rather than hang below it - at the default window size the
        // last one ("-90") was being clipped in half by the well.
        const auto labelY = juce::jmin (y + 1.0f, (float) plotArea.getBottom() - 11.0f);

        g.drawText (juce::String ((int) db),
                    juce::Rectangle<float> ((float) plotArea.getRight() - 30.0f, labelY, 26.0f, 10.0f),
                    juce::Justification::centredRight, false);
    }

    // Guide zones sit under every curve (mock's own z-order) - they're a
    // backdrop to judge the curves against, not something that should ever
    // obscure them.
    paintGuideZones (g);

    // The reference goes down first so the mix always reads on top of it — the
    // mix is the thing being judged, and it must never be the curve that gets
    // hidden.
    if (! referenceStroke.isEmpty())
    {
        g.setColour (activePalette.dataReference.withAlpha (0.12f));
        g.fillPath (referenceFill);

        g.setColour (activePalette.dataReference);
        g.strokePath (referenceStroke, juce::PathStrokeType (1.5f, juce::PathStrokeType::mitered,
                                                             juce::PathStrokeType::rounded));
    }

    if (! targetStroke.isEmpty())
    {
        const float dashes[] { 7.0f, 5.0f };
        juce::Path dashed;
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, targetStroke, dashes, 2);

        g.setColour (activePalette.dataTertiary.withAlpha (0.8f));
        g.fillPath (dashed);
    }

    // The curve: your mix, in copper (design §6, "Analyze").
    g.setColour (activePalette.dataPrimary.withAlpha (0.15f));
    g.fillPath (curveFill);

    g.setColour (activePalette.dataPrimary);
    g.strokePath (curveStroke, juce::PathStrokeType (1.5f, juce::PathStrokeType::mitered,
                                                     juce::PathStrokeType::rounded));

    // Band-focus spotlight (ticket "Band isolation" follow-up): while a band
    // is soloed, everything outside its frequency span dims under a soft
    // gradient, so the soloed band reads as a bright well against a muted
    // backdrop - drawn over the curves, not under them, so they're still
    // faintly visible through the dim rather than hidden by it.
    paintBandFocusOverlay (g);

    // The draggable target line: one flat dB level, drawn over the curves so
    // the handle is always reachable regardless of what's under it.
    {
        const auto y = yForTargetLine (targetLineDb);
        const float dashes[] { 7.0f, 5.0f };
        juce::Path line;
        line.startNewSubPath ((float) plotArea.getX(), y);
        line.lineTo ((float) plotArea.getRight(), y);

        juce::Path dashed;
        juce::PathStrokeType (2.0f).createDashedStroke (dashed, line, dashes, 2);

        g.setColour (activePalette.ember);
        g.fillPath (dashed);

        materials::drawButton (g, targetHandleArea, activePalette, true, false, false, radius::control);
        materials::drawIlluminatedText (g, juce::String (juce::roundToInt (targetLineDb)) + " dB",
                                        targetHandleArea, fonts::readout (10.0f),
                                        activePalette.graphite900, juce::Justification::centred);
    }

    paintLegend (g);
    paintCursorReadout (g);
}

void SpectrumView::paintBandFocusOverlay (juce::Graphics& g)
{
    const auto solo = bandIsolation.getSoloedBand();
    if (solo < 0)
        return;

    const auto range = bandIsolation.getRange (solo);
    const auto loX = xForFrequency (range.loHz);
    const auto hiX = xForFrequency (range.hiHz);

    const auto top = (float) plotArea.getY();
    const auto bottom = (float) plotArea.getBottom();
    const auto left = (float) plotArea.getX();
    const auto right = (float) plotArea.getRight();

    // Dim colour: the well's own deepest tone (materials::drawWell's own
    // background), just raised in alpha - keeps the spotlight effect inside
    // the existing dark palette rather than introducing a new colour.
    const auto dim = activePalette.graphite900;
    const auto transparent = dim.withAlpha (0.0f);
    const auto full = dim.withAlpha (0.72f);

    // Feather width: the soft transition zone at the well of the focused
    // band, matching the reference image's blurred edge rather than a hard
    // cutoff. Scaled off the plot width so it reads consistently across
    // window sizes.
    const auto feather = juce::jlimit (12.0f, 60.0f, (float) plotArea.getWidth() * 0.05f);

    // Left dim: solid dim colour out to the feather zone, then a gradient
    // fading to transparent as it approaches the soloed band's low edge.
    if (loX > left)
    {
        const auto fadeStart = juce::jmax (left, loX - feather);

        if (fadeStart > left)
        {
            g.setColour (full);
            g.fillRect (juce::Rectangle<float> (left, top, fadeStart - left, bottom - top));
        }

        juce::ColourGradient gradient (full, fadeStart, top, transparent, loX, top, false);
        g.setGradientFill (gradient);
        g.fillRect (juce::Rectangle<float> (fadeStart, top, loX - fadeStart, bottom - top));
    }

    // Right dim: mirror of the left side.
    if (hiX < right)
    {
        const auto fadeEnd = juce::jmin (right, hiX + feather);

        juce::ColourGradient gradient (transparent, hiX, top, full, fadeEnd, top, false);
        g.setGradientFill (gradient);
        g.fillRect (juce::Rectangle<float> (hiX, top, fadeEnd - hiX, bottom - top));

        if (fadeEnd < right)
        {
            g.setColour (full);
            g.fillRect (juce::Rectangle<float> (fadeEnd, top, right - fadeEnd, bottom - top));
        }
    }
}

void SpectrumView::paintPlacementBar (juce::Graphics& g)
{
    if (placementBarArea.isEmpty())
        return;

    materials::drawWell (g, placementBarArea.toFloat(), activePalette);

    // Tight: clear the reference drawer's collapsed handle, which overlays this
    // panel's bottom-left corner - the same offset layOutPlacementBar() uses.
    auto row = placementBarArea.toFloat().reduced (10.0f, 0.0f).withTrimmedLeft (tightToolbar ? 42.0f : 0.0f);

    // 84, not 66: "PLACEMENT" is nine uppercase characters at 0.18em tracking
    // and it was being clipped to "PLACEME". Keep this in step with the
    // withTrimmedLeft() in layOutPlacementBar(), which starts the controls
    // after it.
    materials::drawEngravedText (g, "PLACEMENT", row.removeFromLeft (84.0f),
                                 fonts::sectionHeader (9.0f), activePalette.slate300,
                                 juce::Justification::centredLeft);

    materials::drawEngravedText (g, guideElementNames()[(size_t) guideStore.getSelectedElementIndex()],
                                 elementLabelArea.toFloat(), fonts::readout (11.0f), activePalette.copper,
                                 juce::Justification::centred);
}

void SpectrumView::paint (juce::Graphics& g)
{
    // paint() runs on the GL thread once openGLContext is attached; this lock
    // is what stops it reading curveDb/curveStroke/... mid-write from the
    // message-thread setters above.
    const juce::ScopedLock sl (stateLock);

    // Bypassed: desaturated and dimmed exactly as the mock's workspace filter
    // does (html bypassFilter, saturate(.12) brightness(.72)) - computed once
    // per paint rather than per draw call.
    activePalette = promotable.isBypassed() ? palette.bypassedDim() : palette;

    materials::drawPanel (g, getLocalBounds().toFloat(), activePalette);

    paintToolbar (g);
    paintScopeWell (g);
    paintPlacementBar (g);

    // Demoted-to-mini click affordance: the pointing-hand cursor (see
    // mouseMove()) plus this hover overlay, together - shown only while
    // hovering so the mini slot isn't permanently dimmed.
    promotable.paintAffordance (g, getLocalBounds(), activePalette.slate100);
}

//==============================================================================
void SpectrumView::layOutWells()
{
    auto content = getLocalBounds().reduced (12, 10);

    // paintToolbar() only draws something in this strip when narrow (the
    // "SPECTRUM" caption) or when this is the promoted main scope (the full
    // SLOPE/dB-oct/AVG-INST/CAPTURE row) - a demoted mini slot that isn't
    // narrow (e.g. the default-size lower-row waveform/stereo slot, ~570 px
    // wide) paints nothing there, so reserving the row just left a blank
    // strip and starved the well of that height.
    if (narrow || promotable.isPromoted())
    {
        toolbarArea = content.removeFromTop (26);
        content.removeFromTop (8);
    }
    else
    {
        toolbarArea = {};
    }

    // PLACEMENT needs room for the element stepper, genre combo and SAVE
    // GUIDE SET (~600 px) that a narrow/compact width cannot offer - the mock
    // drops this bar from its own compact panel entirely, so the space goes
    // back to the well instead of clipping the row's text.
    if (narrow || ! promotable.isPromoted())
    {
        placementBarArea = {};
    }
    else
    {
        placementBarArea = content.removeFromBottom (30);
        content.removeFromBottom (6);
    }

    // The mix-vs-reference comparison now lives in the hover readout
    // (paintCursorReadout()), not a separate strip, so the well gets the
    // strip's old share of the panel back rather than leaving it blank.
    wellArea = content;

    // The plot inset keeps the curve off the well's glass edge; the labels
    // overlay the plot rather than stealing a gutter from it, as in the mock.
    plotArea = wellArea.reduced (6, 8);

    // The target-line handle sits at the well's right edge, vertically
    // centred on the line itself (mock's own layout).
    constexpr float handleWidth = 52.0f, handleHeight = 18.0f;
    targetHandleArea = juce::Rectangle<float> ((float) plotArea.getRight() - handleWidth,
                                               yForTargetLine (targetLineDb) - handleHeight * 0.5f,
                                               handleWidth, handleHeight);

    refreshGuideZoneAreas();

    // Expand button: inside the well's own frame, top-right, clear of the
    // toolbar row above it and the target handle at the plot's right edge.
    promotable.layOutButton (wellArea);
}

void SpectrumView::refreshGuideZoneAreas()
{
    for (int i = 0; i < numGuideElements; ++i)
        guideZoneAreas[(size_t) i] = guideZoneBounds (guideStore.getSelectedSet().zones[(size_t) i]);
}

void SpectrumView::layOutPlacementBar()
{
    const auto showPlacementControls = ! narrow && promotable.isPromoted();

    prevElementButton.setVisible (showPlacementControls);
    nextElementButton.setVisible (showPlacementControls);
    genreCombo.setVisible (showPlacementControls);
    guidesButton.setVisible (showPlacementControls);
    saveGuideSetButton.setVisible (showPlacementControls);

    if (! showPlacementControls)
        return;

    // Same tightening as the toolbar above it, and for the same reason: at the
    // lower pane's width the wide cells ran the SAVE SET button over GUIDES.
    saveGuideSetButton.setButtonText (tightToolbar ? juce::String() : juce::String ("SAVE SET"));

    // "PLACEMENT" caption drawn by paintPlacementBar
    // Tight: the whole bar shifts right by the reference drawer's collapsed
    // handle, which overlays this panel's bottom-left corner whenever the
    // spectrum is the lower pane's left slot. 84 of the remainder is the
    // "PLACEMENT" caption paintPlacementBar draws (see the width fixed there).
    auto row = placementBarArea.withTrimmedLeft (tightToolbar ? 52 + 88 : 94);

    prevElementButton.setBounds (row.removeFromLeft (22).reduced (0, 4));
    row.removeFromLeft (4);
    elementLabelArea = row.removeFromLeft (tightToolbar ? 84 : 110).reduced (0, 4);
    row.removeFromLeft (4);
    nextElementButton.setBounds (row.removeFromLeft (22).reduced (0, 4));
    row.removeFromLeft (tightToolbar ? 8 : 10);

    genreCombo.setBounds (row.removeFromLeft (tightToolbar ? 110 : 140).reduced (0, 4));
    row.removeFromLeft (tightToolbar ? 8 : 10);

    guidesButton.setBounds (row.removeFromLeft (tightToolbar ? 62 : 60).reduced (0, 4));

    saveGuideSetButton.setBounds (row.removeFromRight (tightToolbar ? 30 : 120).reduced (0, 4));
}

void SpectrumView::resized()
{
    // Below this the toolbar's fixed-width controls (SLOPE selector, dB/oct
    // caption, AVG/INST, CAPTURE CURVE ~810 px end to end) and the PLACEMENT
    // bar's element/genre controls no longer fit - the mock's own compact
    // breakpoint drops exactly this set and keeps only the section label and
    // FREEZE (html "COMPACT VERTICAL VIEW" mini-spectrum panel). Rather than
    // let them overflow and hard-clip against the component edge, they are
    // hidden below the threshold instead of drawn illegibly.
    narrow = getWidth() < narrowThresholdPx;
    tightToolbar = ! narrow && getWidth() < wideThresholdPx;

    captureButton.setButtonText (tightToolbar ? juce::String() : juce::String ("CAPTURE"));

    layOutWells();

    for (auto* button : { &slopeButtons[0], &slopeButtons[1], &slopeButtons[2], &slopeButtons[3], &slopeButtons[4],
                          &avgButton, &instButton, &captureButton })
        button->setVisible (! narrow && promotable.isPromoted());

    if (narrow)
    {
        // Only FREEZE, right-aligned in what is left of the toolbar - the
        // mock's compact panel keeps just this beside "SPECTRUM". The
        // mix-vs-reference comparison the Δ button used to gate now lives in
        // the hover readout, always on, so there is nothing left to toggle
        // here.
        //
        // But only while this is still the promoted main view - a narrow
        // *main* panel (user shrank the window) keeps FREEZE, while a
        // demoted mini slot (narrow because it's small by design) drops it
        // too, per the mock's compact mini-spectrum panel.
        if (promotable.isPromoted())
        {
            freezeButton.setVisible (true);
            auto buttons = toolbarArea.withTrimmedLeft (72);
            freezeButton.setBounds (buttons.removeFromLeft (buttons.getHeight()).reduced (1, 2));
        }
        else
        {
            freezeButton.setVisible (false);
        }
    }
    else
    {
        // Three groups with real gaps between them, the same grammar the
        // header row uses: what slope you are reading at, how the curve is
        // averaged, and what you do with the curve once you have it.
        //
        //   [ slope x5 ] dB/oct  [ AVG INST ] .. [ ❄ ] .. [ 📷 CAPTURE ]
        //
        // FREEZE used to sit inside the AVG/INST gap at 8 px, which read as if
        // it were a third averaging mode rather than a hold.
        const auto groupGap = tightToolbar ? 8 : 14;
        constexpr int itemGap = 3;

        // Right-aligned as a group, so the SPECTRUM label at the far left
        // (paintToolbar) has the row to itself instead of butting up against
        // SLOPE.
        const auto slopeLabelWidth = tightToolbar ? 42 : 46;
        const auto slopeButtonsWidth = 5 * (tightToolbar ? 41 : 52) + 4 * itemGap;
        const auto dbOctWidth = tightToolbar ? 38 : 52;
        const auto avgInstWidth = 44 + itemGap + 44;
        const auto freezeWidth = toolbarArea.getHeight();
        const auto captureWidth = tightToolbar ? toolbarArea.getHeight() : 112;
        const auto clusterWidth = slopeLabelWidth + slopeButtonsWidth + dbOctWidth + avgInstWidth
                                 + groupGap + freezeWidth + groupGap + captureWidth;

        auto cluster = toolbarArea.removeFromRight (clusterWidth);
        slopeLabelArea = cluster.removeFromLeft (slopeLabelWidth);
        auto buttons = cluster;

        for (auto& button : slopeButtons)
        {
            button.setBounds (buttons.removeFromLeft (tightToolbar ? 41 : 52).reduced (1, 2));
            buttons.removeFromLeft (itemGap);
        }

        // The "dB/oct" caption drawn by paintToolbar
        buttons.removeFromLeft (tightToolbar ? 38 : 52);

        avgButton.setBounds (buttons.removeFromLeft (44).reduced (1, 2));
        buttons.removeFromLeft (itemGap);
        instButton.setBounds (buttons.removeFromLeft (44).reduced (1, 2));
        buttons.removeFromLeft (groupGap);

        // Square: the snowflake replaced the word, so the 66 px box would
        // have been a small glyph floating in a wide button.
        freezeButton.setVisible (promotable.isPromoted());
        freezeButton.setBounds (buttons.removeFromLeft (buttons.getHeight()).reduced (1, 2));
        buttons.removeFromLeft (groupGap);

        captureButton.setBounds (buttons.removeFromLeft (tightToolbar ? buttons.getHeight() : 112)
                                        .reduced (1, 2));   // camera glyph + "CAPTURE"
    }

    captureButton.setEnabled (hasReferenceCurve());

    layOutPlacementBar();

    rebuildPaths();
}

//==============================================================================
void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    // Demoted to a mini slot, a click promotes this view instead of starting
    // any of the drags below - early return before any of that logic so the
    // two states never both fire.
    if (! promotable.isPromoted())
    {
        if (promotable.onRequestPromote != nullptr)
            promotable.onRequestPromote();

        return;
    }

    if (isOverTargetHandle (e.position))
    {
        draggingTargetLine = true;
        undoManager.beginNewTransaction ("Move target line");
        return;
    }

    if (isOverSelectedZone (e.position))
    {
        draggingZone = true;
        zoneDragStartMouse = e.position;
        zoneDragStartZone = guideStore.getSelectedZone();
        undoManager.beginNewTransaction ("Move guide zone");
    }
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTargetLine)
    {
        const auto proportion = juce::jlimit (0.0f, 1.0f,
                                              ((float) e.position.y - (float) plotArea.getY()) / (float) plotArea.getHeight());
        const auto db = displayCeilingDb - proportion * displayRangeDb;

        // Coalesced into the one transaction mouseDown opened, the same
        // gesture-drag-is-one-undo-step convention LoopRegions uses.
        undoManager.perform (new SetTargetLineAction (*this, targetLineDb, db));

        targetHandleArea = targetHandleArea.withY (yForTargetLine (targetLineDb) - targetHandleArea.getHeight() * 0.5f);
        return;
    }

    if (draggingZone)
    {
        // A drag translates the zone rather than resizing it (ticket:
        // "Drag a zone to reposition it") - the same frequency span and dB
        // span, shifted by however far the pointer moved since mouseDown.
        // Frequency is log-mapped, so the shift is applied in log space and
        // exponentiated back, keeping the zone's width in octaves constant.
        // Three decades span the plot's full width (xForFrequency()'s own
        // mapping), so a fraction of that width is that many decades of shift.
        const auto logHzShift = (e.position.x - zoneDragStartMouse.x) / (float) plotArea.getWidth() * 3.0f;
        const auto dbShift = -(e.position.y - zoneDragStartMouse.y) / (float) plotArea.getHeight() * displayRangeDb;

        GuideZone moved = zoneDragStartZone;
        moved.loHz = juce::jlimit (SpectrumEngine::minHz, SpectrumEngine::maxHz,
                                   zoneDragStartZone.loHz * std::pow (10.0f, logHzShift));
        moved.hiHz = juce::jlimit (SpectrumEngine::minHz, SpectrumEngine::maxHz,
                                   zoneDragStartZone.hiHz * std::pow (10.0f, logHzShift));
        moved.loDb = juce::jlimit (-displayRangeDb, displayCeilingDb, zoneDragStartZone.loDb + dbShift);
        moved.hiDb = juce::jlimit (-displayRangeDb, displayCeilingDb, zoneDragStartZone.hiDb + dbShift);

        // Coalesced into the one transaction mouseDown opened, the same
        // gesture-drag-is-one-undo-step convention the target line uses.
        undoManager.perform (new SetGuideZoneAction (*this, guideStore.getSelectedZone(), moved));
    }
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    draggingTargetLine = false;
    draggingZone = false;
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    promotable.setHovering (true);
    cursorPosition = e.position;

    // Demoted: a plain pointing hand says "clickable to promote" - no data
    // readout, no target-handle drag to hint at, so no other cursor makes
    // sense here. Main scope keeps its existing crosshair/drag affordances.
    if (! promotable.isPromoted())
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    else
        setMouseCursor (isOverTargetHandle (e.position) ? juce::MouseCursor::UpDownResizeCursor
                                                        : juce::MouseCursor::NormalCursor);
    repaint (plotArea);
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    promotable.setHovering (false);
    repaint (plotArea);
}

} // namespace omix
