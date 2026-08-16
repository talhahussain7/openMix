#pragma once

#include "AnalysisEngine.h"
#include "ChassisLayout.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

/** Everything paintFooter() reads that isn't a ChassisRects/palette/scale -
    the loop/reference/link/trim-knob state that used to live directly on
    OpenMixAudioProcessorEditor. Grouped so paintFooter() doesn't take a dozen
    loose parameters. */
struct ChassisFooterState
{
    bool fileDragActive = false;

    bool referenceLoaded = false;
    juce::String referenceName, referenceMessage;
    float referenceGainDb = 0.0f;
    bool referenceSelected = false;   // abSwitch.isReferenceSelected()

    int selectedLoop = 0;
    bool hasPlayhead = false;

    bool linkEnabled = false;
    bool alignmentFailed = false;

    float smoothProportion = 0.5f, rangeProportion = 0.5f, avgWinProportion = 0.5f;
};

/** Paints the chassis frame - header, footer, meter rail, view-mode buttons,
    loudness readouts - against a ChassisRects already computed by
    ChassisLayout. A small stateless-ish helper (not a namespace of free
    functions): every one of these paints reads the same palette/scale/rects
    triple, so that shared setup is taken once in the constructor rather than
    threaded through every call. */
class ChassisPainter
{
public:
    ChassisPainter (const omix::Palette& paletteIn, float pixelScaleIn, const ChassisRects& rectsIn)
        : palette (paletteIn), pixelScale (pixelScaleIn), rects (rectsIn) {}

    void paintHeader (juce::Graphics&, bool bypassed,
                      std::array<bool, 3> scopeEngaged) const;
    void paintCompactHeader (juce::Graphics&, bool bypassed) const;

    void paintFooter (juce::Graphics&, const ChassisFooterState&, const omix::AnalysisEngine::Snapshot&) const;

    void paintMeterRail (juce::Graphics&, const omix::AnalysisEngine::Snapshot&, bool bypassed) const;

    /** Called with a different sub-rect for each of its callers (the footer's
        five-across row, compact's two-column grid) - a real parametrized
        helper, not a fixed-geometry painter, so it keeps its own narrow
        signature rather than taking the whole ChassisRects. */
    void paintLoudnessReadouts (juce::Graphics&, juce::Rectangle<float> area, int columns,
                                const omix::LoudnessEngine::Result&) const;

private:
    void paintViewButtons (juce::Graphics&, bool compactMode, bool bypassed,
                           std::array<bool, 3> scopeEngaged) const;

    float pxf (float mockPixels) const noexcept { return mockPixels * pixelScale; }
    float radiusFor (float mockRadius) const noexcept { return pxf (mockRadius); }

    const omix::Palette& palette;
    float pixelScale;
    const ChassisRects& rects;
};
