#include "Materials.h"

namespace omix::materials
{

namespace
{
    juce::Path roundedPath (juce::Rectangle<float> b, float r)
    {
        juce::Path p;
        p.addRoundedRectangle (b, r);
        return p;
    }

    /** Inner shadow along the top edge. Every inset shadow in design §4 is
        vertical and offset downwards, so the shadow always pools against the
        top edge and fades out — a clipped gradient band is exactly that, and is
        far cheaper than a real blur. */
    void innerShadowTop (juce::Graphics& g, juce::Rectangle<float> b, juce::Colour c, float depth)
    {
        juce::ColourGradient grad (c,                  b.getX(), b.getY(),
                                   c.withAlpha (0.0f), b.getX(), b.getY() + depth,
                                   false);
        g.setGradientFill (grad);
        g.fillRect (b.withHeight (depth));
    }

    /** A 1 px line hugging the inside of a rounded edge. Used for the bevel
        highlight along the top and the dark seat along the bottom. */
    void insetEdge (juce::Graphics& g, juce::Rectangle<float> b, float r, juce::Colour c, bool atTop)
    {
        g.setColour (c);

        juce::Path clip = roundedPath (b, r);
        g.saveState();
        g.reduceClipRegion (clip);
        g.fillRect (atTop ? b.withHeight (1.0f)
                          : b.removeFromBottom (1.0f));
        g.restoreState();
    }

    /** Maps a dB value onto a 0–1 position on a linear-in-dB scale. */
    float dbToProportion (float db, float floorDb, float ceilingDb)
    {
        return juce::jlimit (0.0f, 1.0f, (db - floorDb) / (ceilingDb - floorDb));
    }
}

//==============================================================================
void drawChassis (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal)
{
    // Milled from a single block, lit from above-left.
    juce::ColourGradient chassis (pal.chassisTop,    bounds.getTopLeft(),
                                  pal.chassisBottom, bounds.getBottomRight(),
                                  false);
    chassis.addColour (0.6, pal.chassisMid);

    g.setGradientFill (chassis);
    g.fillRoundedRectangle (bounds, radius::chassis);

    g.setColour (pal.hairline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), radius::chassis, 1.0f);
}

//==============================================================================
void drawPanel (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal, bool active)
{
    const auto path = roundedPath (bounds, radius::panel);

    // 0 8px 24px rgba(0,0,0,.45) - the panel sits proud of the chassis.
    juce::DropShadow (juce::Colours::black.withAlpha (0.45f),
                      (int) cssBlurToShadowRadius (24.0f),
                      { 0, 8 }).drawForPath (g, path);

    juce::ColourGradient face (pal.panelTop,    bounds.getX(), bounds.getY(),
                               pal.panelBottom, bounds.getX(), bounds.getBottom(),
                               false);
    face.addColour (0.55, pal.panelMid);

    g.setGradientFill (face);
    g.fillPath (path);

    // Top bevel highlight, bottom seat. The bevel *is* the design (§9).
    insetEdge (g, bounds, radius::panel,
               active ? pal.copperBright.withAlpha (0.22f)
                      : juce::Colours::white.withAlpha (0.07f),
               true);
    insetEdge (g, bounds, radius::panel, juce::Colours::black.withAlpha (0.5f), false);

    g.setColour (pal.hairline);
    g.strokePath (path, juce::PathStrokeType (1.0f));
}

//==============================================================================
void drawWell (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal, float cornerRadius)
{
    const auto path = roundedPath (bounds, cornerRadius);

    juce::ColourGradient face (pal.wellTop,    bounds.getX(), bounds.getY(),
                               pal.wellBottom, bounds.getX(), bounds.getBottom(),
                               false);
    g.setGradientFill (face);
    g.fillPath (path);

    g.saveState();
    g.reduceClipRegion (path);

    // inset 0 2px 6px rgba(0,0,0,.8) - the display sits down into the panel.
    innerShadowTop (g, bounds, juce::Colours::black.withAlpha (0.8f), 8.0f);

    // 1px top inner line so the recess reads as glass rather than a hole.
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    g.fillRect (bounds.withHeight (1.0f));

    g.restoreState();

    insetEdge (g, bounds, cornerRadius, juce::Colours::white.withAlpha (0.04f), false);
}

