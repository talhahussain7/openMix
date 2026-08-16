#include "ChassisPainter.h"

#include "Fonts.h"
#include "IconPaths.h"
#include "Materials.h"

namespace
{
    juce::String lufsText (float value)
    {
        return value > omix::LoudnessEngine::silence ? juce::String (value, 1) : juce::String ("--.-");
    }

    juce::String dbText (float value)
    {
        return value > -100.0f ? juce::String (value, 1) : juce::String ("--.-");
    }
}

void ChassisPainter::paintHeader (juce::Graphics& g, bool bypassed,
                                  std::array<bool, 3> scopeEngaged) const
{
    auto header = rects.headerArea.toFloat();

    omix::materials::drawPanel (g, header, palette);

    // The hairline copper underline of design §5.
    g.setColour (palette.copper.withAlpha (0.35f));
    g.fillRect (header.getX(), header.getBottom() - 1.0f, header.getWidth(), 1.0f);

    auto row = header.reduced (pxf (14.0f), 0.0f);

    const auto brandFont = omix::fonts::brand (pxf (25.0f));
    const auto openWidth = juce::GlyphArrangement::getStringWidth (brandFont, "open");

    omix::materials::drawEngravedText (g, "open", row.removeFromLeft (openWidth),
                                       brandFont, palette.slate100,
                                       juce::Justification::centredLeft);

    omix::materials::drawIlluminatedText (g, "Mix", row.removeFromLeft (pxf (54.0f)),
                                          brandFont, palette.copperBright,
                                          juce::Justification::centredLeft);

    omix::materials::drawEngravedText (g, "v" JucePlugin_VersionString,
                                       header.removeFromRight (pxf (60.0f)).reduced (pxf (14.0f), 0.0f),
                                       omix::fonts::controlLabel (pxf (9.0f)), palette.slate300,
                                       juce::Justification::centredRight);

    paintViewButtons (g, false, bypassed, scopeEngaged);
}

void ChassisPainter::paintCompactHeader (juce::Graphics& g, bool bypassed) const
{
    auto header = rects.headerArea.toFloat();

    omix::materials::drawPanel (g, header, palette);

    g.setColour (palette.copper.withAlpha (0.35f));
    g.fillRect (header.getX(), header.getBottom() - 1.0f, header.getWidth(), 1.0f);

    auto row = header.reduced (pxf (10.0f), 0.0f);

    const auto brandFont = omix::fonts::brand (pxf (16.0f));
    const auto openWidth = juce::GlyphArrangement::getStringWidth (brandFont, "open");

    omix::materials::drawEngravedText (g, "open", row.removeFromLeft (openWidth),
                                       brandFont, palette.slate100, juce::Justification::centredLeft);
    omix::materials::drawIlluminatedText (g, "Mix", row.removeFromLeft (pxf (36.0f)),
                                          brandFont, palette.copperBright, juce::Justification::centredLeft);

    paintViewButtons (g, true, bypassed, {});
}

