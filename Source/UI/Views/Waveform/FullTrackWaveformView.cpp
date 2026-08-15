#include "FullTrackWaveformView.h"

#include "Fonts.h"
#include "Materials.h"

namespace omix
{

namespace
{
    // The footer's own I / II / III / IV labels (PluginEditor's loop-point
    // buttons) - kept in step here so the label on the region matches the
    // button that selected it.
    const char* romanFor (int index)
    {
        static const char* const romans[] { "I", "II", "III", "IV" };
        return romans[(size_t) juce::jlimit (0, 3, index)];
    }

    // "1:42.3" - the mock's own time format (docs/openMix Plugin.dc.html,
    // the WAVEFORM / TIME pane).
    juce::String formatTime (double seconds)
    {
        if (seconds < 0.0)
            return "-:--.-";

        const auto totalTenths = (juce::int64) std::llround (seconds * 10.0);
        const auto minutes = totalTenths / 600;
        const auto secs    = (totalTenths / 10) % 60;
        const auto tenths  = totalTenths % 10;

        return juce::String (minutes) + ":" + juce::String (secs).paddedLeft ('0', 2)
                 + "." + juce::String (tenths);
    }

    // A region has to keep some minimum, audible length - short enough that
    // it never gets in the way of a real edit, long enough that the two
    // handles can't be dragged past each other into a degenerate loop.
    constexpr double minimumRegionSeconds = 0.05;
}

//==============================================================================
double FullTrackWaveformView::xToSeconds (float x) const noexcept
{
    if (waveform == nullptr || waveform->lengthSeconds <= 0.0 || plotArea.getWidth() <= 0)
        return 0.0;

    const auto proportion = (x - (float) plotArea.getX()) / (float) plotArea.getWidth();
    return juce::jlimit (0.0, waveform->lengthSeconds, (double) proportion * waveform->lengthSeconds);
}

float FullTrackWaveformView::secondsToX (double seconds) const noexcept
{
    if (waveform == nullptr || waveform->lengthSeconds <= 0.0)
        return (float) plotArea.getX();

    const auto proportion = seconds / waveform->lengthSeconds;
    return (float) plotArea.getX() + (float) proportion * (float) plotArea.getWidth();
}

FullTrackWaveformView::Drag FullTrackWaveformView::hitTest (juce::Point<int> p) const
{
    if (waveform == nullptr)
        return Drag::none;

    const auto region = loopRegions.get (loopRegions.getSelected());
    if (! region.isSet)
        return Drag::none;

    const auto startX = secondsToX (region.startSeconds);
    const auto endX   = secondsToX (region.endSeconds);
    const auto tolerance = handleWidth;   // a little slack either side of the drawn handle

    if (std::abs ((float) p.x - startX) <= tolerance)
        return Drag::start;

    if (std::abs ((float) p.x - endX) <= tolerance)
        return Drag::end;

    if ((float) p.x > startX && (float) p.x < endX && plotArea.contains (p))
        return Drag::whole;

    return Drag::none;
}

//==============================================================================
void FullTrackWaveformView::mouseDown (const juce::MouseEvent& e)
{
    if (noteArea.contains (e.getPosition()))
    {
        startEditingNote();
        return;
    }

    const auto hit = hitTest (e.getPosition());

    if (hit == Drag::none)
        return;

    // A handle grab resizes by default; shift always means "move the whole
    // region", whichever part of it you happened to grab (ticket).
    dragging = e.mods.isShiftDown() ? Drag::whole : hit;

    dragStartRegion = loopRegions.get (loopRegions.getSelected());
    dragStartSeconds = xToSeconds ((float) e.position.x);

    loopRegions.beginGesture (dragging == Drag::whole ? "Move loop region" : "Resize loop region");
}

void FullTrackWaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Drag::none || waveform == nullptr)
        return;

    const auto deltaSeconds = xToSeconds ((float) e.position.x) - dragStartSeconds;
    auto region = dragStartRegion;

    if (dragging == Drag::start)
    {
        region.startSeconds = juce::jlimit (0.0, dragStartRegion.endSeconds - minimumRegionSeconds,
                                            dragStartRegion.startSeconds + deltaSeconds);
    }
    else if (dragging == Drag::end)
    {
        region.endSeconds = juce::jlimit (dragStartRegion.startSeconds + minimumRegionSeconds,
                                          waveform->lengthSeconds, dragStartRegion.endSeconds + deltaSeconds);
    }
    else if (dragging == Drag::whole)
    {
        const auto length = dragStartRegion.lengthSeconds();
        const auto shifted = juce::jlimit (0.0, waveform->lengthSeconds - length,
                                           dragStartRegion.startSeconds + deltaSeconds);
        region.startSeconds = shifted;
        region.endSeconds = shifted + length;
    }

    region.isSet = true;
    loopRegions.setRegion (loopRegions.getSelected(), region);
}

