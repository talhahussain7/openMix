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

WaveformView::WaveformView (const Palette& p) : livePalette (p), palette (p) {}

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
    // live trace and nothing else (spec §5).
    if (! reducedMotionRequested())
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

        // Time base, and whether the trace is locked to a crossing or drifting.
        materials::drawIlluminatedText (g,
                                        juce::String (juce::roundToInt (WaveformEngine::windowSeconds * 1000.0))
                                            + " ms " + u8 ("\xc2\xb7") + (triggered ? " TRIG" : " FREE"),
                                        header, fonts::readout (10.0f),
                                        triggered ? palette.copper : palette.slate300,
                                        juce::Justification::centredRight);
    }

    materials::drawWell (g, wellArea.toFloat(), palette);

    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (wellArea.reduced (1));

    // Trigger line: a dashed slate hairline at the zero crossing the trace is
    // aligned to (design §6).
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

    headerArea = content.removeFromTop (14);
    content.removeFromTop (8);
    wellArea = content;
    plotArea = wellArea.reduced (6, 8);

    // Geometry built against the old bounds is meaningless now.
    trail.clear();
    current.clear();
}

} // namespace omix
