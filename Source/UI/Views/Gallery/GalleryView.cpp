#include "GalleryView.h"

#include "Fonts.h"

namespace omix
{

namespace
{
    constexpr float gutter      = 20.0f;
    constexpr float captionH    = 14.0f;
    constexpr float headingH    = 26.0f;

    /** The design voice separates terms with a middle dot, which is not ASCII.
        juce::String assumes ASCII when built from a bare char pointer, so any
        literal carrying one has to say that it is UTF-8. */
    juce::String u8 (const char* literal)
    {
        return juce::String (juce::CharPointer_UTF8 (literal));
    }
}

GalleryView::GalleryView (const Palette& p)
    : palette (p)
{
    setOpaque (true);
}

//==============================================================================
juce::Rectangle<float> GalleryView::heading (juce::Graphics& g, juce::Rectangle<float> area,
                                             const juce::String& text)
{
    auto row = area.removeFromTop (headingH);

    materials::drawEngravedText (g, text, row.removeFromTop (14.0f),
                                 fonts::sectionHeader (11.0f), palette.slate300,
                                 juce::Justification::centredLeft);

    g.setColour (palette.hairline);
    g.fillRect (area.getX(), row.getBottom() + 4.0f, area.getWidth(), 1.0f);

    area.removeFromTop (10.0f);
    return area;
}

void GalleryView::caption (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& text)
{
    materials::drawEngravedText (g, text, area, fonts::controlLabel (9.0f),
                                 palette.slate300, juce::Justification::centredLeft);
}

//==============================================================================
void GalleryView::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    materials::drawChassis (g, bounds, palette);

    auto content = bounds.reduced (18.0f);

    // Title, in the brand role: lowercase "open", "Mix" in copper (design §3).
    {
        auto titleRow = content.removeFromTop (34.0f);
        const auto brandFont = fonts::brand (24.0f);

        g.setFont (brandFont);
        const auto openW = juce::GlyphArrangement::getStringWidth (brandFont, "open");

        materials::drawEngravedText (g, "open", titleRow.withWidth (openW), brandFont,
                                     palette.slate100, juce::Justification::centredLeft);

        materials::drawIlluminatedText (g, "Mix", titleRow.withTrimmedLeft (openW).withWidth (60.0f),
                                        brandFont, palette.copperBright,
                                        juce::Justification::centredLeft);

        materials::drawEngravedText (g, "DESIGN SYSTEM GALLERY",
                                     titleRow.withTrimmedLeft (openW + 66.0f),
                                     fonts::sectionHeader (11.0f), palette.slate300,
                                     juce::Justification::centredLeft);
    }

    content.removeFromTop (12.0f);

    // Four columns: materials, controls, meters, type and colour.
    const auto columnW = (content.getWidth() - gutter * 3.0f) / 4.0f;

    auto colA = content.removeFromLeft (columnW); content.removeFromLeft (gutter);
    auto colB = content.removeFromLeft (columnW); content.removeFromLeft (gutter);
    auto colC = content.removeFromLeft (columnW); content.removeFromLeft (gutter);
    auto colD = content;

    paintMaterials (g, colA);
    paintControls  (g, colB);
    paintMeters    (g, colC);

    auto typeArea   = colD.removeFromTop (colD.getHeight() * 0.52f);
    auto colourArea = colD;

    paintTypography   (g, typeArea);
    paintColourTokens (g, colourArea);
}

