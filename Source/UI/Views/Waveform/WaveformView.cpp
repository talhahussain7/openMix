#include "WaveformView.h"

#include "Fonts.h"
#include "Materials.h"
#include "ReducedMotion.h"

namespace omix
{

namespace
{
    juce::String u8 (const char* literal) { return juce::String (juce::CharPointer_UTF8 (literal)); }
}

WaveformView::WaveformView (const Palette& p) : livePalette (p), palette (p)
{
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

void WaveformView::setSnapshot (const AnalysisEngine::Snapshot& snapshot)
{
    const auto now = juce::Time::getMillisecondCounterHiRes();

    current = buildTrace (snapshot.waveform);
    triggered = snapshot.waveform.triggered;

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

//==============================================================================
void WaveformView::paint (juce::Graphics& g)
{
    materials::drawPanel (g, getLocalBounds().toFloat(), palette);

    {
        auto header = headerArea.toFloat();

        materials::drawEngravedText (g, "OSCILLOSCOPE", header,
                                     fonts::sectionHeader (10.0f), palette.slate300,
                                     juce::Justification::centredLeft);

        // Time base, and (fast mode only) whether the trace is locked to a
        // crossing or drifting. Envelope mode has no crossing to lock to, so
        // its readout is just the window length (e.g. "4 BARS") with no
        // TRIG/FREE suffix.
        const auto readout = WaveformEngine::isEnvelopeMode (timeBase)
                                ? labelFor (timeBase)
                                : labelFor (timeBase) + " " + u8 ("\xc2\xb7") + (triggered ? " TRIG" : " FREE");

        materials::drawIlluminatedText (g, readout, readoutArea.toFloat(), fonts::readout (10.0f),
                                        triggered ? palette.copper : palette.slate300,
                                        juce::Justification::centredRight);
    }

    materials::drawWell (g, wellArea.toFloat(), palette);

    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (wellArea.reduced (1));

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

    // The live trace on top, filled so a loud passage reads as a solid band
    // the way the mock draws it.
    g.setColour (palette.dataPrimary.withAlpha (0.18f));
    g.fillPath (current);

    g.setColour (palette.dataPrimary);
    g.strokePath (current, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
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

    // Combo box at the header's right edge, readout text immediately to its
    // left within what's left of the header — "OSCILLOSCOPE" keeps the left
    // edge via headerArea itself in paint().
    auto header = headerArea;
    timeBaseCombo.setBounds (header.removeFromRight (68).reduced (0, 1));
    header.removeFromRight (6);
    readoutArea = header.removeFromRight (juce::jmax (60, header.getWidth() / 2));

    // Geometry built against the old bounds is meaningless now.
    trail.clear();
    current.clear();
}

} // namespace omix
