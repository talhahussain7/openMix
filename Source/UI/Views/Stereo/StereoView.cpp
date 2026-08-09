#include "StereoView.h"

#include "Fonts.h"
#include "Materials.h"

namespace omix
{

namespace
{
    juce::String u8 (const char* literal) { return juce::String (juce::CharPointer_UTF8 (literal)); }

    /** The mock's grid: two rings, the L/R axes as dashed diagonals, and the
        mono / anti-phase axes upright. Radii are proportions of the scope. */
    constexpr float ringProportions[] { 1.0f, 0.6f };
    constexpr float diagonalProportion = 0.72f;

    // Signed correlation formatted the way the readout in the mock reads it:
    // always with its sign, always two decimals.
    juce::String correlationText (float value)
    {
        return (value < 0.0f ? "" : "+") + juce::String (value, 2);
    }
}

StereoView::StereoView (const Palette& p) : livePalette (p), palette (p)
{
    zoom.setRange (1.0, 4.0, 0.1);
    zoom.setValue (1.0, juce::dontSendNotification);
    zoom.onValueChange = [this]
    {
        // Zoom is a display transform like the spectrum's slope, so it
        // re-scales the cloud already on screen rather than waiting for audio.
        rebuildCloud();
        repaint();
    };

    addAndMakeVisible (zoom);
}

//==============================================================================
void StereoView::setSnapshot (const AnalysisEngine::Snapshot& snapshot)
{
    stereo = snapshot.stereo;
    rebuildCloud();
    repaint();
}

void StereoView::rebuildCloud()
{
    for (auto& layer : cloudLayers)
        layer.clear();

    if (scopeCircle.isEmpty() || stereo.numValidPoints < 2)
        return;

    const auto centre = scopeCircle.getCentre();
    const auto radius = scopeCircle.getWidth() * 0.5f * (float) zoom.getValue();

    const auto toScreen = [&] (StereoEngine::Point p)
    {
        return juce::Point<float> (centre.x + p.x * radius, centre.y + p.y * radius);
    };

    auto previous = toScreen (stereo.points[0]);

    for (int i = 1; i < stereo.numValidPoints; ++i)
    {
        const auto point = toScreen (stereo.points[(size_t) i]);

        // Segment length stands in for density: the shorter the hop between
        // consecutive samples, the longer the trace dwelt there.
        const auto hop = previous.getDistanceFrom (point);
        const auto layer = juce::jlimit (0, numDensityLayers - 1,
                                         numDensityLayers - 1 - (int) (hop / 6.0f));

        auto& path = cloudLayers[(size_t) layer];
        path.startNewSubPath (previous);
        path.lineTo (point);

        previous = point;
    }
}

//==============================================================================
void StereoView::paint (juce::Graphics& g)
{
    materials::drawPanel (g, getLocalBounds().toFloat(), palette);

    materials::drawEngravedText (g, "STEREO", headerArea.toFloat(),
                                 fonts::sectionHeader (10.0f), palette.slate300,
                                 juce::Justification::centredLeft);

    //== Goniometer ============================================================
    {
        materials::drawWell (g, scopeArea.toFloat(), palette);

        juce::Graphics::ScopedSaveState clipped (g);
        g.reduceClipRegion (scopeArea.reduced (1));

        const auto centre = scopeCircle.getCentre();
        const auto radius = scopeCircle.getWidth() * 0.5f;

        g.setColour (palette.grid);

        for (const auto proportion : ringProportions)
        {
            const auto r = radius * proportion;
            g.drawEllipse (centre.x - r, centre.y - r, r * 2.0f, r * 2.0f, 1.0f);
        }

        g.drawLine (centre.x - radius, centre.y, centre.x + radius, centre.y, 1.0f);
        g.drawLine (centre.x, centre.y - radius, centre.x, centre.y + radius, 1.0f);

        // L and R axes, dashed — a signal on one channel only lies along one
        // of these.
        {
            const auto d = radius * diagonalProportion;
            const float dash[] { 3.0f, 4.0f };

            g.setColour (palette.gridMajor);
            g.drawDashedLine ({ centre.x - d, centre.y - d, centre.x + d, centre.y + d }, dash, 2, 1.0f);
            g.drawDashedLine ({ centre.x + d, centre.y - d, centre.x - d, centre.y + d }, dash, 2, 1.0f);
        }

        // The cloud: copper where it is sparse, warming to ember where the
        // trace is dense (design §6).
        for (int i = 0; i < numDensityLayers; ++i)
        {
            const auto mix = (float) i / (float) (numDensityLayers - 1);

            g.setColour (palette.dataPrimary.interpolatedWith (palette.ember, mix)
                                            .withAlpha (0.45f + 0.4f * mix));
            g.strokePath (cloudLayers[(size_t) i], juce::PathStrokeType (0.8f));
        }

        auto labels = scopeArea.toFloat().reduced (8.0f, 6.0f).removeFromTop (12.0f);
        const auto labelFont = fonts::readout (9.0f);

        materials::drawEngravedText (g, "L", labels, labelFont, palette.slate300,
                                     juce::Justification::topLeft);
        materials::drawEngravedText (g, "R", labels, labelFont, palette.slate300,
                                     juce::Justification::topRight);
    }

    //== Zoom row ==============================================================
    {
        auto row = zoomArea.toFloat();

        materials::drawEngravedText (g, "ZOOM", row.removeFromLeft (38.0f),
                                     fonts::controlLabel (9.0f), palette.slate300,
                                     juce::Justification::centredLeft);

        materials::drawIlluminatedText (g, u8 ("\xc3\x97") + juce::String (zoom.getValue(), 1),
                                        row.removeFromRight (30.0f),
                                        fonts::readout (10.0f), palette.copper,
                                        juce::Justification::centredRight);
    }

    //== Correlation bar =======================================================
    {
        auto bar = correlationArea.toFloat();
        materials::drawWell (g, bar, palette, radius::control);

        const auto track = bar.reduced (6.0f, 4.0f);
        const auto centreX = track.getCentreX();

        g.setColour (palette.gridMajor);
        g.fillRect (centreX, bar.getY(), 1.0f, bar.getHeight());

        // The bar runs out from the centre: right and green towards +1,
        // left and red towards -1, which is the direction that means trouble.
        const auto extent = stereo.correlation * track.getWidth() * 0.5f;
        const auto positive = stereo.correlation >= 0.0f;

        g.setColour (positive ? palette.correlationOk : palette.correlationWarn);
        g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (centreX, centreX + extent),
                                                        track.getY(),
                                                        std::abs (extent),
                                                        track.getHeight()),
                                2.0f);

