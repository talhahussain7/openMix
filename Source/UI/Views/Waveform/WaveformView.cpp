#include "WaveformView.h"

#include "Fonts.h"
#include "Materials.h"
#include "ReducedMotion.h"
#include "SpectrumEngine.h"

namespace omix
{

namespace
{
    juce::String u8 (const char* literal) { return juce::String (juce::CharPointer_UTF8 (literal)); }
}

WaveformView::WaveformView (const Palette& p) : livePalette (p), palette (p)
{
    promotable.onBypassedChanged = [this]
    {
        palette = promotable.isBypassed() ? livePalette.bypassedDim() : livePalette;
        repaint();
    };

    promotable.onPromotedChanged = [this] { repaint(); };

    for (const auto tb : WaveformEngine::allTimeBases)
        timeBaseCombo.addItem (labelFor (tb), 1 + (int) tb);

    timeBaseCombo.setSelectedId (1 + (int) timeBase, juce::dontSendNotification);
    timeBaseCombo.getProperties().set ("cornerRadius", 3.0);

    timeBaseCombo.onChange = [this]
    {
        const auto selected = static_cast<WaveformEngine::TimeBase> (timeBaseCombo.getSelectedId() - 1);

        if (selected == timeBase)
            return;

        timeBase = selected;

        // Envelope mode's persistence trail is meaningless — the window
        // itself already spans bars of history — so drop whatever fast-mode
        // trail is mid-decay the moment the user switches into it.
        if (WaveformEngine::isEnvelopeMode (timeBase))
            trail.clear();

        if (onTimeBaseChanged != nullptr)
            onTimeBaseChanged (timeBase);

        repaint();
    };

    addAndMakeVisible (timeBaseCombo);

    promotable.attachTo (*this);
}

//==============================================================================
juce::String WaveformView::labelFor (WaveformEngine::TimeBase tb)
{
    switch (tb)
    {
        case WaveformEngine::TimeBase::fast:  return "20 ms";
        case WaveformEngine::TimeBase::bars2: return "2 BARS";
        case WaveformEngine::TimeBase::bars4: return "4 BARS";
        case WaveformEngine::TimeBase::bars8: return "8 BARS";
    }

    return {};
}

void WaveformView::setTimeBase (WaveformEngine::TimeBase tb, juce::NotificationType)
{
    // Always dontSendNotification: this is the view being told the current
    // selection (e.g. to seed it at startup), not a user gesture — it must
    // not re-fire onTimeBaseChanged back out at whoever just called this.
    timeBase = tb;
    timeBaseCombo.setSelectedId (1 + (int) tb, juce::dontSendNotification);
}

//==============================================================================
juce::Path WaveformView::buildTrace (const WaveformEngine::Trace& trace) const
{
    juce::Path path;

    if (plotArea.isEmpty())
        return path;

    const auto left   = (float) plotArea.getX();
    const auto width  = (float) plotArea.getWidth();
    const auto centre = (float) plotArea.getCentreY();
    const auto halfHeight = (float) plotArea.getHeight() * 0.5f;

    const auto xFor = [&] (int column)
    {
        return left + width * (float) column / (float) (WaveformEngine::numColumns - 1);
    };

    const auto yFor = [&] (float sample)
    {
        return centre - juce::jlimit (-1.0f, 1.0f, sample) * halfHeight;
    };

    // One closed outline — maxima left to right, minima back again. A path per
    // column would be 384 subpaths to stroke on every trail layer; this is one.
    path.preallocateSpace (WaveformEngine::numColumns * 6);
    path.startNewSubPath (xFor (0), yFor (trace.maxima[0]));

    for (int column = 1; column < WaveformEngine::numColumns; ++column)
        path.lineTo (xFor (column), yFor (trace.maxima[(size_t) column]));

    for (int column = WaveformEngine::numColumns - 1; column >= 0; --column)
        path.lineTo (xFor (column), yFor (trace.minima[(size_t) column]));

    path.closeSubPath();
    return path;
}

float WaveformView::amplitudeToDb (float amplitude) noexcept
{
    return juce::jmax (SpectrumEngine::floorDb, 20.0f * std::log10 (juce::jmax (std::abs (amplitude), 1.0e-6f)));
}

void WaveformView::setSnapshot (const AnalysisEngine::Snapshot& snapshot)
{
    const auto now = juce::Time::getMillisecondCounterHiRes();

    current = buildTrace (snapshot.waveform);
    triggered = snapshot.waveform.triggered;
    snapshotTrace = snapshot.waveform;

    referenceValid = snapshot.referenceValid;
    referenceCurrent = hasReferenceTrace() ? buildTrace (snapshot.referenceWaveform) : juce::Path();
    referenceSnapshotTrace = snapshot.referenceWaveform;

    // Persistence is motion: with animation switched off the scope shows the
    // live trace and nothing else (spec §5). It is also only meaningful in
    // the fast/triggered regime — the envelope mode's window already spans
    // bars of history, so a decaying trail behind it would just repeat what
    // the current trace already shows.
    if (! reducedMotionRequested() && ! WaveformEngine::isEnvelopeMode (timeBase))
    {
        if (now - lastTrailTimeMs >= trailIntervalMs)
        {
            trail.push_back ({ current, now });
            lastTrailTimeMs = now;
        }

        while (! trail.empty()
                && (now - trail.front().timeMs > persistenceMs || trail.size() > maxTrailPaths))
            trail.pop_front();
    }
    else if (! trail.empty())
    {
        trail.clear();
    }

    repaint();
}

void WaveformView::setLinkEnabled (bool shouldLink)
{
    if (linkEnabled == shouldLink)
        return;

    linkEnabled = shouldLink;
    repaint();
}

//==============================================================================
void WaveformView::paint (juce::Graphics& g)
{
    materials::drawPanel (g, getLocalBounds().toFloat(), palette);

    {
        materials::drawEngravedText (g, "OSCILLOSCOPE", titleArea.toFloat(),
                                     fonts::sectionHeader (10.0f), palette.slate300,
                                     juce::Justification::centredLeft);

        // TRIG/FREE lock indicator only - the time-base name itself now lives
        // natively in timeBaseCombo's own text, not duplicated here. Envelope
        // mode never locks to a crossing, so it shows nothing.
        if (! WaveformEngine::isEnvelopeMode (timeBase))
        {
            materials::drawIlluminatedText (g, triggered ? "TRIG" : "FREE", readoutArea.toFloat(),
                                            fonts::readout (9.0f),
                                            triggered ? palette.copper : palette.slate300,
                                            juce::Justification::centredRight);
        }
    }

    materials::drawWell (g, wellArea.toFloat(), palette);

    // Subtle radial vignette, layered on top of drawWell's linear fill and
    // underneath the grid/traces - softly darkens the corners.
    {
        const auto bounds = wellArea.toFloat();
        const auto centreX = bounds.getCentreX();
        const auto centreY = bounds.getCentreY();
        juce::ColourGradient vignette (palette.graphite900.withAlpha (0.0f), centreX, centreY,
                                        palette.graphite900.withAlpha (0.3f),
                                        bounds.getRight(), bounds.getBottom(), true);
        g.setGradientFill (vignette);
        g.fillRect (bounds);
    }

    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (wellArea.reduced (1));

    // dB-calibrated background grid, drawn first so the trail/traces sit on
    // top of it - styling matches SpectrumView::paintScopeWell()'s amplitude
    // grid (gridMajor/grid lines, slate300 readout labels).
    {
        const auto centre = (float) plotArea.getCentreY();
        const auto halfHeight = (float) plotArea.getHeight() * 0.5f;
        const auto labelFont = fonts::readout (9.5f);

        const float steps[] = { -6.0f, -12.0f };

        // Just two representative gridlines between the 0 dB edge and the
        // centre "∞" line, so they're placed at fixed, evenly-spaced
        // fractions of halfHeight rather than derived from
        // SpectrumEngine::floorDb (that formula is for stepping through the
        // *full* floor range, e.g. -90 dB, and plugging -6/-12 into it lands
        // both lines within ~13% of the edge - cramped together with a big
        // empty gap toward centre). Three equal gaps per half: edge -> -6 ->
        // -12 -> centre, i.e. 2/3 and 1/3 of the way in from the edge.
        const float proportions[] = { 2.0f / 3.0f, 1.0f / 3.0f };

        // 0 dB (full scale) at top and bottom edges, silence ("∞") at centre -
        // gridlines mirrored above/below at fixed dB steps in between.
        g.setColour (palette.gridMajor);
        g.fillRect ((float) plotArea.getX(), centre - halfHeight, (float) plotArea.getWidth(), 1.0f);
        g.fillRect ((float) plotArea.getX(), centre + halfHeight - 1.0f, (float) plotArea.getWidth(), 1.0f);

        for (int i = 0; i < 2; ++i)
        {
            const auto db = steps[i];
            const auto proportion = proportions[i];
            const auto y = centre - proportion * halfHeight;
            const auto yMirrored = centre + proportion * halfHeight;

            g.setColour (palette.grid);
            g.fillRect ((float) plotArea.getX(), y, (float) plotArea.getWidth(), 1.0f);
            g.fillRect ((float) plotArea.getX(), yMirrored, (float) plotArea.getWidth(), 1.0f);

            g.setColour (palette.slate300);
            g.setFont (labelFont);
            g.drawText (juce::String ((int) db),
                        juce::Rectangle<float> ((float) plotArea.getRight() - 32.0f, y - 10.0f, 30.0f, 10.0f),
                        juce::Justification::centredRight, false);
        }

        // The infinity glyph renders visually smaller than digits at the same
        // point size, so it gets its own, larger font rather than sharing
        // labelFont with the "-6"/"-12" numeric labels above.
        g.setColour (palette.slate300);
        g.setFont (fonts::readout (13.0f));
        g.drawText (u8 ("\xe2\x88\x9e"),   // "∞" — silence, at the centre line
                    juce::Rectangle<float> ((float) plotArea.getRight() - 34.0f, centre - 7.0f, 32.0f, 14.0f),
                    juce::Justification::centredRight, false);
    }

    // Bars-mode x-axis: static bar-fraction labels at fixed proportions of
    // the plot width. Not shown in fast/20ms mode, where a bar fraction
    // wouldn't mean anything.
    if (WaveformEngine::isEnvelopeMode (timeBase))
    {
        static const char * const fractionLabels[] = { "0", "1/4", "1/2", "3/4", "1" };
        constexpr float proportions[] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };

        g.setColour (palette.slate300);
        g.setFont (fonts::readout (9.5f));

        for (int i = 0; i < 5; ++i)
        {
            const auto x = (float) plotArea.getX() + proportions[i] * (float) plotArea.getWidth();
            g.drawText (fractionLabels[i],
                        juce::Rectangle<float> (x - 15.0f, (float) plotArea.getBottom() - 11.0f, 30.0f, 10.0f),
                        juce::Justification::centred, false);
        }
    }

