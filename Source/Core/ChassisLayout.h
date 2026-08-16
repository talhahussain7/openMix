#pragma once

#include "LoopRegions.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

/**
    Every rect OpenMixAudioProcessorEditor's old layOutChassis()/
    layOutViewButtons()/layOutCompact() used to compute and stash directly on
    itself as member fields. One struct, computed once per resize, read by
    both the editor's own child-Component setBounds() calls and by
    chassisPainter - see PluginEditor.cpp's resized()/paint().
*/
struct ChassisRects
{
    juce::Rectangle<int> headerArea, footerArea;
    juce::Rectangle<int> workspaceArea, meterRailArea, inputMeterArea, outputMeterArea;
    juce::Rectangle<int> mainScopeArea, lowerPaneArea;
    juce::Rectangle<int> waveformArea, stereoArea, bandSoloArea, monitorArea;
    juce::Rectangle<int> abSwitchArea, sourceFieldArea, loopRowArea, linkButtonArea,
                         knobRowArea, readoutArea;
    std::array<juce::Rectangle<int>, omix::LoopRegions::numLoops> loopCellAreas;

    std::array<juce::Rectangle<int>, 3> scopeButtonAreas;
    juce::Rectangle<int> compactButtonArea, bypassButtonArea;

    std::array<juce::Rectangle<int>, 3> trimKnobAreas;
};

/** The mock's own frame, mirrored from OpenMixAudioProcessorEditor::mockWidth/
    mockHeight - `pixelScale` is `editorWidth / mockWidth`, computed by the
    caller from its own getWidth() (the one thing a pure function here can't
    know for itself). */
ChassisRects computeChassisLayout (juce::Rectangle<int> totalBounds, float pixelScale,
                                   bool fullView);

/** The mock's COMPACT VERTICAL VIEW frame - a different aspect, not the wide
    layout squeezed, so it is its own function rather than a branch bolted
    onto computeChassisLayout(). `pixelScale` is `editorWidth / compactMockWidth`. */
ChassisRects computeCompactLayout (juce::Rectangle<int> totalBounds, float pixelScale);
