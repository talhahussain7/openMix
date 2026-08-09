#pragma once

#include "TransportSync.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace omix
{

/** One loop point's region. Bars are canonical whenever the host gives us a
    playhead (spec §4, "Transport sync and bar-aligned loops") - seconds are
    re-derived from them on every tempo change. With no playhead at all
    (standalone, offline render) seconds are all there is, and the bar fields
    just sit at whatever they were last resolved to. */
struct LoopRegion
{
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    double startBar = 0.0;
    double endBar = 0.0;
    bool isSet = false;
    juce::String note;

    double lengthSeconds() const noexcept { return endSeconds - startSeconds; }
};

/**
    The four loop points (I-IV) the footer already reserves buttons for, and
    the region each one holds. Message thread only - editing a loop handle is
    a UI gesture, not an audio-thread concern.

    Every edit routes through a `juce::UndoManager` the processor owns (and
    will hand to the `AudioProcessorValueTreeState` once the persistence
    ticket adds one), so a drag gesture is one Cmd+Z away from gone, per the
    ticket. A drag calls `beginGesture()` once, `setRegion()` as many times as
    the pointer moves, then `endGesture()` - JUCE's UndoManager coalesces
    everything performed inside one transaction into a single undo step.
*/
class LoopRegions
{
public:
    static constexpr int numLoops = 4;

    explicit LoopRegions (juce::UndoManager& undoManagerIn) : undoManager (undoManagerIn) {}

    /** Called once whenever any region or the selection changes. */
    std::function<void()> onChanged;

    int getSelected() const noexcept { return selected; }

    void setSelected (int index)
    {
        jassert (juce::isPositiveAndBelow (index, numLoops));

        if (selected == index)
            return;

        selected = index;
        notify();
    }

    LoopRegion get (int index) const
    {
        jassert (juce::isPositiveAndBelow (index, numLoops));
        return regions[(size_t) index];
    }

    /** Sets a region without an undo entry or a pre-existing one being
        overwritten - for a view seeding a freshly loaded clip with a sensible
        starting region to drag, which is not a user edit. */
    void initialiseIfUnset (int index, LoopRegion defaultRegion)
    {
        jassert (juce::isPositiveAndBelow (index, numLoops));

        if (regions[(size_t) index].isSet)
            return;

        if (transport.hasPlayhead)
        {
            defaultRegion.startBar = transport.secondsToBars (defaultRegion.startSeconds);
            defaultRegion.endBar   = transport.secondsToBars (defaultRegion.endSeconds);
        }

        regions[(size_t) index] = defaultRegion;
        notify();
    }

    void beginGesture (const juce::String& name) { undoManager.beginNewTransaction (name); }

    void setRegion (int index, LoopRegion region)
    {
        jassert (juce::isPositiveAndBelow (index, numLoops));

        // Bars are canonical whenever there's a playhead to anchor them to;
        // a drag always edits in seconds (the waveform view has no other
        // axis), so it re-derives the bar equivalents here rather than at
        // every call site.
        if (transport.hasPlayhead)
        {
            region.startBar = transport.secondsToBars (region.startSeconds);
            region.endBar   = transport.secondsToBars (region.endSeconds);
        }

        undoManager.perform (new SetRegionAction (*this, index, regions[(size_t) index], region));
    }

    /** Pinned text note for a loop point (spec §4). Not a drag gesture, so it
        skips the undo path a region move goes through. */
    void setNote (int index, juce::String noteText)
    {
        jassert (juce::isPositiveAndBelow (index, numLoops));
        regions[(size_t) index].note = std::move (noteText);
        notify();
    }

    /** Ends the gesture the caller's mouseDrag steps were coalescing into.
        Nothing to do beyond this - JUCE closes the transaction on the next
        beginNewTransaction() - but the explicit call marks the gesture's end
        for the caller's own state, not the undo manager's. */
    void endGesture() {}

    /** False in standalone / an offline render (spec §4) - the UI falls back
        to a plain-seconds editor and greys the bar controls. */
    bool hasPlayhead() const noexcept { return transport.hasPlayhead; }

    /** Called once per UI tick with the processor's latest transport read.
        A tempo or time-signature change re-resolves every set region's
        seconds from its stored bar position, so a loop point survives the
        change on the same bar rather than the same wall-clock second. */
    void setTransportInfo (TransportInfo info)
    {
        const auto tempoChanged = info.hasPlayhead
                                     && (info.bpm != transport.bpm || info.numerator != transport.numerator
                                         || info.denominator != transport.denominator);

        transport = info;

        if (! tempoChanged)
            return;

        for (auto& region : regions)
        {
            if (region.isSet)
            {
                region.startSeconds = transport.barsToSeconds (region.startBar);
                region.endSeconds   = transport.barsToSeconds (region.endBar);
            }
        }

        notify();
    }

private:
    class SetRegionAction final : public juce::UndoableAction
    {
    public:
        SetRegionAction (LoopRegions& ownerIn, int indexIn, LoopRegion beforeIn, LoopRegion afterIn)
            : owner (ownerIn), index (indexIn), before (beforeIn), after (afterIn) {}

        bool perform() override { owner.setDirect (index, after); return true; }
        bool undo() override { owner.setDirect (index, before); return true; }

    private:
        LoopRegions& owner;
        int index;
        LoopRegion before, after;
    };

    void setDirect (int index, LoopRegion region)
    {
        regions[(size_t) index] = region;
        notify();
    }

    void notify() { if (onChanged != nullptr) onChanged(); }

    juce::UndoManager& undoManager;
    std::array<LoopRegion, numLoops> regions;
    int selected = 0;
    TransportInfo transport;   // last read from setTransportInfo(); hasPlayhead false until then

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopRegions)
};

} // namespace omix