//==============================================================================
void drawButton (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal,
                 bool engaged, bool hover, bool pressed, float cornerRadius, juce::Colour accent)
{
    const auto path = roundedPath (bounds, cornerRadius);
    const auto accented = ! accent.isTransparent();

    if (engaged)
    {
        // Copper-anodized, lit, and seated. Glow is capped to engaged states (§2).
        drawGlow (g, path, accented ? accent : pal.copperBright);

        auto top    = accented ? accent.brighter (0.12f) : pal.buttonEngagedTop;
        auto bottom = accented ? accent.darker (0.45f)   : pal.buttonEngagedBottom;

        if (hover)
            top = top.brighter (0.08f);

        if (pressed)
            std::swap (top, bottom);

        g.setGradientFill ({ top,    bounds.getX(), bounds.getY(),
                             bottom, bounds.getX(), bounds.getBottom(), false });
        g.fillPath (path);

        // inset 0 -1px 0 rgba(0,0,0,.45): depressed, not merely recoloured.
        insetEdge (g, bounds, cornerRadius, juce::Colours::black.withAlpha (0.45f), false);
    }
    else
    {
        // 0 2px 4px rgba(0,0,0,.4)
        juce::DropShadow (juce::Colours::black.withAlpha (0.4f),
                          (int) cssBlurToShadowRadius (4.0f),
                          { 0, 2 }).drawForPath (g, path);

        auto top    = hover ? pal.buttonTop.brighter (0.06f) : pal.buttonTop;
        auto bottom = pal.buttonBottom;

        if (pressed)
            std::swap (top, bottom);

        g.setGradientFill ({ top,    bounds.getX(), bounds.getY(),
                             bottom, bounds.getX(), bounds.getBottom(), false });
        g.fillPath (path);

        insetEdge (g, bounds, cornerRadius, juce::Colours::white.withAlpha (0.07f), true);
    }

    g.setColour (pal.hairline);
    g.strokePath (path, juce::PathStrokeType (1.0f));
}

//==============================================================================
void drawKnob (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal,
               float proportion, float startAngleRadians, float endAngleRadians)
{
    proportion = juce::jlimit (0.0f, 1.0f, proportion);

    const auto square = bounds.withSizeKeepingCentre (juce::jmin (bounds.getWidth(), bounds.getHeight()),
                                                      juce::jmin (bounds.getWidth(), bounds.getHeight()));
    const auto centre = square.getCentre();
    const auto outerR = square.getWidth() * 0.5f;

    // The arc indicator sweeps the outer ring; the body sits inside it.
    const auto ringThickness = juce::jmax (3.0f, outerR * 0.11f);
    const auto ringR         = outerR - ringThickness * 0.5f;
    const auto bodyR         = outerR - ringThickness * 2.0f;

    const auto angle = startAngleRadians + proportion * (endAngleRadians - startAngleRadians);

    // Ring track.
    juce::Path track;
    track.addCentredArc (centre.x, centre.y, ringR, ringR, 0.0f,
                         startAngleRadians, endAngleRadians, true);
    g.setColour (pal.graphite900);
    g.strokePath (track, juce::PathStrokeType (ringThickness, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));

    // Filled arc, glowing.
    if (proportion > 0.0f)
    {
        juce::Path filled;
        filled.addCentredArc (centre.x, centre.y, ringR, ringR, 0.0f,
                              startAngleRadians, angle, true);

        auto stroked = filled;
        juce::PathStrokeType (ringThickness, juce::PathStrokeType::curved,
                              juce::PathStrokeType::rounded).createStrokedPath (stroked, filled);

        drawGlow (g, stroked, pal.copper);
        g.setColour (pal.copper);
        g.fillPath (stroked);
    }

    // Body: radial gradient lit from 32% / 26%, per the mock.
    const juce::Point<float> lightSource { centre.x - bodyR * 0.36f, centre.y - bodyR * 0.48f };

    juce::ColourGradient body (pal.knobHighlight, lightSource,
                               pal.knobShadow,    { centre.x + bodyR, centre.y + bodyR },
                               true);
    body.addColour (0.62, pal.knobMid);

    g.setGradientFill (body);
    g.fillEllipse (juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (centre));

    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.drawEllipse (juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (centre), 1.0f);

    // Single dot marker at the pointer (design §4).
    const auto markerR    = juce::jmax (1.5f, bodyR * 0.09f);
    const auto markerDist = bodyR - markerR * 2.2f;
    const juce::Point<float> marker { centre.x + std::sin (angle) * markerDist,
                                      centre.y - std::cos (angle) * markerDist };

    juce::Path dot;
    dot.addEllipse (juce::Rectangle<float> (markerR * 2.0f, markerR * 2.0f).withCentre (marker));

    drawGlow (g, dot, pal.ember, 0.7f);
    g.setColour (pal.ember);
    g.fillPath (dot);
}