//==============================================================================
void GalleryView::paintMaterials (juce::Graphics& g, juce::Rectangle<float> area)
{
    area = heading (g, area, "MATERIALS");

    auto specimen = [&] (const juce::String& label, float h, auto&& draw)
    {
        caption (g, area.removeFromTop (captionH), label);
        auto box = area.removeFromTop (h);
        draw (box);
        area.removeFromTop (14.0f);
    };

    specimen ("PANEL / RAISED", 78.0f, [&] (auto box)
    {
        materials::drawPanel (g, box.reduced (2.0f), palette, false);
    });

    specimen ("PANEL / RAISED + ACTIVE", 78.0f, [&] (auto box)
    {
        materials::drawPanel (g, box.reduced (2.0f), palette, true);
    });

    specimen ("WELL / RECESSED", 78.0f, [&] (auto box)
    {
        materials::drawWell (g, box.reduced (2.0f), palette);
    });

    // Recessed inside raised: the pairing every module uses.
    specimen ("WELL INSIDE PANEL", 96.0f, [&] (auto box)
    {
        materials::drawPanel (g, box.reduced (2.0f), palette, true);
        materials::drawWell (g, box.reduced (12.0f), palette);
    });

    specimen (u8 ("RADII / 10 PANEL · 6 WELL · 4 CONTROL"), 60.0f, [&] (auto box)
    {
        const auto w = (box.getWidth() - 16.0f) / 3.0f;

        materials::drawPanel  (g, box.removeFromLeft (w).reduced (2.0f), palette);
        box.removeFromLeft (8.0f);
        materials::drawWell   (g, box.removeFromLeft (w).reduced (2.0f), palette);
        box.removeFromLeft (8.0f);
        materials::drawButton (g, box.reduced (2.0f), palette, false);
    });
}

//==============================================================================
void GalleryView::paintControls (juce::Graphics& g, juce::Rectangle<float> area)
{
    area = heading (g, area, "CONTROLS");

    // -- Buttons, all four states side by side ----------------------------
    caption (g, area.removeFromTop (captionH), u8 ("BUTTON / IDLE · HOVER · PRESSED · ENGAGED"));
    {
        auto row = area.removeFromTop (30.0f);
        const auto w = (row.getWidth() - 18.0f) / 4.0f;

        const struct { bool engaged, hover, pressed; const char* label; } states[]
        {
            { false, false, false, "IDLE"     },
            { false, true,  false, "HOVER"    },
            { false, false, true,  "PRESSED"  },
            { true,  false, false, "ENGAGED"  }
        };

        for (const auto& s : states)
        {
            auto cell = row.removeFromLeft (w);
            row.removeFromLeft (6.0f);

            materials::drawButton (g, cell, palette, s.engaged, s.hover, s.pressed);

            const auto font = fonts::controlLabel (9.0f);

            if (s.engaged)
            {
                g.setFont (font);
                g.setColour (palette.graphite900);
                g.drawText (s.label, cell, juce::Justification::centred, false);
            }
            else
            {
                materials::drawEngravedText (g, s.label, cell, font, palette.slate300,
                                             juce::Justification::centred);
            }
        }
    }
    area.removeFromTop (18.0f);

    // -- Knobs, primary and trim ------------------------------------------
    caption (g, area.removeFromTop (captionH), "KNOB / PRIMARY 80 PX");
    {
        auto row = area.removeFromTop (86.0f);

        for (auto proportion : { 0.0f, 0.35f, 0.72f, 1.0f })
        {
            auto cell = row.removeFromLeft (row.getHeight());
            row.removeFromLeft (8.0f);
            materials::drawKnob (g, cell.withSizeKeepingCentre (80.0f, 80.0f), palette, proportion);
        }
    }
    area.removeFromTop (14.0f);

    caption (g, area.removeFromTop (captionH), "KNOB / TRIM 44 PX");
    {
        auto row = area.removeFromTop (50.0f);

        for (auto proportion : { 0.0f, 0.35f, 0.72f, 1.0f })
        {
            auto cell = row.removeFromLeft (row.getHeight());
            row.removeFromLeft (8.0f);
            materials::drawKnob (g, cell.withSizeKeepingCentre (44.0f, 44.0f), palette, proportion);
        }
    }
    area.removeFromTop (18.0f);

    // -- Faders ------------------------------------------------------------
    caption (g, area.removeFromTop (captionH), "FADER / VERTICAL");
    {
        // A fader is a fixed-height control, not a filler - give it the travel
        // it would actually get in a module strip rather than the whole column.
        auto row = area.removeFromTop (220.0f);

        for (auto proportion : { 0.0f, 0.4f, 0.75f, 1.0f })
        {
            auto cell = row.removeFromLeft (46.0f);
            row.removeFromLeft (16.0f);
            materials::drawFader (g, cell.withSizeKeepingCentre (26.0f, cell.getHeight()),
                                  palette, proportion);
        }
    }
}

