#include "BandSoloView.h"

#include "Fonts.h"
#include "Materials.h"

namespace omix
{

BandSoloView::BandSoloView (const Palette& p, BandIsolation& bandIsolationIn)
    : livePalette (p), palette (p), bandIsolation (bandIsolationIn)
{
    setWantsKeyboardFocus (false);   // hotkeys 1-8 are the editor's, not this view's

    bandIsolation.onChanged = [this] { repaint(); };
}

BandSoloView::~BandSoloView()
{
    bandIsolation.onChanged = nullptr;
}

float BandSoloView::xForHz (float hz) noexcept
{
    hz = juce::jlimit (stripLoHz, stripHiHz, hz);
    return std::log10 (hz / stripLoHz) / std::log10 (stripHiHz / stripLoHz);
}

float BandSoloView::hzForX (float x) noexcept
{
    x = juce::jlimit (0.0f, 1.0f, x);
    return stripLoHz * std::pow (stripHiHz / stripLoHz, x);
}

juce::String BandSoloView::shortLabel (int bandIndex) const
{
    const auto hz = bandIsolation.getRange (bandIndex).loHz;

    if (bandIndex == 0)
        return "SUB";
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz < 10000.0f ? 1 : 0) + "k";
    return juce::String ((int) hz);
}

void BandSoloView::resized()
{
    // The panel is sized by the editor in scaled mock pixels, so every number
    // here is a proportion of the height it actually got. The old layout was
    // fixed at 8 + 16 + 46 + 22 + 8 = 100 px, and the panel is 97 px at the
    // default window size: the strip overlapped the buttons, which is the
    // "congested" read. Header and strip now take a fixed share and the button
    // row takes whatever is left, so the panel cannot overflow at any scale.
    auto area = getLocalBounds().toFloat();

    if (area.isEmpty())
        return;

    const auto h = area.getHeight();
    const auto padY = juce::jmax (6.0f, h * 0.075f);
    const auto padX = juce::jmax (8.0f, h * 0.09f);

    area = area.reduced (padX, padY);

    headerArea = area.removeFromTop (juce::jmax (11.0f, h * 0.13f));
    area.removeFromTop (juce::jmax (6.0f, h * 0.07f));   // header-to-buttons breathing room

    strip = area.removeFromBottom (juce::jmax (16.0f, h * 0.19f));
    area.removeFromTop (juce::jmax (7.0f, h * 0.08f));   // buttons-to-strip gap, the tightest one before

    buttonRowArea = area;

    // 4 px between buttons rather than 3: eight numbered targets in a row need
    // a visible seam or they read as one segmented bar.
    auto row = buttonRowArea;
    const auto gap = juce::jmax (3.0f, padX * 0.4f);
    const auto w = (row.getWidth() - gap * (BandIsolation::numBands - 1)) / (float) BandIsolation::numBands;

    for (int i = 0; i < BandIsolation::numBands; ++i)
    {
        buttonAreas[(size_t) i] = row.removeFromLeft (w);
        row.removeFromLeft (gap);
    }

    headerFontHeight = juce::jlimit (9.0f, 13.0f, headerArea.getHeight() * 0.82f);
    numberFontHeight = juce::jlimit (11.0f, 20.0f, buttonRowArea.getHeight() * 0.42f);
    labelFontHeight  = juce::jlimit (8.0f, 12.0f, buttonRowArea.getHeight() * 0.24f);
}

int BandSoloView::buttonHitTest (juce::Point<float> local) const
{
    for (int i = 0; i < BandIsolation::numBands; ++i)
        if (buttonAreas[(size_t) i].contains (local))
            return i;
    return -1;
}

int BandSoloView::edgeHitTest (juce::Point<float> local) const
{
    if (! strip.contains (local))
        return -1;

    const auto range = bandIsolation.getRange (editingBand);
    const auto loX = strip.getX() + xForHz (range.loHz) * strip.getWidth();
    const auto hiX = strip.getX() + xForHz (range.hiHz) * strip.getWidth();
    constexpr float grab = 6.0f;

    if (std::abs (local.x - loX) <= grab)
        return 0;
    if (std::abs (local.x - hiX) <= grab)
        return 1;
    return -1;
}

void BandSoloView::mouseMove (const juce::MouseEvent& e)
{
    const auto edge = edgeHitTest (e.position);
    setMouseCursor (edge >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void BandSoloView::mouseDown (const juce::MouseEvent& e)
{
    if (const auto band = buttonHitTest (e.position); band >= 0)
    {
        editingBand = band;

        if (e.mods.isPopupMenu())
            showRangeEditor (band);
        else
            bandIsolation.toggleSolo (band);

        repaint();
        return;
    }

    if (const auto edge = edgeHitTest (e.position); edge >= 0)
    {
        draggingEdge = edge;
        bandIsolation.beginGesture ("Drag band " + juce::String (editingBand + 1) + " edge");
        dragGestureOpen = true;
    }
}

void BandSoloView::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingEdge < 0)
        return;

    if (strip.getWidth() <= 0.0f)
        return;

    const auto x = (e.position.x - strip.getX()) / strip.getWidth();
    const auto hz = hzForX (x);

    auto range = bandIsolation.getRange (editingBand);

    if (draggingEdge == 0)
        range.loHz = hz;
    else
        range.hiHz = hz;

    bandIsolation.setRange (editingBand, range);
}

