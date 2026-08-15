#include "ChassisLayout.h"

#include "Materials.h"

namespace
{
    /** A mock pixel in the caller's pixels - mirrors
        OpenMixAudioProcessorEditor::px()/pxf(), just taking the scale as a
        parameter instead of reading getWidth()/compactMode off a live
        Component. */
    int px (float pixelScale, float mockPixels) noexcept
    {
        return juce::roundToInt (mockPixels * pixelScale);
    }

    /** Right-aligned header controls: scope selector, COMPACT, BYPASS (wide),
        or just COMPACT/BYPASS (compact) - see the old layOutViewButtons(). */
    void computeViewButtonAreas (ChassisRects& rects, juce::Rectangle<int> headerArea,
                                 float pixelScale, bool compactMode)
    {
        const auto buttonHeight = px (pixelScale, 26);
        auto row = headerArea.reduced (px (pixelScale, 14), 0).withSizeKeepingCentre (
                       headerArea.getWidth() - px (pixelScale, 28), buttonHeight);

        const auto groupGap = px (pixelScale, 16);
        const auto itemGap  = px (pixelScale, 4);

        if (compactMode)
        {
            rects.scopeButtonAreas = {};

            rects.bypassButtonArea = row.removeFromRight (px (pixelScale, 74));
            row.removeFromRight (groupGap);
            rects.compactButtonArea = row.removeFromRight (px (pixelScale, 34));
            return;
        }

        rects.bypassButtonArea = row.removeFromRight (px (pixelScale, 78));
        row.removeFromRight (groupGap);

        rects.compactButtonArea = row.removeFromRight (buttonHeight);
        row.removeFromRight (groupGap);

        for (auto it = rects.scopeButtonAreas.rbegin(); it != rects.scopeButtonAreas.rend(); ++it)
        {
            *it = row.removeFromRight (px (pixelScale, 68));
            row.removeFromRight (itemGap);
        }
    }
}

ChassisRects computeChassisLayout (juce::Rectangle<int> totalBounds, float pixelScale,
                                   bool fullView)
{
    ChassisRects rects;

    const auto margin = px (pixelScale, 14);
    const auto gutter = px (pixelScale, 12);

    auto content = totalBounds.reduced (margin);

    rects.headerArea = content.removeFromTop (px (pixelScale, 56));
    content.removeFromTop (gutter);

    rects.footerArea = content.removeFromBottom (px (pixelScale, 104));

    // Closed, the reference drawer is fully hidden (see ReferenceDrawer::setOpen),
    // so a plain gutter is all the room needed above the footer.
    content.removeFromBottom (gutter);

    rects.workspaceArea = content;

    auto workspace = rects.workspaceArea;

    // FULL hands the main scope the whole workspace, so the rail goes with the
    // lower row rather than bracketing a scope that has already swallowed
    // everything else.
    if (fullView)
    {
        rects.meterRailArea = rects.inputMeterArea = rects.outputMeterArea = {};
    }
    else
    {
        rects.meterRailArea = workspace.removeFromRight (px (pixelScale, 152));
        workspace.removeFromRight (gutter);

        auto rail = rects.meterRailArea.reduced (px (pixelScale, 8));
        rects.inputMeterArea  = rail.removeFromLeft ((rail.getWidth() - px (pixelScale, 8)) / 2);
        rects.outputMeterArea = rail.removeFromRight (rects.inputMeterArea.getWidth());
    }

    // Seam between the main scope and the lower pane: kept as a plain gutter
    // whether or not the lower pane is currently showing.
    const auto seamHeight = px (pixelScale, 20);

    if (fullView)
    {
        rects.lowerPaneArea = rects.waveformArea = rects.stereoArea = rects.bandSoloArea = rects.monitorArea = {};
        workspace.removeFromBottom (seamHeight);
        rects.mainScopeArea = workspace;
    }
    else
    {
        // 252 rather than 238: the band-solo and monitor panels stack in this
        // row, and between them they need 14 px more than the row was giving
        // them before their contents start crowding the panel edges.
        rects.lowerPaneArea = workspace.removeFromBottom (px (pixelScale, 252));
        workspace.removeFromBottom (seamHeight);
        rects.mainScopeArea = workspace;

        // Lower row: waveform takes what is left of a fixed stereo pane and a
        // fixed band-solo / monitor column.
        auto lower = rects.lowerPaneArea;
        auto bandColumn = lower.removeFromRight (px (pixelScale, 392));
        lower.removeFromRight (gutter);
        rects.stereoArea = lower.removeFromRight (px (pixelScale, 268));
        lower.removeFromRight (gutter);
        rects.waveformArea = lower;

        rects.monitorArea = bandColumn.removeFromBottom (px (pixelScale, 108));
        bandColumn.removeFromBottom (px (pixelScale, 12));
        rects.bandSoloArea = bandColumn;
    }

    // Footer: the A/B switch leads, then the reference slot and its loops, the
    // analyzer trims, and the loudness readouts hard against the right edge.
    auto row = rects.footerArea.reduced (px (pixelScale, 14), 0);

    rects.abSwitchArea = row.removeFromLeft (px (pixelScale, 187)).withSizeKeepingCentre (px (pixelScale, 187), px (pixelScale, 86));
    row.removeFromLeft (px (pixelScale, 14));

    auto slotColumn = row.removeFromLeft (px (pixelScale, 210)).withSizeKeepingCentre (px (pixelScale, 210), px (pixelScale, 63));
    rects.sourceFieldArea = slotColumn.removeFromTop (px (pixelScale, 32));
    slotColumn.removeFromTop (px (pixelScale, 5));
    rects.loopRowArea = slotColumn;

    {
        // I / II / III / IV select which of the four loop regions the
        // waveform pane shows and edits. LINK keeps its own rectangle at the
        // row's right.
        auto cells = rects.loopRowArea;
        cells.removeFromRight (px (pixelScale, 30));   // LINK's width, carved off below too
        const auto gap = px (pixelScale, 4);
        const auto cellWidth = (cells.getWidth() - gap * (int) rects.loopCellAreas.size()) / (int) rects.loopCellAreas.size();

        for (auto& cell : rects.loopCellAreas)
        {
            cell = cells.removeFromLeft (cellWidth);
            cells.removeFromLeft (gap);
        }
    }

    // LINK sits at the right of the loop row, as the mock has it.
    rects.linkButtonArea = rects.loopRowArea.removeFromRight (px (pixelScale, 30));

    row.removeFromLeft (px (pixelScale, 14));

    // 470, not 428: five cells across it, and at 428 "TRUE PEAK" clipped to
    // "TRUE PEA". The width comes out of the trim-knob row, which had the most
    // slack of anything in the footer.
    rects.readoutArea = row.removeFromRight (px (pixelScale, 470));
    row.removeFromRight (px (pixelScale, 14));
    rects.knobRowArea = row;

    // SMOOTH / RANGE / AVG WIN.
    {
        auto knobs = rects.knobRowArea;
        const auto groupWidth = (knobs.getWidth() - px (pixelScale, 14) * ((int) rects.trimKnobAreas.size() - 1))
                                    / (int) rects.trimKnobAreas.size();

        for (size_t i = 0; i < rects.trimKnobAreas.size(); ++i)
        {
            rects.trimKnobAreas[i] = knobs.removeFromLeft (groupWidth);

            if (i + 1 < rects.trimKnobAreas.size())
                knobs.removeFromLeft (px (pixelScale, 14));
        }
    }

    computeViewButtonAreas (rects, rects.headerArea, pixelScale, false);

    return rects;
}

