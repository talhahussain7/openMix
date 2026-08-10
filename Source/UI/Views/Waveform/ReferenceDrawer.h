#pragma once

#include "Fonts.h"
#include "IconPaths.h"
#include "ReferencePlayer.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace omix
{

/**
    Reference slots, blind A/B and level matching (ticket of the same name).

    Eight named slots, four visible at once with a page flip for the rest and
    a `+` that adds into the first free one. Per-slot GAIN overrides both auto
    modes; LUFS MATCH is a one-shot calibration - pressing it briefly measures
    the active slot against the mix's short-term loudness and writes the
    result as a fixed gain, the same as dialing GAIN by hand; BLIND withholds
    slot identity until REVEAL is pressed. The whole thing collapses behind
    its caret so the footer does not have to carry it open all the time.
*/
class ReferenceDrawer final : public juce::Component,
                              private juce::Timer
{
public:
    explicit ReferenceDrawer (ReferencePlayer& playerIn, const Palette& paletteIn)
        : player (playerIn), palette (paletteIn)
    {
        setInterceptsMouseClicks (true, true);
        startTimerHz (15);   // slot metadata (loading -> loaded) is not a per-frame concern
    }

    /** Called whenever the active slot changes, so the footer's existing
        source field and A/B switch can react. */
    std::function<void()> onActiveSlotChanged;

    /** Called on every open/close flip, since collapsing frees up footer
        space the editor's layout owns, not this component's. */
    std::function<void()> onToggled;

    bool isOpen() const noexcept { return open; }

    void setOpen (bool shouldBeOpen)
    {
        if (open == shouldBeOpen)
            return;

        open = shouldBeOpen;
        resized();
        repaint();

        if (onToggled != nullptr)
            onToggled();
    }

    /** Height needed when open, given the width the caller has assigned. */
    static int openHeightFor (int /*width*/) noexcept { return rowHeight * 3 + padding * 4; }

    /** Collapsed footprint - the caret alone, not the full-width bar the open
        drawer needs. Sized to draw over nothing but itself: the caller
        anchors it at the same corner rather than stretching it across the
        footer, so it can't paint over the meter rail or the waveform/stereo
        panes sitting just above the footer. */
    static int collapsedSquare() noexcept { return rowHeight + padding * 2; }

    void paint (juce::Graphics& g) override
    {
        materials::drawPanel (g, getLocalBounds().toFloat(), palette);

        paintHeaderRow (g, headerRow);

        if (! open)
            return;

        for (int i = 0; i < visiblePerPage; ++i)
            paintSlotButton (g, slotAreas[(size_t) i], pageStart + i);

        paintGainRow (g, gainRow);
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced (padding);

        headerRow = bounds.removeFromTop (rowHeight);

        if (! open)
            return;

        bounds.removeFromTop (padding);
        auto slotsRow = bounds.removeFromTop (rowHeight);

        pageButtonArea = slotsRow.removeFromRight (rowHeight);
        slotsRow.removeFromRight (padding);
        addButtonArea = slotsRow.removeFromRight (rowHeight);
        slotsRow.removeFromRight (padding);

        const auto slotWidth = (slotsRow.getWidth() - padding * (visiblePerPage - 1)) / visiblePerPage;

        for (int i = 0; i < visiblePerPage; ++i)
        {
            slotAreas[(size_t) i] = slotsRow.removeFromLeft (slotWidth);
            slotsRow.removeFromLeft (padding);
        }

        bounds.removeFromTop (padding);
        gainRow = bounds.removeFromTop (rowHeight);
        gainValueArea = gainRow.removeFromRight (gainRow.getHeight() * 2);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (caretArea.contains (e.getPosition()))
        {
            setOpen (! open);
            return;
        }

        if (! open)
            return;

        if (lufsMatchArea.contains (e.getPosition()))
        {
            // One-shot calibration (ticket "LUFS MATCH one-shot calibration"):
            // always a trigger, never a toggle. Pressing it mid-measurement or
            // after a previous calibration just starts over.
            player.beginLufsMatchCalibration();
            repaint (headerRow);
            return;
        }

        if (blindArea.contains (e.getPosition()))
        {
            const auto wasBlind = player.isBlindEnabled();
            player.setBlindEnabled (! wasBlind);
            repaint (headerRow);
            return;
        }

        if (revealArea.contains (e.getPosition()) && player.isBlindEnabled())
        {
            player.commitBlindReveal();
            repaint (headerRow);
            return;
        }

        if (pageButtonArea.contains (e.getPosition()))
        {
            pageStart = (pageStart + visiblePerPage) % ReferencePlayer::numSlots;
            resized();
            repaint();
            return;
        }

        if (addButtonArea.contains (e.getPosition()))
        {
            if (const auto slot = player.firstEmptySlot(); slot >= 0)
                chooseFileFor (slot);
            return;
        }

        for (int i = 0; i < visiblePerPage; ++i)
        {
            if (slotAreas[(size_t) i].contains (e.getPosition()))
            {
                const auto slotIndex = pageStart + i;

                if (e.mods.isPopupMenu())
                    chooseFileFor (slotIndex);
                else if (player.getSlotStatus (slotIndex).loaded)
                    setActiveSlot (slotIndex);
                else
                    chooseFileFor (slotIndex);

                return;
            }
        }

        if (gainValueArea.contains (e.getPosition()))
        {
            if (e.mods.isPopupMenu() || e.getNumberOfClicks() > 1)
                player.clearManualGain (player.getActiveSlot());   // back to auto / LUFS MATCH
            else
                gainDragStartDb = player.getSlotStatus (player.getActiveSlot()).gainDb;

            gainDragging = true;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! gainDragging)
            return;

        // 1 dB per 4 px, the same convention as the design's other draggable
        // readouts — coarse enough to reach the full range in one gesture.
        const auto deltaDb = -(float) e.getDistanceFromDragStartY() / 4.0f;
        const auto target = juce::jlimit (ReferencePlayer::manualGainMinDb, ReferencePlayer::manualGainMaxDb,
                                          gainDragStartDb + deltaDb);
        player.setManualGain (player.getActiveSlot(), target);
        repaint (gainRow);
    }

    void mouseUp (const juce::MouseEvent&) override { gainDragging = false; }

private:
    void chooseFileFor (int slotIndex)
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Load reference",
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           player.getReadableFormatsWildcard());

        fileChooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectFiles,
                                  [this, slotIndex] (const juce::FileChooser& chooser)
                                  {
                                      if (const auto file = chooser.getResult(); file != juce::File())
                                      {
                                          player.loadIntoSlot (slotIndex, file);
                                          setActiveSlot (slotIndex);
                                      }
                                  });
    }

    void setActiveSlot (int slotIndex)
    {
        player.setActiveSlot (slotIndex);

        if (onActiveSlotChanged != nullptr)
            onActiveSlotChanged();

        repaint();
    }

    void timerCallback() override
    {
        blink = ! blink;   // measuring state pulses on the LUFS MATCH button
        repaint();
    }

    void paintHeaderRow (juce::Graphics& g, juce::Rectangle<int> area)
    {
        auto row = area.toFloat();

        caretArea = row.removeFromLeft (row.getHeight()).toNearestInt();
        materials::drawButton (g, caretArea.toFloat(), palette, open, false, false, radius::control);

        // Drawer chevron: down when collapsed (tap to open), up when expanded
        // (tap to collapse). Two glyphs from the set rather than one rotated -
        // the rounded caps land the right way up in both.
        icons::draw (g, open ? icons::Icon::chevronUp : icons::Icon::chevronDown,
                     caretArea.toFloat(), palette.slate300, 0.55f);

        row.removeFromLeft (8.0f);

        auto labelArea = row.removeFromLeft (110.0f);
        materials::drawEngravedText (g, "REFERENCE", labelArea, fonts::sectionHeader (11.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        revealArea = {};

        if (! open)
            return;

        blindArea = row.removeFromRight (70.0f).toNearestInt();
        materials::drawButton (g, blindArea.toFloat(), palette, player.isBlindEnabled(), false, false, radius::control);
        materials::drawEngravedText (g, "BLIND", blindArea.toFloat(), fonts::controlLabel (10.0f),
                                     player.isBlindEnabled() ? palette.graphite900 : palette.slate300,
                                     juce::Justification::centred);

        if (player.isBlindEnabled() && ! player.isRevealed (player.getActiveSlot()))
        {
            row.removeFromRight (6.0f);
            revealArea = row.removeFromRight (76.0f).toNearestInt();
            materials::drawButton (g, revealArea.toFloat(), palette, false, false, false, radius::control);
            materials::drawEngravedText (g, "REVEAL", revealArea.toFloat(), fonts::controlLabel (10.0f),
                                         palette.copper, juce::Justification::centred);
        }

        row.removeFromRight (6.0f);
        lufsMatchArea = row.removeFromRight (100.0f).toNearestInt();

        const auto lufsStatus = player.getLufsMatchStatus (player.getActiveSlot());
        const auto measuring = lufsStatus == ReferencePlayer::LufsMatchStatus::measuring;
        const auto applied = lufsStatus == ReferencePlayer::LufsMatchStatus::applied;

        // Idle/available: plain button. Measuring: lit, pulsing via the timer-
        // driven repaint already running for slot metadata. Applied: lit,
        // steady - same visual language as any other engaged control, since
        // the calibrated gain now behaves exactly like a manual one.
        materials::drawButton (g, lufsMatchArea.toFloat(), palette, applied || (measuring && blink), false, false, radius::control);
        materials::drawEngravedText (g, measuring ? "MEASURING…" : "LUFS MATCH", lufsMatchArea.toFloat(), fonts::controlLabel (10.0f),
                                     (applied || (measuring && blink)) ? palette.graphite900 : palette.slate300,
                                     juce::Justification::centred);
    }

    void paintSlotButton (juce::Graphics& g, juce::Rectangle<int> areaInt, int slotIndex)
    {
        auto area = areaInt.toFloat();
        const auto status = player.getSlotStatus (slotIndex);
        const auto isActive = slotIndex == player.getActiveSlot();

        materials::drawButton (g, area, palette, isActive, false, false, radius::control);

        auto text = area.reduced (8.0f, 4.0f);

        const auto nameColour = isActive ? palette.graphite900 : (status.loaded ? palette.slate100 : palette.slate300);
        const auto name = status.loading ? "LOADING..." : (status.loaded ? status.name : "+ SLOT " + juce::String (slotIndex + 1));

        materials::drawEngravedText (g, name, text.removeFromTop (text.getHeight() * 0.55f),
                                     fonts::body (11.0f), nameColour,
                                     juce::Justification::centredLeft);

        if (status.loaded)
        {
            const auto meta = juce::String (status.lengthSeconds, 1) + "s   " + juce::String (status.gainDb, 1) + " dB";
            materials::drawEngravedText (g, meta, text, fonts::readout (9.0f),
                                         isActive ? palette.graphite900.withAlpha (0.75f) : palette.slate300,
                                         juce::Justification::centredLeft);
        }

        if (isActive)
        {
            g.setColour (palette.copperBright.withAlpha (0.7f));
            g.drawRoundedRectangle (area.reduced (0.5f), radius::control, 1.5f);
        }
    }

    void paintGainRow (juce::Graphics& g, juce::Rectangle<int> area)
    {
        const auto activeSlot = player.getActiveSlot();
        const auto status = player.getSlotStatus (activeSlot);

        auto row = area.toFloat();
        materials::drawEngravedText (g, "GAIN", row.removeFromLeft (60.0f), fonts::controlLabel (10.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        const auto lufsStatus = player.getLufsMatchStatus (activeSlot);
        const auto source = lufsStatus == ReferencePlayer::LufsMatchStatus::measuring ? "MEASURING"
                           : lufsStatus == ReferencePlayer::LufsMatchStatus::applied   ? "LUFS MATCH"
                           : player.hasManualGain (activeSlot)                         ? "MANUAL"
                                                                                        : "AUTO";
        materials::drawEngravedText (g, source, row, fonts::controlLabel (9.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        auto valueArea = gainValueArea.toFloat();
        materials::drawWell (g, valueArea, palette, radius::control);
        materials::drawIlluminatedText (g, status.loaded ? juce::String (status.gainDb, 1) + " dB" : "--.-",
                                        valueArea.reduced (6.0f, 0.0f), fonts::readout (11.0f),
                                        palette.copper, juce::Justification::centred);
    }

    static constexpr int padding = 8;
    static constexpr int rowHeight = 34;
    static constexpr int visiblePerPage = 4;

    ReferencePlayer& player;
    const Palette& palette;

    bool open = false;
    int pageStart = 0;
    bool blink = false;   // 15 Hz timer-driven pulse for the LUFS MATCH measuring state

    juce::Rectangle<int> headerRow, gainRow, gainValueArea;
    juce::Rectangle<int> caretArea, lufsMatchArea, blindArea, revealArea, pageButtonArea, addButtonArea;
    std::array<juce::Rectangle<int>, visiblePerPage> slotAreas;

    bool gainDragging = false;
    float gainDragStartDb = 0.0f;

    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReferenceDrawer)
};

} // namespace omix
