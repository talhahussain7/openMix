#pragma once

#include "Fonts.h"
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
    slot identity until REVEAL is pressed. The whole thing collapses to
    nothing (hidden) so the footer does not have to carry it open all the
    time - the footer's source field toggles it open/closed instead.
*/
class ReferenceDrawer final : public juce::Component,
                              private juce::Timer
{
public:
    explicit ReferenceDrawer (ReferencePlayer& playerIn, const Palette& paletteIn)
        : player (playerIn), palette (paletteIn)
    {
        setInterceptsMouseClicks (true, true);
        setVisible (open);   // starts closed, and closed means fully hidden now (no pill to show)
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
        setVisible (open);   // no toggle chrome left when collapsed, so there is nothing to draw
        resized();
        repaint();

        if (onToggled != nullptr)
            onToggled();
    }

    /** Height needed when open, given the width the caller has assigned. */
    static int openHeightFor (int /*width*/) noexcept { return rowHeight * 3 + padding * 4; }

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

        auto gainControls = gainRow;
        gainControls.removeFromLeft (50);
        autoButtonArea = gainControls.removeFromLeft (56);
        gainControls.removeFromLeft (padding);
        gainValueArea = gainControls.removeFromRight (70);
        gainControls.removeFromRight (padding);
        gainFillArea = gainControls;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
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
            const auto slotIndex = pageStart + i;

            if (removeButtonAreas[(size_t) i].contains (e.getPosition()) && player.getSlotStatus (slotIndex).loaded)
            {
                player.clearSlot (slotIndex);
                repaint();
                return;
            }

            if (slotAreas[(size_t) i].contains (e.getPosition()))
            {
                if (e.mods.isPopupMenu())
                    chooseFileFor (slotIndex);
                else if (player.getSlotStatus (slotIndex).loaded)
                    setActiveSlot (slotIndex);
                else
                    chooseFileFor (slotIndex);

                return;
            }
        }

        if (autoButtonArea.contains (e.getPosition()))
        {
            player.clearManualGain (player.getActiveSlot());   // back to auto / LUFS MATCH
            repaint (gainRow);
            return;
        }

        if (gainValueArea.contains (e.getPosition()) || gainFillArea.contains (e.getPosition()))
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

        revealArea = blindArea = lufsMatchArea = {};

        if (open)
        {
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

            // Idle/available: plain button. Measuring: lit, pulsing via the
            // timer-driven repaint already running for slot metadata.
            // Applied: lit, steady.
            materials::drawButton (g, lufsMatchArea.toFloat(), palette, applied || (measuring && blink), false, false, radius::control);
            materials::drawEngravedText (g, measuring ? "MEASURING…" : "LUFS MATCH", lufsMatchArea.toFloat(), fonts::controlLabel (10.0f),
                                         (applied || (measuring && blink)) ? palette.graphite900 : palette.slate300,
                                         juce::Justification::centred);

            row.removeFromRight (14.0f);
        }

        // 94 was narrower than "REFERENCE" actually sets at this weight/tracking,
        // clipping it to "REFEREN" - measured instead of guessed at a new fixed
        // width, the same way PluginEditor sizes the "open" wordmark.
        const auto labelWidth = juce::GlyphArrangement::getStringWidth (fonts::sectionHeader (11.0f), "REFERENCE") + 4.0f;
        auto labelArea = row.removeFromLeft (labelWidth);
        materials::drawEngravedText (g, "REFERENCE", labelArea, fonts::sectionHeader (11.0f),
                                     palette.slate300, juce::Justification::centredLeft);

        if (! open)
            return;

        row.removeFromLeft (10.0f);

        int loadedCount = 0;

        for (int i = 0; i < visiblePerPage; ++i)
            if (player.getSlotStatus (pageStart + i).loaded)
                ++loadedCount;

        materials::drawEngravedText (g, juce::String (loadedCount) + " of " + juce::String (visiblePerPage) + " slots used",
                                     row, fonts::controlLabel (9.0f), palette.slate300,
                                     juce::Justification::centredLeft);
    }

    void paintSlotButton (juce::Graphics& g, juce::Rectangle<int> areaInt, int slotIndex)
    {
        auto area = areaInt.toFloat();
        const auto status = player.getSlotStatus (slotIndex);
        const auto isActive = slotIndex == player.getActiveSlot();

        // All four slots share the same chrome regardless of active state -
        // passing isActive here as "engaged" used to fill the active slot
        // solid copper, which read as a different (and wider-looking, from
        // the glow) card than its neighbours. Active is marked by the
        // outline below instead, same weight as the other three.
        materials::drawButton (g, area, palette, false, false, false, radius::control);

        auto content = area.reduced (8.0f, 5.0f);
        auto topLine = content.removeFromTop (content.getHeight() * 0.5f);

        removeButtonAreas[(size_t) (slotIndex - pageStart)] = {};

        if (status.loaded)
        {
            auto removeArea = topLine.removeFromRight (16.0f);
            removeButtonAreas[(size_t) (slotIndex - pageStart)] = removeArea.toNearestInt();
            materials::drawEngravedText (g, "x", removeArea, fonts::controlLabel (12.0f),
                                         isActive ? palette.copper : palette.slate300,
                                         juce::Justification::centred);

            const auto lufsText = "LUFS " + juce::String (status.gainDb, 1);
            const auto lufsWidth = juce::GlyphArrangement::getStringWidth (fonts::readout (9.0f), lufsText) + 6.0f;
            materials::drawEngravedText (g, lufsText, topLine.removeFromRight (lufsWidth), fonts::readout (9.0f),
                                         palette.slate300,
                                         juce::Justification::centredRight);
        }

        const auto slotLabel = "SLOT " + juce::String (slotIndex + 1);
        materials::drawEngravedText (g, slotLabel, topLine, fonts::controlLabel (9.0f),
                                     isActive ? palette.copper : palette.slate300,
                                     juce::Justification::centredLeft);

        if (isActive)
        {
            const auto suffixWidth = juce::GlyphArrangement::getStringWidth (fonts::controlLabel (9.0f), slotLabel) + 4.0f;
            materials::drawEngravedText (g, juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xa2 ACTIVE")),
                                         topLine.withTrimmedLeft (suffixWidth), fonts::controlLabel (9.0f),
                                         palette.copper, juce::Justification::centredLeft);
        }

        const auto textColour = status.loaded ? (isActive ? palette.copper : palette.slate100) : palette.slate300;
        const auto name = status.loading ? "LOADING..." : (status.loaded ? status.name : (isActive ? "+ Add reference" : "DROP FILE"));

        materials::drawEngravedText (g, name, content, fonts::body (11.0f), textColour,
                                     juce::Justification::centredLeft);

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

        materials::drawEngravedText (g, "GAIN", area.toFloat().withWidth (50.0f),
                                     fonts::controlLabel (10.0f), palette.slate300, juce::Justification::centredLeft);

        const auto isAuto = ! player.hasManualGain (activeSlot);
        materials::drawButton (g, autoButtonArea.toFloat(), palette, isAuto, false, false, radius::control);
        materials::drawEngravedText (g, "AUTO", autoButtonArea.toFloat(), fonts::controlLabel (9.0f),
                                     isAuto ? palette.graphite900 : palette.slate300, juce::Justification::centred);

        auto fill = gainFillArea.toFloat();
        materials::drawWell (g, fill, palette, radius::control);

        if (status.loaded)
        {
            const auto fraction = juce::jmap (status.gainDb, ReferencePlayer::manualGainMinDb, ReferencePlayer::manualGainMaxDb, 0.0f, 1.0f);
            auto bar = fill.reduced (2.0f);
            bar.setWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, fraction));

            g.setColour (palette.copper.withAlpha (0.5f));
            g.fillRoundedRectangle (bar, radius::control * 0.5f);
        }

        materials::drawIlluminatedText (g, status.loaded ? juce::String (status.gainDb, 1) + " dB"
                                                          : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")),
                                        gainValueArea.toFloat(), fonts::readout (11.0f),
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

    juce::Rectangle<int> headerRow, gainRow, gainValueArea, gainFillArea, autoButtonArea;
    juce::Rectangle<int> lufsMatchArea, blindArea, revealArea, pageButtonArea, addButtonArea;
    std::array<juce::Rectangle<int>, visiblePerPage> slotAreas;
    std::array<juce::Rectangle<int>, visiblePerPage> removeButtonAreas;

    bool gainDragging = false;
    float gainDragStartDb = 0.0f;

    std::unique_ptr<juce::FileChooser> fileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReferenceDrawer)
};

} // namespace omix