//==============================================================================
void drawFader (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal, float proportion)
{
    proportion = juce::jlimit (0.0f, 1.0f, proportion);

    constexpr float trackWidth = 4.0f;
    constexpr float capHeight  = 22.0f;

    // The cap must stay inside the bounds at both extremes, so the travel is
    // shorter than the track by one cap.
    const auto travel = bounds.reduced (0.0f, capHeight * 0.5f);

    auto track = juce::Rectangle<float> (trackWidth, bounds.getHeight())
                     .withCentre (bounds.getCentre());

    g.setColour (pal.graphite900);
    g.fillRoundedRectangle (track, trackWidth * 0.5f);

    g.saveState();
    g.reduceClipRegion (roundedPath (track, trackWidth * 0.5f));
    innerShadowTop (g, track, juce::Colours::black.withAlpha (0.7f), 5.0f);
    g.restoreState();

    // Ticks at 30% alpha; only the ends carry labels, which the caller draws.
    g.setColour (pal.slate300.withAlpha (0.3f));

    constexpr int tickCount = 11;
    for (int i = 0; i < tickCount; ++i)
    {
        const auto y = travel.getBottom() - (float) i / (tickCount - 1) * travel.getHeight();
        const auto isEnd = (i == 0 || i == tickCount - 1);
        const auto len = isEnd ? 7.0f : 4.0f;

        g.fillRect (track.getX() - len - 3.0f, y - 0.5f, len, 1.0f);
        g.fillRect (track.getRight() + 3.0f,   y - 0.5f, len, 1.0f);
    }

    // Ridged copper-tinted cap with a hard shadow beneath.
    const auto capY = travel.getBottom() - proportion * travel.getHeight();
    const auto cap  = juce::Rectangle<float> (bounds.getWidth(), capHeight)
                          .withCentre ({ bounds.getCentreX(), capY });

    const auto capPath = roundedPath (cap, 3.0f);

    juce::DropShadow (juce::Colours::black.withAlpha (0.6f),
                      (int) cssBlurToShadowRadius (6.0f),
                      { 0, 3 }).drawForPath (g, capPath);

    g.setGradientFill ({ pal.graphite500,                cap.getX(), cap.getY(),
                         pal.graphite500.darker (0.5f),  cap.getX(), cap.getBottom(), false });
    g.fillPath (capPath);

    g.setColour (pal.copper.withAlpha (0.18f));
    g.fillPath (capPath);

    // Three ember hairlines at 40% - the ridges.
    g.setColour (pal.ember.withAlpha (0.4f));

    for (int i = -1; i <= 1; ++i)
        g.fillRect (cap.getX() + 4.0f, cap.getCentreY() + (float) i * 4.0f - 0.5f,
                    cap.getWidth() - 8.0f, 1.0f);

    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.strokePath (capPath, juce::PathStrokeType (1.0f));
}