    // Trigger line: a dashed slate hairline at the zero crossing the trace is
    // aligned to (design §6). Envelope mode never locks to a crossing, so
    // the hairline would be pointing at nothing — only drawn in fast mode.
    if (! WaveformEngine::isEnvelopeMode (timeBase))
    {
        const auto y = (float) plotArea.getCentreY();
        const float dash[] { 4.0f, 4.0f };

        g.setColour (palette.slate300.withAlpha (0.5f));
        g.drawDashedLine ({ (float) plotArea.getX(), y, (float) plotArea.getRight(), y }, dash, 2, 1.0f);
    }

    // Phosphor: oldest traces first, decaying through copper-deep to nothing.
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();

        for (const auto& aged : trail)
        {
            const auto life = 1.0f - juce::jlimit (0.0f, 1.0f,
                                                   (float) ((now - aged.timeMs) / persistenceMs));

            g.setColour (palette.copperDeep.interpolatedWith (palette.dataPrimary, life)
                                           .withAlpha (life * life * 0.5f));
            g.strokePath (aged.path, juce::PathStrokeType (1.0f));
        }
    }

    // The reference goes down first so the mix always reads on top of it -
    // same z-order convention as SpectrumView's reference curve and
    // StereoView's reference cloud.
    if (! referenceCurrent.isEmpty())
    {
        g.setColour (palette.dataReference.withAlpha (0.15f));
        g.fillPath (referenceCurrent);

        g.setColour (palette.dataReference);
        g.strokePath (referenceCurrent, juce::PathStrokeType (1.2f, juce::PathStrokeType::mitered,
                                                               juce::PathStrokeType::rounded));
    }

    // The live trace on top, filled so a loud passage reads as a solid band
    // the way the mock draws it.
    g.setColour (palette.dataPrimary.withAlpha (0.18f));
    g.fillPath (current);

    g.setColour (palette.dataPrimary);
    g.strokePath (current, juce::PathStrokeType (1.4f, juce::PathStrokeType::mitered,
                                                 juce::PathStrokeType::rounded));

    paintCursorReadout (g);

    // Demoted-to-mini click affordance: the pointing-hand cursor (see
    // mouseMove()/mouseEnter()) plus this hover overlay, together - shown
    // only while hovering so the mini slot isn't permanently dimmed.
    promotable.paintAffordance (g, getLocalBounds(), palette.slate100);
}