void BandSoloView::mouseUp (const juce::MouseEvent&)
{
    if (dragGestureOpen)
    {
        bandIsolation.endGesture();
        dragGestureOpen = false;
    }

    draggingEdge = -1;
}

void BandSoloView::showRangeEditor (int bandIndex)
{
    const auto range = bandIsolation.getRange (bandIndex);

    auto* aw = new juce::AlertWindow ("Band " + juce::String (bandIndex + 1) + " range",
                                      "Low and high edges, in Hz.",
                                      juce::AlertWindow::NoIcon);
    aw->addTextEditor ("lo", juce::String (range.loHz, 0), "Low Hz");
    aw->addTextEditor ("hi", juce::String (range.hiHz, 0), "High Hz");
    aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    aw->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    aw->enterModalState (true, juce::ModalCallbackFunction::create ([this, aw, bandIndex] (int result)
    {
        std::unique_ptr<juce::AlertWindow> owned (aw);

        if (result != 1)
            return;

        const auto lo = owned->getTextEditor ("lo")->getText().getFloatValue();
        const auto hi = owned->getTextEditor ("hi")->getText().getFloatValue();

        bandIsolation.beginGesture ("Edit band " + juce::String (bandIndex + 1) + " range");
        bandIsolation.setRange (bandIndex, { lo, hi });
        bandIsolation.endGesture();

        editingBand = bandIndex;
        repaint();
    }), false);
}

void BandSoloView::paint (juce::Graphics& g)
{
    materials::drawPanel (g, getLocalBounds().toFloat(), palette);

    materials::drawEngravedText (g, "BAND SOLO", headerArea, fonts::sectionHeader (10.0f),
                                 palette.slate300, juce::Justification::centredLeft);

    const auto soloed = bandIsolation.getSoloedBand();

    for (int i = 0; i < BandIsolation::numBands; ++i)
    {
        const auto area = buttonAreas[(size_t) i];
        const auto engaged = soloed == i;
        const auto inaudible = soloed >= 0 && ! engaged;   // another band is soloed

        // Non-soloed bands recede visually while a solo is active, so the
        // audible band reads as the only "live" one (spec: dim, don't hide).
        if (inaudible)
            g.beginTransparencyLayer (alpha::dimmedNoPlayhead);

        materials::drawButton (g, area, palette, engaged);

        // The band number and its frequency label are two lines inside one
        // button, so they need a gap between them rather than a 60/40 split of
        // the raw box - at the default window size the digit's descender sat
        // straight on top of the "1k".
        auto textArea = area.reduced (2.0f, area.getHeight() * 0.1f);
        auto numberArea = textArea.removeFromTop (numberFontHeight);
        textArea.removeFromTop (juce::jmax (1.0f, area.getHeight() * 0.05f));

        materials::drawIlluminatedText (g, juce::String (i + 1), numberArea,
                                        fonts::sectionHeader (numberFontHeight).withHeight (numberFontHeight),
                                        engaged ? palette.graphite900 : palette.slate100,
                                        juce::Justification::centred, engaged ? 1.0f : 0.0f);

        materials::drawEngravedText (g, shortLabel (i), textArea, fonts::readout (labelFontHeight),
                                     engaged ? palette.graphite900.withAlpha (0.75f) : palette.slate300,
                                     juce::Justification::centred);

        if (inaudible)
            g.endTransparencyLayer();
    }

    // Position strip: full 20 Hz - 20 kHz span with the editing band's range
    // highlighted and its two edges marked as drag handles.
    materials::drawWell (g, strip, palette, radius::control);

    const auto range = bandIsolation.getRange (editingBand);
    const auto loX = strip.getX() + xForHz (range.loHz) * strip.getWidth();
    const auto hiX = strip.getX() + xForHz (range.hiHz) * strip.getWidth();

    if (soloed >= 0)
    {
        g.setColour (palette.copper.withAlpha (0.5f));
        g.fillRect (juce::Rectangle<float> (loX, strip.getY(), hiX - loX, strip.getHeight()));
        g.setColour (palette.copperBright);
        g.fillRect (juce::Rectangle<float> (loX - 1.0f, strip.getY(), 2.0f, strip.getHeight()));
        g.fillRect (juce::Rectangle<float> (hiX - 1.0f, strip.getY(), 2.0f, strip.getHeight()));
    }

    const auto endLabels = strip.reduced (6.0f, 0.0f);
    const auto endFont = fonts::readout (juce::jlimit (8.0f, 11.0f, strip.getHeight() * 0.55f));

    // slate100, not slate300: the low band's copper span sits directly under
    // the "20" whenever band 1 is the one being edited, and a secondary grey
    // engraved on copper is not readable.
    materials::drawEngravedText (g, "20", endLabels, endFont, palette.slate100,
                                 juce::Justification::centredLeft);
    materials::drawEngravedText (g, "20k", endLabels, endFont, palette.slate100,
                                 juce::Justification::centredRight);

    const auto centreLabel = soloed >= 0
                                  ? juce::String ((int) range.loHz) + "-" + juce::String ((int) range.hiHz) + " Hz"
                                  : juce::String ("FULL RANGE" + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) + "NO SOLO");
    materials::drawEngravedText (g, centreLabel, endLabels, endFont,
                                 soloed >= 0 ? palette.copperBright : palette.slate300,
                                 juce::Justification::centred);
}

} // namespace omix
