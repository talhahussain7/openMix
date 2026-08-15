#include "StereoView.h"

#include "Fonts.h"
#include "IconPaths.h"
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
    promotable.onBypassedChanged = [this]
    {
        palette = promotable.isBypassed() ? livePalette.bypassedDim() : livePalette;
        repaint();
    };

    promotable.onPromotedChanged = [this] { resized(); repaint(); };

    promotable.attachTo (*this);
}

//==============================================================================
void StereoView::setSnapshot (const AnalysisEngine::Snapshot& snapshot)
{
    stereo = snapshot.stereo;
    referenceStereo = snapshot.referenceStereo;
    referenceValid = snapshot.referenceValid;
    rebuildCloud();
    repaint();
}

void StereoView::setLinkEnabled (bool shouldLink)
{
    if (linkEnabled == shouldLink)
        return;

    linkEnabled = shouldLink;
    rebuildCloud();
    repaint();
}

void StereoView::rebuildCloud()
{
    cloudPoints.clear();
    referenceCloudPoints.clear();

    if (scopeCircle.isEmpty())
        return;

    const auto centre = scopeCircle.getCentre();
    const auto radius = scopeCircle.getWidth() * 0.5f;

    const auto toScreen = [&] (StereoEngine::Point p)
    {
        return juce::Point<float> (centre.x + p.x * radius, centre.y + p.y * radius);
    };

    if (stereo.numValidPoints >= 1)
    {
        cloudPoints.reserve ((size_t) stereo.numValidPoints);

        for (int i = 0; i < stereo.numValidPoints; ++i)
            cloudPoints.push_back (toScreen (stereo.points[(size_t) i]));
    }

    if (hasReferenceCloud() && referenceStereo.numValidPoints >= 1)
    {
        referenceCloudPoints.reserve ((size_t) referenceStereo.numValidPoints);

        for (int i = 0; i < referenceStereo.numValidPoints; ++i)
            referenceCloudPoints.push_back (toScreen (referenceStereo.points[(size_t) i]));
    }
}

void StereoView::mouseUp (const juce::MouseEvent& e)
{
    // Only the demoted/mini state promotes on click - the main scope has no
    // existing click behaviour of its own to protect, but early-returning
    // here keeps the two states from ever both firing.
    if (promotable.isPromoted() || ! contains (e.getPosition()))
        return;

    if (promotable.onRequestPromote != nullptr)
        promotable.onRequestPromote();
}

void StereoView::mouseEnter (const juce::MouseEvent&)
{
    promotable.setHovering (true);

    // Demoted: a plain pointing hand says "clickable to promote" - main
    // scope keeps its normal cursor.
    setMouseCursor (promotable.isPromoted() ? juce::MouseCursor::NormalCursor
                                            : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void StereoView::mouseExit (const juce::MouseEvent&)
{
    promotable.setHovering (false);
    repaint();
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

        // The cloud: each analysis point stamped as its own small filled dot.
        // No separate density calculation — overlapping, alpha-blended dots
        // read as brighter where the trace spends more time, purely from
        // natural overlap (design §6).
        constexpr float dotRadius = 1.1f;

        // The reference goes down first so the mix always reads on top of it -
        // same z-order convention as SpectrumView's reference curve.
        if (! referenceCloudPoints.empty())
        {
            g.setColour (palette.dataReference.withAlpha (0.35f));

            for (const auto& point : referenceCloudPoints)
                g.fillEllipse (point.x - dotRadius, point.y - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);
        }

        g.setColour (palette.dataPrimary.withAlpha (0.35f));

        for (const auto& point : cloudPoints)
            g.fillEllipse (point.x - dotRadius, point.y - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);

        auto labels = scopeArea.toFloat().reduced (8.0f, 6.0f).removeFromTop (12.0f);
        const auto labelFont = fonts::readout (9.0f);

        materials::drawEngravedText (g, "L", labels, labelFont, palette.slate300,
                                     juce::Justification::topLeft);
        materials::drawEngravedText (g, "R", labels, labelFont, palette.slate300,
                                     juce::Justification::topRight);
    }

    //== Correlation bar =======================================================
    // The CORR bar stays visible even when demoted to a mini slot - only the
    // BASS MONO/WIDTH readouts below it (which need more room to stay
    // legible) are dropped in that state.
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
    if (promotable.isPromoted())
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

            // 11pt clips "< 90 Hz \xc2\xb7 100%" (the worst-case BASS MONO value)
            // at typical cell widths - both cells drop to 9.5pt so the two
            // readouts still read as one consistent row.
            materials::drawIlluminatedText (g, cell.value, inner, fonts::readout (9.5f),
                                            cell.colour, juce::Justification::centredLeft);
        }
    }

    // Demoted-to-mini click affordance: the pointing-hand cursor (see
    // mouseEnter()) plus this hover overlay, together - shown only while
    // hovering so the mini slot isn't permanently dimmed.
    promotable.paintAffordance (g, getLocalBounds(), palette.slate100);
}

void StereoView::resized()
{
    auto content = getLocalBounds().reduced (12, 8);

    headerArea = content.removeFromTop (14);
    content.removeFromTop (8);

    if (promotable.isPromoted())
    {
        readoutArea = content.removeFromBottom (34);
        content.removeFromBottom (8);
    }
    else
    {
        readoutArea = {};
    }

    correlationArea = content.removeFromBottom (26);
    content.removeFromBottom (8);

    scopeArea = content;

    // The goniometer is square whatever shape the well ends up: a stretched
    // Lissajous figure would misreport the phase angles it exists to show.
    const auto side = (float) juce::jmin (scopeArea.getWidth(), scopeArea.getHeight()) - 16.0f;
    scopeCircle = juce::Rectangle<float> (side, side).withCentre (scopeArea.toFloat().getCentre());

    promotable.layOutButton (scopeArea);

    rebuildCloud();
}

} // namespace omix