//==============================================================================
void GalleryView::paintMeters (juce::Graphics& g, juce::Rectangle<float> area)
{
    area = heading (g, area, "METERS");

    caption (g, area.removeFromTop (captionH),
             u8 ("FILL · TERTIARY TOP 3 DB · WARN CLIP · EMBER PEAK HOLD"));

    // Meters are as tall as the workspace gives them but never as wide as a
    // column; at full column width the segment ruling reads as a barcode
    // rather than as a meter.
    auto row = area.removeFromTop (320.0f).withTrimmedRight (area.getWidth() * 0.28f);

    // Scale printed to the left of the bank, 9 px mono (design §4).
    auto scaleArea = row.removeFromLeft (30.0f);
    materials::drawMeterScale (g, scaleArea.withTrimmedBottom (16.0f), palette);
    row.removeFromLeft (6.0f);

    const struct { float level, hold; const char* label; } bars[]
    {
        { -48.0f, -44.0f, "LOW"   },
        { -18.0f, -12.0f, "MID"   },
        {  -2.5f,  -1.0f, "TOP 3" },
        {   0.0f,   0.0f, "CLIP"  }
    };

    const auto barW = (row.getWidth() - 3.0f * 8.0f) / 4.0f;

    for (const auto& b : bars)
    {
        auto cell = row.removeFromLeft (barW);
        row.removeFromLeft (8.0f);

        auto labelRow = cell.removeFromBottom (16.0f);
        materials::drawMeter (g, cell, palette, b.level, b.hold);
        materials::drawEngravedText (g, b.label, labelRow, fonts::controlLabel (9.0f),
                                     palette.slate300, juce::Justification::centred);
    }
}