//==============================================================================
void drawMeter (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal,
                float levelDb, float peakHoldDb, float floorDb, float ceilingDb)
{
    drawWell (g, bounds, pal, radius::control);

    const auto inner = bounds.reduced (3.0f, 2.0f);

    g.saveState();
    g.reduceClipRegion (roundedPath (bounds, radius::control));

    const auto level = dbToProportion (levelDb, floorDb, ceilingDb);

    if (level > 0.0f)
    {
        const auto fill = inner.withTop (inner.getBottom() - inner.getHeight() * level);

        // The bar runs copper-deep to copper-bright, with the top 3 dB of the
        // scale in the tertiary colour as a headroom warning.
        //
        // The gradient is anchored to the whole scale, not to the current fill,
        // so a given height always means the same level - a bar whose colours
        // stretch as it moves is lying about where the headroom is.
        const auto tertiaryStart = dbToProportion (ceilingDb - 3.0f, floorDb, ceilingDb);

        juce::ColourGradient grad (pal.meterLow,  inner.getX(), inner.getBottom(),
                                   pal.meterHigh, inner.getX(), inner.getY(),
                                   false);
        grad.addColour (juce::jlimit (0.001, 0.999, (double) tertiaryStart), pal.meterHigh);
        grad.addColour (juce::jlimit (0.002, 1.0,   (double) tertiaryStart + 0.001), pal.dataTertiary);

        g.setGradientFill (grad);
        g.fillRect (fill);

        // At or above 0 dBFS the whole bar goes to the warn colour - a clip is
        // not a louder signal, it is a different fact.
        if (levelDb >= ceilingDb)
        {
            g.setColour (pal.correlationWarn.withAlpha (0.85f));
            g.fillRect (fill);
        }
    }

    // Segment ruling, from the mock: transparent 0-4px, dark 4-6px.
    g.setColour (pal.wellTop.withAlpha (0.85f));

    for (float y = bounds.getY(); y < bounds.getBottom(); y += 6.0f)
        g.fillRect (bounds.getX(), y + 4.0f, bounds.getWidth(), 2.0f);

    // 2 px ember peak-hold line.
    if (peakHoldDb > floorDb)
    {
        const auto holdY = inner.getBottom() - dbToProportion (peakHoldDb, floorDb, ceilingDb) * inner.getHeight();
        const auto hold  = juce::Rectangle<float> (bounds.getX() + 1.0f, holdY - 1.0f,
                                                   bounds.getWidth() - 2.0f, 2.0f);

        juce::Path holdPath;
        holdPath.addRectangle (hold);

        drawGlow (g, holdPath, pal.ember, 0.8f);
        g.setColour (pal.ember);
        g.fillPath (holdPath);
    }

    g.restoreState();
}

void drawMeterScale (juce::Graphics& g, juce::Rectangle<float> bounds, const Palette& pal,
                     float floorDb, float ceilingDb, float stepDb)
{
    g.setColour (pal.slate300);
    g.setFont (juce::FontOptions (9.0f));

    for (float db = ceilingDb; db >= floorDb; db -= stepDb)
    {
        const auto y = bounds.getBottom() - dbToProportion (db, floorDb, ceilingDb) * bounds.getHeight();

        g.drawText (juce::String ((int) db),
                    bounds.withY (y - 5.0f).withHeight (10.0f),
                    juce::Justification::centredRight, false);
    }
}

//==============================================================================
void drawEngravedText (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                       const juce::Font& font, juce::Colour colour, juce::Justification just)
{
    g.setFont (font);

    // text-shadow: 0 1px 0 rgba(0,0,0,.6) - cut into the surface.
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawText (text, area.translated (0.0f, 1.0f), just, false);

    g.setColour (colour);
    g.drawText (text, area, just, false);
}

void drawIlluminatedText (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                          const juce::Font& font, juce::Colour colour, juce::Justification just,
                          float glowStrength)
{
    // Design §9: no glow on text below 10 px - it turns to mush rather than
    // reading as lit. Draw flat instead of drawing it badly.
    if (font.getHeight() >= 10.0f && glowStrength > 0.0f)
    {
        juce::GlyphArrangement glyphs;
        glyphs.addFittedText (font, text,
                              area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                              just, 1);

        juce::Path path;
        glyphs.createPath (path);

        drawGlow (g, path, colour, glowStrength * 0.6f);
    }

    g.setFont (font);
    g.setColour (colour);
    g.drawText (text, area, just, false);
}

//==============================================================================
void drawGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float strength)
{
    // Two layers - a tight core and a wide bloom. A single flat blur reads as
    // a drop shadow in the wrong colour, not as emission (design §2).
    juce::DropShadow (colour.withAlpha (glow::coreAlpha * strength),
                      (int) cssBlurToShadowRadius (glow::coreRadius),
                      {}).drawForPath (g, path);

    juce::DropShadow (colour.withAlpha (glow::bloomAlpha * strength),
                      (int) cssBlurToShadowRadius (glow::bloomRadius),
                      {}).drawForPath (g, path);
}

} // namespace omix::materials