        auto labels = bar.reduced (6.0f, 0.0f);
        const auto labelFont = fonts::readout (9.0f);

        materials::drawEngravedText (g, u8 ("\xe2\x88\x92" "1"), labels, labelFont,
                                     palette.correlationWarn, juce::Justification::centredLeft);
        materials::drawEngravedText (g, "+1", labels, labelFont,
                                     palette.correlationOk, juce::Justification::centredRight);

        materials::drawIlluminatedText (g, "CORR " + correlationText (stereo.correlation),
                                        bar, fonts::readout (10.0f), palette.slate100,
                                        juce::Justification::centred);
    }

    //== BASS MONO / WIDTH readouts ===========================================
    {
        auto row = readoutArea.toFloat();
        const auto cellWidth = (row.getWidth() - 6.0f) * 0.5f;

        // Bass mono is the sub-90 Hz correlation as a percentage: 100% is a
        // low end that is fully mono, which is what the readout is watching for.
        const auto bassPercent = juce::roundToInt (juce::jmax (0.0f, stereo.bassCorrelation) * 100.0f);

        const struct { const char* label; juce::String value; juce::Colour colour; } cells[]
        {
            { "BASS MONO", u8 ("< 90 Hz \xc2\xb7 ") + juce::String (bassPercent) + "%",
              bassPercent >= 90 ? palette.correlationOk : palette.dataTertiary },
            { "WIDTH", juce::String (juce::roundToInt (stereo.width * 100.0f)) + "%", palette.copper }
        };

        for (const auto& cell : cells)
        {
            auto area = row.removeFromLeft (cellWidth);
            row.removeFromLeft (6.0f);

            materials::drawWell (g, area, palette, radius::control);

            auto inner = area.reduced (8.0f, 5.0f);

            materials::drawEngravedText (g, cell.label, inner.removeFromTop (11.0f),
                                         fonts::controlLabel (9.0f), palette.slate300,
                                         juce::Justification::centredLeft);

            materials::drawIlluminatedText (g, cell.value, inner, fonts::readout (11.0f),
                                            cell.colour, juce::Justification::centredLeft);
        }
    }
}

void StereoView::resized()
{
    auto content = getLocalBounds().reduced (12, 8);

    headerArea = content.removeFromTop (14);
    content.removeFromTop (8);

    readoutArea = content.removeFromBottom (34);
    content.removeFromBottom (8);

    correlationArea = content.removeFromBottom (26);
    content.removeFromBottom (8);

    zoomArea = content.removeFromBottom (18);
    content.removeFromBottom (8);

    scopeArea = content;

    // The goniometer is square whatever shape the well ends up: a stretched
    // Lissajous figure would misreport the phase angles it exists to show.
    const auto side = (float) juce::jmin (scopeArea.getWidth(), scopeArea.getHeight()) - 16.0f;
    scopeCircle = juce::Rectangle<float> (side, side).withCentre (scopeArea.toFloat().getCentre());

    zoom.setBounds (zoomArea.withTrimmedLeft (38).withTrimmedRight (34));

    rebuildCloud();
}

} // namespace omix