//==============================================================================
void GalleryView::paintTypography (juce::Graphics& g, juce::Rectangle<float> area)
{
    area = heading (g, area, "TYPOGRAPHY");

    auto rowFor = [&] (float h) { auto r = area.removeFromTop (h); area.removeFromTop (6.0f); return r; };

    // The five roles of design §3, each drawn in its own treatment.
    materials::drawEngravedText (g, u8 ("BRAND WORDMARK · CHAKRA PETCH 600"), rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    {
        auto r = rowFor (26.0f);
        const auto f = fonts::brand (20.0f);
        const auto openW = juce::GlyphArrangement::getStringWidth (f, "open");

        materials::drawEngravedText (g, "open", r.withWidth (openW), f, palette.slate100,
                                     juce::Justification::centredLeft);
        materials::drawIlluminatedText (g, "Mix", r.withTrimmedLeft (openW), f,
                                        palette.copperBright, juce::Justification::centredLeft);
    }

    materials::drawEngravedText (g, u8 ("SECTION HEADER · INTER TIGHT 600 · 0.18EM"), rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    materials::drawEngravedText (g, u8 ("ANALYZE · SPECTRUM"), rowFor (16.0f),
                                 fonts::sectionHeader (12.0f), palette.slate300,
                                 juce::Justification::centredLeft);

    materials::drawEngravedText (g, u8 ("CONTROL LABEL · INTER TIGHT 500 · 0.14EM"), rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    materials::drawEngravedText (g, "SLOPE   SMOOTH   RANGE", rowFor (14.0f),
                                 fonts::controlLabel (10.0f), palette.slate300,
                                 juce::Justification::centredLeft);

    materials::drawEngravedText (g, u8 ("READOUT · JETBRAINS MONO 500 · TABULAR"), rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    {
        // Illuminated, on a recessed field - the house treatment for values.
        auto r = rowFor (24.0f);
        materials::drawWell (g, r, palette, radius::control);
        materials::drawIlluminatedText (g, "-14.2  -1.0  8.4", r.reduced (8.0f, 0.0f),
                                        fonts::readout (13.0f), palette.copper,
                                        juce::Justification::centredLeft);
    }

    materials::drawEngravedText (g, u8 ("BODY · INTER 400"), rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    materials::drawEngravedText (g, "Drop an audio file to compare against.", rowFor (16.0f),
                                 fonts::body (12.0f), palette.slate100,
                                 juce::Justification::centredLeft);

    area.removeFromTop (6.0f);

    // The two treatments, side by side, so the difference is checkable.
    materials::drawEngravedText (g, "ENGRAVED (LABELS)   VS   ILLUMINATED (VALUES)", rowFor (12.0f),
                                 fonts::controlLabel (9.0f), palette.slate300,
                                 juce::Justification::centredLeft);
    {
        auto r = rowFor (24.0f);
        auto left  = r.removeFromLeft (r.getWidth() * 0.5f);

        materials::drawEngravedText (g, "TILT", left, fonts::sectionHeader (14.0f),
                                     palette.slate300, juce::Justification::centredLeft);
        materials::drawIlluminatedText (g, "+1.5 dB", r, fonts::readout (14.0f),
                                        palette.copper, juce::Justification::centredLeft);
    }
}

//==============================================================================
void GalleryView::paintColourTokens (juce::Graphics& g, juce::Rectangle<float> area)
{
    area = heading (g, area, u8 ("COLOUR TOKENS · DARK"));

    const struct { juce::Colour colour; const char* name; } tokens[]
    {
        { palette.copper,          "COPPER"        },
        { palette.copperBright,    "COPPER BRIGHT" },
        { palette.copperDeep,      "COPPER DEEP"   },
        { palette.ember,           "EMBER"         },
        { palette.graphite900,     "GRAPHITE 900"  },
        { palette.graphite800,     "GRAPHITE 800"  },
        { palette.graphite700,     "GRAPHITE 700"  },
        { palette.graphite600,     "GRAPHITE 600"  },
        { palette.graphite500,     "GRAPHITE 500"  },
        { palette.slate300,        "SLATE 300"     },
        { palette.slate100,        "SLATE 100"     },
        { palette.dataPrimary,     "DATA PRIMARY"  },
        { palette.dataReference,   "DATA REF"      },
        { palette.dataTertiary,    "DATA TERTIARY" },
        { palette.correlationOk,   "CORR OK"       },
        { palette.correlationWarn, "CORR WARN"     },
        { palette.grid,            "GRID"          },
        { palette.gridMajor,       "GRID MAJOR"    }
    };

    constexpr int columns = 2;
    const auto cellW = area.getWidth() / (float) columns;
    const auto cellH = 26.0f;

    int index = 0;

    for (const auto& t : tokens)
    {
        const auto col = index % columns;
        const auto rowIndex = index / columns;

        juce::Rectangle<float> cell { area.getX() + (float) col * cellW,
                                      area.getY() + (float) rowIndex * cellH,
                                      cellW, cellH };
        ++index;

        auto swatch = cell.removeFromLeft (26.0f).reduced (2.0f, 4.0f);

        g.setColour (t.colour);
        g.fillRoundedRectangle (swatch, 3.0f);

        // The material hairline is too faint to bound a near-black swatch on a
        // near-black chassis; the graphite tokens would read as empty holes.
        // This border exists to make the catalogue legible and is not itself
        // part of the design system.
        g.setColour (palette.slate300.withAlpha (0.35f));
        g.drawRoundedRectangle (swatch, 3.0f, 1.0f);

        materials::drawEngravedText (g, t.name, cell.withTrimmedLeft (6.0f),
                                     fonts::controlLabel (9.0f), palette.slate300,
                                     juce::Justification::centredLeft);
    }
}

} // namespace omix