void ChassisPainter::paintViewButtons (juce::Graphics& g, bool compactMode, bool bypassed,
                                       std::array<bool, 3> scopeEngaged) const
{
    const auto drawToggle = [&] (juce::Rectangle<int> area, const juce::String& text, bool engaged)
    {
        if (area.isEmpty())
            return;

        auto bounds = area.toFloat();
        omix::materials::drawButton (g, bounds, palette, engaged, false, false, radiusFor (omix::radius::control));

        if (engaged)
            omix::materials::drawIlluminatedText (g, text, bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                                  palette.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, text, bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                               palette.slate300, juce::Justification::centred);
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
        omix::materials::drawButton (g, bounds, palette, engaged, false, false, radiusFor (omix::radius::control));

        // Engaged fills the button with copper; copperBright on top of that
        // read as nearly the same colour as the fill. graphite900 is the same
        // dark-on-copper convention drawButton's other engaged-state labels
        // already use (BYPASS, loop cells, LUFS MATCH).
        omix::icons::draw (g, icon, bounds, engaged ? palette.graphite900 : palette.slate100, 0.62f);
    };

    // Compact drops everything but the way back out.
    if (! compactMode)
    {
        const char* scopeLabels[] { "SPECTR", "WAVE", "VECTOR" };

        for (size_t i = 0; i < rects.scopeButtonAreas.size(); ++i)
            drawToggle (rects.scopeButtonAreas[i], scopeLabels[i], scopeEngaged[i]);

        // FULL moved into each scope's own frame (its expand button, top-right
        // corner) so the control sits on what it acts on.
    }

    // COMPACT and its inverse share one button, so the glyph has to say which
    // way it will go: minimize on the way into the vertical strip, maximize on
    // the way back out. The old text form could not fit "COMPACT" and "FULL
    // VIEW" in the same box and clipped the longer one.
    drawIconToggle (rects.compactButtonArea,
                    compactMode ? omix::icons::Icon::maximize : omix::icons::Icon::minimize,
                    compactMode);

    // BYPASS keeps its word. A power glyph is the honest icon for it, but on a
    // control that silently takes the whole analyser out of circuit, "is that
    // power or standby or the plugin's own on/off?" is a question the user
    // should never have to ask mid-session - so this one stays text.
    if (! rects.bypassButtonArea.isEmpty())
    {
        auto bounds = rects.bypassButtonArea.toFloat();

        // Red-filled when engaged, not the usual copper (mock html line 860:
        // #E2543A -> #8E2C18, "you're hearing raw passthrough"). correlationWarn
        // is already that exact #E2543A - reused rather than adding a colour
        // that would only ever be this one button's.
        omix::materials::drawButton (g, bounds, palette, bypassed, false, false,
                                     radiusFor (omix::radius::control),
                                     bypassed ? palette.correlationWarn : juce::Colour());

        // Dark text on the lit red face, same as every other engaged toggle's
        // dark-on-lit label (mock byp.fg: #140D07).
        if (bypassed)
            omix::materials::drawIlluminatedText (g, "BYPASS", bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                                  palette.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, "BYPASS", bounds, omix::fonts::controlLabel (pxf (10.0f)),
                                               palette.slate300, juce::Justification::centred);
    }
}