ChassisRects computeCompactLayout (juce::Rectangle<int> totalBounds, float pixelScale)
{
    ChassisRects rects;

    // The mock's COMPACT VERTICAL VIEW: header, meters + readouts, one
    // spectrum, monitor and band strips, then A/B anchored at the bottom.
    // Everything that needs width - the waveform, the vectorscope, the trim
    // knobs, the loop row - is dropped, exactly as the mock drops it.
    const auto gutter = px (pixelScale, 8);
    auto content = totalBounds.reduced (px (pixelScale, 10));

    rects.headerArea = content.removeFromTop (px (pixelScale, 38));
    content.removeFromTop (gutter);

    rects.meterRailArea = content.removeFromTop (px (pixelScale, 186));
    content.removeFromTop (gutter);

    auto meters = rects.meterRailArea.reduced (px (pixelScale, 12), px (pixelScale, 8));
    rects.inputMeterArea = meters.removeFromLeft (px (pixelScale, 46));
    meters.removeFromLeft (px (pixelScale, 8));
    rects.outputMeterArea = meters.removeFromLeft (px (pixelScale, 46));
    meters.removeFromLeft (px (pixelScale, 8));
    rects.readoutArea = meters;

    // A/B stays the largest control in the UI in either mode, so it is
    // anchored to the bottom and the scope takes what is left. Its panel
    // doubles as footerArea so the reference drawer still has something to
    // hang above.
    // 112 px, not the mock's 150: at 150 the A/B panel pushed the monitor and
    // band strips past the bottom edge in a host-sized compact window.
    rects.footerArea = content.removeFromBottom (px (pixelScale, 112));
    rects.abSwitchArea = rects.footerArea.reduced (px (pixelScale, 10));
    content.removeFromBottom (gutter);

    rects.monitorArea = content.removeFromBottom (px (pixelScale, 96));
    content.removeFromBottom (gutter);
    rects.bandSoloArea = content.removeFromBottom (px (pixelScale, 96));
    content.removeFromBottom (gutter);

    rects.workspaceArea = rects.mainScopeArea = content;

    rects.lowerPaneArea = rects.waveformArea = rects.stereoArea = {};
    rects.sourceFieldArea = rects.loopRowArea = rects.linkButtonArea = rects.knobRowArea = {};
    rects.loopCellAreas = {};
    rects.trimKnobAreas = {};

    computeViewButtonAreas (rects, rects.headerArea, pixelScale, true);

    return rects;
}