/** Point-in-time dB readout at the hovered column, modeled on
    SpectrumView::paintCursorReadout() - mix value, reference value (if
    linked), and their delta, with a dot on each curve. */
void WaveformView::paintCursorReadout (juce::Graphics& g)
{
    // Demoted to a mini slot, hovering is a plain "this is clickable" cue
    // (see the pointing-hand cursor in mouseMove()/mouseEnter()), not an
    // invitation to inspect data in a box too small to hold it - the
    // readout is a main-scope-only feature.
    if (! promotable.isPromoted() || ! promotable.isHovering() || ! plotArea.contains (cursorPosition.toInt()) || plotArea.isEmpty())
        return;

    const auto proportion = juce::jlimit (0.0f, 1.0f,
                                          (cursorPosition.x - (float) plotArea.getX()) / (float) plotArea.getWidth());
    const auto column = juce::jlimit (0, WaveformEngine::numColumns - 1,
                                      juce::roundToInt (proportion * (float) (WaveformEngine::numColumns - 1)));

    const auto centre = (float) plotArea.getCentreY();
    const auto halfHeight = (float) plotArea.getHeight() * 0.5f;
    const auto x = (float) plotArea.getX() + (float) plotArea.getWidth() * (float) column / (float) (WaveformEngine::numColumns - 1);

    const auto mixAmplitude = snapshotTrace.maxima[(size_t) column];
    const auto mixDb = amplitudeToDb (mixAmplitude);
    const auto mixY = centre - juce::jlimit (-1.0f, 1.0f, mixAmplitude) * halfHeight;

    const auto showsReference = hasReferenceTrace();
    const auto refAmplitude = showsReference ? referenceSnapshotTrace.maxima[(size_t) column] : 0.0f;
    const auto refDb = showsReference ? amplitudeToDb (refAmplitude) : 0.0f;

    juce::StringArray lines;
    juce::Array<juce::Colour> colours;

    lines.add ("MIX " + juce::String (mixDb, 1) + " dB");   colours.add (palette.dataPrimary);

    if (showsReference)
    {
        lines.add ("REF " + juce::String (refDb, 1) + " dB");
        colours.add (palette.dataReference);

        const auto diff = mixDb - refDb;
        lines.add (juce::String (juce::CharPointer_UTF8 ("\xce\x94")) + " "
                       + (diff >= 0.0f ? "+" : "") + juce::String (diff, 1) + " dB");
        colours.add (palette.ember);
    }

    const auto font = fonts::readout (10.0f);
    const auto lineHeight = 14.0f;
    const auto width = 96.0f;
    const auto height = (float) lines.size() * lineHeight + 8.0f;

    g.setColour (palette.slate300.withAlpha (0.3f));
    g.drawLine (cursorPosition.x, (float) plotArea.getY(), cursorPosition.x, (float) plotArea.getBottom(), 1.0f);

    constexpr float dotRadius = 3.0f;

    g.setColour (palette.dataPrimary);
    g.fillEllipse (x - dotRadius, mixY - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);

    if (showsReference)
    {
        const auto refY = centre - juce::jlimit (-1.0f, 1.0f, refAmplitude) * halfHeight;
        g.setColour (palette.dataReference);
        g.fillEllipse (x - dotRadius, refY - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);
    }

    auto box = juce::Rectangle<float> (cursorPosition.x + 10.0f, cursorPosition.y - height * 0.5f, width, height);
    box = box.constrainedWithin (plotArea.toFloat());

    g.setColour (juce::Colour::fromFloatRGBA (0.04f, 0.05f, 0.06f, 0.88f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (palette.grid);
    g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.0f);

    auto textArea = box.reduced (8.0f, 4.0f);

    for (int i = 0; i < lines.size(); ++i)
    {
        g.setColour (colours[i]);
        g.setFont (i == 0 ? font.boldened() : font);
        g.drawText (lines[i], textArea.removeFromTop (lineHeight), juce::Justification::centredLeft, false);
    }
}

void WaveformView::mouseMove (const juce::MouseEvent& e)
{
    promotable.setHovering (true);
    cursorPosition = e.position;

    // Demoted: a plain pointing hand says "clickable to promote" - main
    // scope keeps its normal cursor, since it has no drag affordances of
    // its own to hint at here.
    setMouseCursor (promotable.isPromoted() ? juce::MouseCursor::NormalCursor
                                            : juce::MouseCursor::PointingHandCursor);
    repaint (plotArea);
}

void WaveformView::mouseEnter (const juce::MouseEvent& e)
{
    promotable.setHovering (true);
    cursorPosition = e.position;
    setMouseCursor (promotable.isPromoted() ? juce::MouseCursor::NormalCursor
                                            : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void WaveformView::mouseExit (const juce::MouseEvent&)
{
    promotable.setHovering (false);
    repaint();
}

void WaveformView::mouseUp (const juce::MouseEvent& e)
{
    // Only the demoted/mini state promotes on click - the main scope has no
    // existing click behaviour of its own to protect, but early-returning
    // here keeps the two states from ever both firing.
    if (promotable.isPromoted() || ! contains (e.getPosition()))
        return;

    if (promotable.onRequestPromote != nullptr)
        promotable.onRequestPromote();
}

void WaveformView::resized()
{
    auto content = getLocalBounds().reduced (12, 8);

    // A couple of px taller than the old fixed-timebase header so the
    // timebase combo box has room to sit in it.
    headerArea = content.removeFromTop (18);
    content.removeFromTop (8);
    wellArea = content;
    plotArea = wellArea.reduced (6, 8);

    promotable.layOutButton (wellArea);

    // Combo box at the header's right edge, wide enough for its own longest
    // native item text ("2 BARS"/"4 BARS"/"8 BARS") without truncating - 68px
    // was too narrow for the combo's own drop-down arrow plus that text.
    // The small TRIG/FREE indicator sits immediately to its left.
    auto header = headerArea;
    timeBaseCombo.setBounds (header.removeFromRight (86).reduced (0, 1));
    header.removeFromRight (6);
    readoutArea = header.removeFromRight (juce::jmax (40, header.getWidth() / 3));

    // OSCILLOSCOPE was drawn across the full (untrimmed) headerArea, so it
    // ran under the combo box drawn on top of it instead of stopping short -
    // give the caption only what's left of the row.
    titleArea = header;

    // Geometry built against the old bounds is meaningless now.
    trail.clear();
    current.clear();
}

} // namespace omix
