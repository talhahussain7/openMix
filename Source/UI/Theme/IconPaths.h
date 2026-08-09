#pragma once

#include <juce_graphics/juce_graphics.h>

namespace omix::icons
{

/**
    The Lucide icon set (https://lucide.dev, ISC licence), embedded as SVG in
    Resources/Icons and parsed into juce::Path at first use.

    Hand-rolled glyphs were what this file used to be, and they drifted: a
    "power" ring drawn from an arc call is nobody's idea of a maintained icon,
    and every new control meant another approximation. Lucide is a real,
    consistently-drawn set on a 24x24 grid with a 2 px stroke - exactly the
    geometry the design system already asked for - so the icons are now
    downloaded artwork rather than our guesses at it.

    Adding an icon: drop the .svg into Resources/Icons, list it in
    CMakeLists.txt's juce_add_binary_data block, and add an enum entry whose
    name matches the filename stem. Nothing else.
*/
enum class Icon
{
    power,          // BYPASS
    snowflake,      // FREEZE - hold the curve
    maximize,       // FULL view / leave compact
    minimize,       // enter COMPACT
    chevronDown,    // collapse
    chevronUp,      // expand
    chevronLeft,
    chevronRight,
    link,           // LINK - analyse reference alongside mix
    repeat,         // loop
    play,
    pause,
    camera,         // CAPTURE CURVE
    sigma,          // delta / difference
    save,
    undo,
    redo,
    rotateCcw,
    rotateCw,

    numIcons
};

/**
    The glyph as a filled outline: the source stroke has already been applied
    in the icon's own 24x24 space, so the result is filled, never stroked, and
    its line weight stays proportional at any size. Cached after first call.
*/
const juce::Path& get (Icon);

/**
    Draw an icon centred in `bounds`, scaled to fit while keeping its aspect.

    Every call site used to repeat scaleToFit + strokePath with its own stroke
    width, which is why icons came out hairline in the header and fat in the
    drawer. The weight is baked into the path here instead, so it scales with
    the glyph and one call does the whole job.

    `scale` shrinks the glyph inside its box (1.0 fills it); use it for optical
    sizing next to text, not for changing line weight.
*/
void draw (juce::Graphics&, Icon, juce::Rectangle<float> bounds, juce::Colour, float scale = 1.0f);

} // namespace omix::icons