void ChassisPainter::paintFooter (juce::Graphics& g, const ChassisFooterState& state,
                                  const omix::AnalysisEngine::Snapshot& meterSnapshot) const
{
    omix::materials::drawPanel (g, rects.footerArea.toFloat(), palette);

    //== Reference slot ========================================================
    {
        auto field = rects.sourceFieldArea.toFloat();
        omix::materials::drawWell (g, field, palette, radiusFor (omix::radius::well));

        // A file hovering over the window is an offer; the slot says so before
        // the user lets go.
        g.setColour (state.fileDragActive ? palette.copperBright : palette.copper.withAlpha (0.45f));
        g.drawRoundedRectangle (field.reduced (0.5f), radiusFor (omix::radius::well),
                                state.fileDragActive ? 2.0f : 1.0f);

        // What you are hearing, in the mock's position: the clip name when the
        // reference is monitored, your mix when it is not, and the invitation
        // when there is nothing to compare against yet.
        const auto text = ! state.referenceLoaded ? juce::String ("DROP REFERENCE")
                        : state.referenceSelected ? state.referenceName
                                                  : juce::String ("YOUR MIX");

        // Orange (copper) for the mix side, amber (dataReference) for the
        // reference side, matching the A/B switch's own side colouring.
        const auto sideColour = state.referenceLoaded
                                     ? (state.referenceSelected ? palette.dataReference : palette.copper)
                                     : palette.slate300;

        omix::materials::drawIlluminatedText (g, text, field.reduced (pxf (10.0f), 0.0f),
                                              omix::fonts::readout (pxf (11.0f)),
                                              sideColour,
                                              juce::Justification::centredLeft,
                                              state.referenceLoaded ? 1.0f : 0.0f);
    }

    {
        // I / II / III / IV select which loop region the waveform pane below
        // shows and edits.
        const char* labels[] { "I", "II", "III", "IV" };

        for (int i = 0; i < (int) rects.loopCellAreas.size(); ++i)
        {
            auto cell = rects.loopCellAreas[(size_t) i].toFloat();
            const auto engaged = i == state.selectedLoop;

            omix::materials::drawButton (g, cell, palette, engaged, false, false, radiusFor (omix::radius::control));

            // No playhead (standalone / offline render): bar alignment can't
            // mean anything, so the controls that pick a bar-stored loop
            // point grey out rather than pretend to still work (spec §4).
            if (engaged)
                omix::materials::drawIlluminatedText (g, labels[i], cell, omix::fonts::brand (pxf (12.0f)),
                                                      state.hasPlayhead ? palette.graphite900 : palette.graphite900.withAlpha (omix::alpha::dimmedNoPlayhead),
                                                      juce::Justification::centred);
            else
                omix::materials::drawEngravedText (g, labels[i], cell, omix::fonts::brand (pxf (12.0f)),
                                                   state.hasPlayhead ? palette.slate300 : palette.slate300.withAlpha (omix::alpha::dimmedNoPlayhead),
                                                   juce::Justification::centred);
        }

        // LINK: analyse the reference alongside the mix. Engaged is the loud
        // state here because it is what puts a second curve on the scope.
        auto link = rects.linkButtonArea.toFloat();
        omix::materials::drawButton (g, link, palette, state.linkEnabled, false, false, radiusFor (omix::radius::control));

        // A real link glyph rather than the ⇄ arrows: those read as "swap",
        // which is what A/B does, and this button is the opposite - it puts
        // both curves on screen at once.
        omix::icons::draw (g, omix::icons::Icon::link, link,
                           state.linkEnabled ? palette.graphite900 : palette.slate300, 0.6f);

        // LINK's alignment pass failed to find a confident match: spectrum
        // linking above still ran, but playback isn't following the
        // transport - a small warn-colored dot says so without a second
        // control to remember, same "additive, not a separate readout"
        // spirit as the rest of LINK.
        if (state.linkEnabled && state.alignmentFailed)
        {
            const auto dot = link.removeFromTop (link.getHeight() * 0.34f).removeFromRight (link.getWidth() * 0.34f);
            g.setColour (palette.correlationWarn);
            g.fillEllipse (dot.reduced (dot.getWidth() * 0.15f));
        }
    }

    //== Analyzer trims ========================================================
    // SMOOTH, RANGE and AVG WIN are live drags; trimKnobAreas is computed once
    // in ChassisLayout so this paint and mouseDown/mouseDrag agree on where
    // they are. TILT was removed (it never had an engine parameter - the
    // slope toolbar in the analyzer already owns tilt).
    {
        const struct { const char* label; juce::String value; float proportion; } trims[]
        {
            { "SMOOTH",  omix::SpectrumEngine::smoothOctaveLabel (state.smoothProportion), state.smoothProportion },
            { "RANGE",   juce::String (juce::roundToInt (omix::SpectrumEngine::rangeDbFor (state.rangeProportion))) + " dB", state.rangeProportion },
            { "AVG WIN", juce::String (omix::SpectrumEngine::averageWindowSecondsFor (state.avgWinProportion), 1) + " s", state.avgWinProportion }
        };

        for (size_t i = 0; i < std::size (trims); ++i)
        {
            const auto& trim = trims[i];
            auto group = rects.trimKnobAreas[i].toFloat();

            // 48 rather than 38: these are drag targets, and at the default
            // window size a 38 mock-px knob lands at 30 real px - small for a
            // control you nudge by feel while listening. This is also the only
            // knob in the plugin, so there is room to give it presence.
            const auto knobSize = pxf (48.0f);
            auto knob = group.removeFromLeft (knobSize).withSizeKeepingCentre (knobSize, knobSize);
            omix::materials::drawKnob (g, knob, palette, trim.proportion);

            group.removeFromLeft (pxf (10.0f));   // knob-to-label gap, was folded into the text inset

            // Label over value, with a gap: the two used to share a 32 px box
            // split 14/18, which put the value's cap-height straight under the
            // label's baseline.
            auto text = group.withSizeKeepingCentre (group.getWidth(), pxf (38.0f));
            omix::materials::drawEngravedText (g, trim.label, text.removeFromTop (pxf (14.0f)),
                                               omix::fonts::controlLabel (pxf (9.5f)), palette.slate300,
                                               juce::Justification::centredLeft);
            text.removeFromTop (pxf (4.0f));
            omix::materials::drawIlluminatedText (g, trim.value, text.removeFromTop (pxf (16.0f)),
                                                  omix::fonts::readout (pxf (12.0f)), palette.copper,
                                                  juce::Justification::centredLeft);
        }
    }

    paintLoudnessReadouts (g, rects.readoutArea.toFloat(), 5, meterSnapshot.loudness);

    //== Reference gain / sample-rate note =====================================
    if (state.referenceLoaded || state.referenceMessage.isNotEmpty())
    {
        auto note = juce::Rectangle<float> (rects.abSwitchArea.getX(), (float) rects.footerArea.getBottom() - pxf (16.0f),
                                            (float) (rects.readoutArea.getX() - rects.abSwitchArea.getX()), pxf (12.0f));

        const auto text = state.referenceLoaded
                            ? "GAIN " + juce::String (state.referenceGainDb, 1) + " dB"
                                  + (state.referenceMessage.isEmpty() ? juce::String()
                                                                      : "   " + state.referenceMessage)
                            : state.referenceMessage;

        omix::materials::drawEngravedText (g, text, note, omix::fonts::readout (pxf (9.0f)),
                                           palette.slate300, juce::Justification::centredRight);
    }
}

