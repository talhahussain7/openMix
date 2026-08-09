#pragma once

#include "FullTrackWaveform.h"
#include "LoopRegions.h"
#include "ReferencePlayer.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace omix
{

/**
    The WAVEFORM / TIME pane once a reference is loaded (ticket "Full-track
    waveform and loop regions"): the whole clip drawn from its peak pyramid,
    a playhead, and a draggable loop region.

    Drawing is O(pixels): `FullTrackWaveform::Analysis::reduceTo()` walks a
    pyramid level chosen for the width this component actually has, never the
    sample count of the track, so an hour-long reference costs the same frame
    as a four-bar loop.
*/
class FullTrackWaveformView final : public juce::Component,
                                    private juce::Timer
{
public:
    FullTrackWaveformView (ReferencePlayer& playerIn, LoopRegions& loopRegionsIn, const Palette& paletteIn)
        : player (playerIn), loopRegions (loopRegionsIn), livePalette (paletteIn), palette (paletteIn)
    {
        startTimerHz (30);   // playhead motion only; no need for the UI's 60 fps

        addChildComponent (noteEditor);
        noteEditor.setMultiLine (false);
        noteEditor.setReturnKeyStartsNewLine (false);
        noteEditor.setSelectAllWhenFocused (true);
        noteEditor.onReturnKey = [this] { commitNote(); };
        noteEditor.onEscapeKey = [this] { noteEditor.setVisible (false); };
        noteEditor.onFocusLost = [this] { commitNote(); };
    }

    /** Called once whenever the active slot's clip (and so its pyramid)
        changes, so the view can pick it up without polling a shared_ptr every
        frame. */
    void refreshWaveform() { waveform = player.getActiveWaveform(); repaint(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    /** BYPASS dims and desaturates the whole workspace, not just the
        spectrum (design: html bypassFilter). Every colour this view draws with
        comes from `palette`, so swapping that one copy for the dimmed variant
        is the whole effect. */
    void setBypassed (bool shouldBeBypassed)
    {
        if (bypassed == shouldBeBypassed)
            return;

        bypassed = shouldBeBypassed;
        palette = bypassed ? livePalette.bypassedDim() : livePalette;
        repaint();
    }

private:
    void timerCallback() override { repaint (wellArea); }

    void startEditingNote();
    void commitNote();

    double xToSeconds (float x) const noexcept;
    float secondsToX (double seconds) const noexcept;

    enum class Drag { none, start, end, whole };
    Drag hitTest (juce::Point<int>) const;

    ReferencePlayer& player;
    LoopRegions& loopRegions;
        // A copy, not a reference: setBypassed() swaps it for the dimmed variant
    // while BYPASS is engaged. `livePalette` is the look-and-feel's own.
    const Palette& livePalette;
    Palette palette;
    bool bypassed = false;

    std::shared_ptr<const FullTrackWaveform::Analysis> waveform;
    mutable std::vector<FullTrackWaveform::Bin> reduced;   // scratch for reduceTo(), reused per paint

    // reduceTo() output only changes when the clip or the plot's pixel width
    // changes - the display range is always the whole track, so redoing it
    // on every paint (the playhead-driven 30 Hz timer repaints constantly,
    // even while paused) would rescan the pyramid for a result that hasn't
    // moved.
    const FullTrackWaveform::Analysis* reducedForWaveform = nullptr;
    int reducedForWidth = -1;

    juce::Rectangle<int> headerArea, wellArea, plotArea, noteArea, crestArea;

    // Pinned text note per loop point (spec §4). Shown inline in noteArea;
    // a click there swaps the static readout for this editor.
    juce::TextEditor noteEditor;

    // Handles are hit-tested a few pixels either side of the line the mock
    // draws them on, matching the mock's own 8 px handle width.
    static constexpr float handleWidth = 8.0f;

    Drag dragging = Drag::none;
    LoopRegion dragStartRegion;
    double dragStartSeconds = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FullTrackWaveformView)
};

} // namespace omix