void FullTrackWaveformView::mouseUp (const juce::MouseEvent&)
{
    if (dragging != Drag::none)
        loopRegions.endGesture();

    dragging = Drag::none;
}

void FullTrackWaveformView::startEditingNote()
{
    const auto region = loopRegions.get (loopRegions.getSelected());
    noteEditor.setText (region.note, juce::dontSendNotification);
    noteEditor.setBounds (noteArea.reduced (2));
    noteEditor.setVisible (true);
    noteEditor.grabKeyboardFocus();
}

void FullTrackWaveformView::commitNote()
{
    if (! noteEditor.isVisible())
        return;

    loopRegions.setNote (loopRegions.getSelected(), noteEditor.getText());
    noteEditor.setVisible (false);
    repaint (noteArea);
}

void FullTrackWaveformView::mouseMove (const juce::MouseEvent& e)
{
    const auto hit = hitTest (e.getPosition());
    setMouseCursor (hit == Drag::start || hit == Drag::end ? juce::MouseCursor::LeftRightResizeCursor
                    : hit == Drag::whole                   ? juce::MouseCursor::DraggingHandCursor
                                                             : juce::MouseCursor::NormalCursor);
}

//==============================================================================
void FullTrackWaveformView::paint (juce::Graphics& g)
{
    materials::drawPanel (g, getLocalBounds().toFloat(), palette);

    {
        auto header = headerArea.toFloat();

        materials::drawEngravedText (g, "WAVEFORM / TIME", header, fonts::sectionHeader (10.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        auto readouts = header;
        readouts.removeFromLeft (140.0f);

        const auto elapsed = waveform != nullptr ? formatTime (player.getActivePlayheadSeconds()) : juce::String ("-:--.-");
        const auto total   = waveform != nullptr ? formatTime (waveform->lengthSeconds) : juce::String ("-:--.-");

        materials::drawIlluminatedText (g, elapsed, readouts.removeFromLeft (50.0f), fonts::readout (11.0f),
                                        palette.copper, juce::Justification::centredLeft);
        materials::drawEngravedText (g, "/ " + total, readouts, fonts::readout (10.0f),
                                     palette.slate300, juce::Justification::centredLeft);
    }

    materials::drawWell (g, wellArea.toFloat(), palette);

    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (wellArea.reduced (1));

    if (waveform == nullptr || waveform->lengthSeconds <= 0.0)
    {
        materials::drawEngravedText (g, "ANALYZING REFERENCE...", plotArea.toFloat(), fonts::readout (11.0f),
                                     palette.slate300, juce::Justification::centred);
        return;
    }

    const auto region = loopRegions.get (loopRegions.getSelected());

    // Loop region shading, behind everything else - the mock's own layering.
    if (region.isSet)
    {
        const auto startX = secondsToX (region.startSeconds);
        const auto endX   = secondsToX (region.endSeconds);

        g.setColour (palette.copper.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (startX, (float) plotArea.getY(), endX - startX, (float) plotArea.getHeight()));
    }

    // Centre line, the same zero-crossing hairline the oscilloscope draws.
    {
        const auto y = (float) plotArea.getCentreY();
        g.setColour (palette.grid);
        g.drawLine (plotArea.getX(), y, plotArea.getRight(), y, 1.0f);
    }

    // Waveform: reduced to exactly the plot's pixel width, so this is the one
    // place per paint that touches the pyramid, and it is O(width). The
    // range is always the whole track, so the result only changes when the
    // clip or the width changes - not on every paint, which the playhead's
    // 30 Hz timer would otherwise trigger even while paused.
    const auto numPixels = juce::jmax (1, plotArea.getWidth());

    if (waveform.get() != reducedForWaveform || numPixels != reducedForWidth)
    {
        waveform->reduceTo (0.0, waveform->lengthSeconds, numPixels, reduced);
        reducedForWaveform = waveform.get();
        reducedForWidth = numPixels;
    }

    const auto playheadX = secondsToX (player.getActivePlayheadSeconds());
    const auto centre = (float) plotArea.getCentreY();
    const auto halfHeight = (float) plotArea.getHeight() * 0.5f;

    for (int i = 0; i < numPixels; ++i)
    {
        const auto x = (float) plotArea.getX() + (float) i;
        const auto& bin = reduced[(size_t) i];

        const auto top    = centre - juce::jlimit (0.0f, 1.0f, bin.hi) * halfHeight;
        const auto bottom = centre - juce::jlimit (-1.0f, 0.0f, bin.lo) * halfHeight;

        // Played material reads brighter than what's still ahead of the
        // playhead - the mock's own convention for this pane.
        g.setColour (x <= playheadX ? palette.copperBright : palette.buttonEngagedBottom);
        g.fillRect (juce::Rectangle<float> (x, top, 1.0f, juce::jmax (1.0f, bottom - top)));
    }

    // Playhead.
    g.setColour (palette.dataTertiary);
    g.drawLine (playheadX, (float) plotArea.getY(), playheadX, (float) plotArea.getBottom(), 1.5f);

    // Loop handles and label.
    if (region.isSet)
    {
        const auto startX = secondsToX (region.startSeconds);
        const auto endX   = secondsToX (region.endSeconds);

        const auto drawHandle = [&] (float x)
        {
            auto bar = juce::Rectangle<float> (x - handleWidth * 0.5f, (float) plotArea.getY(),
                                               handleWidth, (float) plotArea.getHeight());
            g.setGradientFill ({ palette.buttonEngagedTop, bar.getX(), bar.getY(),
                                 palette.buttonEngagedBottom, bar.getX(), bar.getBottom(), false });
            g.fillRoundedRectangle (bar, 2.0f);
        };

        drawHandle (startX);
        drawHandle (endX);

        // Bar position is canonical whenever the host gives us a playhead
        // (spec §4); with none, seconds is all there is to show.
        const auto position = loopRegions.hasPlayhead()
                                 ? "BAR " + juce::String (region.startBar + 1.0, 1) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + juce::String (region.endBar + 1.0, 1)
                                 : formatTime (region.startSeconds) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + formatTime (region.endSeconds);

        const auto label = "LOOP " + juce::String (romanFor (loopRegions.getSelected())) + " " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " " + position;

        materials::drawIlluminatedText (g, label,
                                        juce::Rectangle<float> (startX + handleWidth, (float) plotArea.getY() + 4.0f, 260.0f, 12.0f),
                                        fonts::readout (9.0f), palette.ember, juce::Justification::centredLeft);
    }

    // NOTE row - pinned text per loop point (spec §4, "Transport sync and
    // bar-aligned loops"). Hidden while the inline editor is up, since that
    // sits right on top of it.
    if (! noteEditor.isVisible())
    {
        auto note = noteArea.toFloat();
        materials::drawWell (g, note, palette, radius::control);

        auto area = note.reduced (10.0f, 0.0f);

        materials::drawEngravedText (g, "NOTE " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " LOOP " + romanFor (loopRegions.getSelected()),
                                     area.removeFromLeft (110.0f), fonts::controlLabel (9.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        const auto noteText = region.note.isNotEmpty() ? region.note : juce::String ("Click to add a note");
        materials::drawIlluminatedText (g, noteText, area, fonts::readout (10.0f),
                                        region.note.isNotEmpty() ? palette.copper : palette.slate300,
                                        juce::Justification::centredLeft);
    }

    // CREST / DR.
    {
        auto crest = crestArea.toFloat();
        materials::drawWell (g, crest, palette, radius::control);

        auto text = crest.reduced (10.0f, 4.0f);
        materials::drawEngravedText (g, "CREST / DR", text.removeFromTop (text.getHeight() * 0.45f),
                                     fonts::controlLabel (9.0f), palette.slate300, juce::Justification::centredLeft);

        const auto value = waveform->dynamicRange >= 0
                              ? juce::String (waveform->crestDb, 1) + " dB " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " DR " + juce::String (waveform->dynamicRange)
                              : juce::String ("--");

        materials::drawIlluminatedText (g, value, text, fonts::readout (11.0f), palette.copper, juce::Justification::centredLeft);
    }
}

void FullTrackWaveformView::resized()
{
    auto content = getLocalBounds().reduced (12, 8);

    headerArea = content.removeFromTop (14);
    content.removeFromTop (8);

    // The well fills everything left of the header - NOTE/CREST used to be
    // carved out of it as a separate bottom row, which left the panel's own
    // reserved height well short of the well's actual bottom edge whenever
    // the container was taller than that fixed row needed (the promoted
    // centre slot especially). They read fine as an inset strip along the
    // well's own bottom edge instead, the same way the LOOP/BAR label
    // already overlays the well's top edge.
    wellArea = content;
    plotArea = wellArea.reduced (6, 8);

    auto bottomRow = wellArea.reduced (10, 8).removeFromBottom (30);
    crestArea = bottomRow.removeFromRight (128);
    bottomRow.removeFromRight (8);
    noteArea = bottomRow;
}

} // namespace omix