void ChassisPainter::paintLoudnessReadouts (juce::Graphics& g, juce::Rectangle<float> area, int columns,
                                            const omix::LoudnessEngine::Result& loud) const
{
    if (area.isEmpty())
        return;

    const struct { const char* label; juce::String value; juce::Colour colour; } readouts[]
    {
        { "PEAK",      dbText (loud.samplePeakDb),     palette.copper        },
        { "TRUE PEAK", dbText (loud.truePeakDb),       palette.dataTertiary  },
        { "LUFS S",    lufsText (loud.shortTermLufs),  palette.copper        },
        { "LUFS I",    lufsText (loud.integratedLufs), palette.copper        },
        { "PLR",       juce::String (loud.plr, 1),     palette.correlationOk }
    };

    // One row in the footer, a grid in compact - the figures are the same, only
    // the shape of the space they are given differs.
    if (columns >= (int) std::size (readouts))
    {
        auto well = area.withSizeKeepingCentre (area.getWidth(), pxf (58.0f));
        omix::materials::drawWell (g, well, palette, radiusFor (omix::radius::well));

        auto row = well.reduced (pxf (4.0f), pxf (9.0f));
        const auto cellWidth = row.getWidth() / (float) std::size (readouts);

        for (const auto& r : readouts)
        {
            // 10 px of side inset, not 14: five cells in one well were each
            // giving up 28 px to padding, which is what pushed "TRUE PEAK"
            // into wrapping distance of its own cell edge.
            auto cell = row.removeFromLeft (cellWidth).reduced (pxf (10.0f), 0.0f);

            omix::materials::drawEngravedText (g, r.label, cell.removeFromTop (pxf (12.0f)),
                                               omix::fonts::controlLabel (pxf (9.5f)), palette.slate300,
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

        omix::materials::drawWell (g, cell, palette, radiusFor (omix::radius::control));

        auto text = cell.reduced (pxf (8.0f), pxf (4.0f));
        omix::materials::drawEngravedText (g, readouts[i].label, text.removeFromTop (pxf (11.0f)),
                                           omix::fonts::controlLabel (pxf (9.0f)), palette.slate300,
                                           juce::Justification::centredLeft);
        omix::materials::drawIlluminatedText (g, readouts[i].value, text,
                                              omix::fonts::readout (pxf (13.0f)), readouts[i].colour,
                                              juce::Justification::centredLeft);
    }
}

void ChassisPainter::paintMeterRail (juce::Graphics& g, const omix::AnalysisEngine::Snapshot& meterSnapshot,
                                     bool bypassed) const
{
    // FULL takes the rail's rectangle away entirely; nothing to draw.
    if (rects.meterRailArea.isEmpty())
        return;

    // Bypassed: same desaturate-and-dim the mock applies to the whole
    // workspace (html bypassFilter).
    const auto pal = bypassed ? palette.bypassedDim() : palette;

    omix::materials::drawPanel (g, rects.meterRailArea.toFloat(), pal);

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

    drawColumn (rects.inputMeterArea,  "IN",  meterSnapshot.inputLevelDb,  meterSnapshot.inputHoldDb,  true);
    drawColumn (rects.outputMeterArea, "OUT", meterSnapshot.outputLevelDb, meterSnapshot.outputHoldDb, false);
}
