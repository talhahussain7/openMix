#include "IconPaths.h"

#include <BinaryData.h>

#include <array>
#include <iterator>

namespace omix::icons
{
namespace
{

/** Enum order, matched to the .svg filename stems in Resources/Icons. */
const char* const iconFileStems[] {
    "power", "snowflake", "maximize", "minimize",
    "chevronDown", "chevronUp", "chevronLeft", "chevronRight",
    "link", "repeat", "play", "pause",
    "camera", "sigma", "save", "undo", "redo", "rotateCcw", "rotateCw"
};

static_assert (std::size (iconFileStems) == (size_t) Icon::numIcons,
               "every Icon needs a filename, in enum order");

/** The embedded SVG for a stem, by original filename - the BinaryData symbol
    names are mangled, so matching on the filename we actually shipped is the
    only lookup that cannot silently miss. */
juce::String loadSvgSource (const juce::String& stem)
{
    const auto wanted = stem + ".svg";

    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        if (wanted == BinaryData::getNamedResourceOriginalFilename (BinaryData::namedResourceList[i]))
        {
            int size = 0;

            if (const auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
                return juce::String::fromUTF8 (data, size);
        }
    }

    jassertfalse;   // icon listed in the enum but not in CMake's binary data block
    return {};
}

/** Lucide draws with <path>, <rect> and <circle> and nothing else, so this
    handles those three rather than pulling in the full SVG renderer - we want
    one geometric Path, not a Drawable tree with its own colours and
    transforms to fight. */
void appendElement (juce::Path& path, const juce::XmlElement& element)
{
    const auto tag = element.getTagName();

    if (tag == "path")
    {
        path.addPath (juce::Drawable::parseSVGPath (element.getStringAttribute ("d")));
    }
    else if (tag == "rect")
    {
        const auto x = (float) element.getDoubleAttribute ("x");
        const auto y = (float) element.getDoubleAttribute ("y");
        const auto w = (float) element.getDoubleAttribute ("width");
        const auto h = (float) element.getDoubleAttribute ("height");
        const auto r = (float) element.getDoubleAttribute ("rx");

        if (r > 0.0f)
            path.addRoundedRectangle (x, y, w, h, r);
        else
            path.addRectangle (x, y, w, h);
    }
    else if (tag == "circle")
    {
        const auto r = (float) element.getDoubleAttribute ("r");
        path.addEllipse ((float) element.getDoubleAttribute ("cx") - r,
                         (float) element.getDoubleAttribute ("cy") - r,
                         r * 2.0f, r * 2.0f);
    }

    for (auto* child : element.getChildIterator())
        appendElement (path, *child);
}

/** Stroke in the icon's own 24x24 space and keep the outline, so the 2 px
    Lucide weight scales with the glyph instead of being re-guessed per call
    site. Rounded caps and joins are what the source set is drawn with. */
juce::Path buildIcon (Icon icon)
{
    const auto svg = loadSvgSource (iconFileStems[(size_t) icon]);

    if (svg.isEmpty())
        return {};

    const auto root = juce::XmlDocument::parse (svg);

    if (root == nullptr)
    {
        jassertfalse;
        return {};
    }

    juce::Path outline;
    appendElement (outline, *root);

    juce::Path stroked;
    juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
        .createStrokedPath (stroked, outline);

    return stroked;
}

} // namespace

const juce::Path& get (Icon icon)
{
    // Built once per icon and never mutated afterwards; the UI thread is the
    // only caller (paint routines and the gallery), so no lock is needed.
    static std::array<juce::Path, (size_t) Icon::numIcons> cache;
    static std::array<bool, (size_t) Icon::numIcons> built {};

    const auto index = (size_t) icon;

    if (! built[index])
    {
        cache[index] = buildIcon (icon);
        built[index] = true;
    }

    return cache[index];
}

void draw (juce::Graphics& g, Icon icon, juce::Rectangle<float> bounds, juce::Colour colour, float scale)
{
    auto path = get (icon);

    if (path.isEmpty() || bounds.isEmpty())
        return;

    auto box = bounds.withSizeKeepingCentre (bounds.getWidth() * scale, bounds.getHeight() * scale);

    // Square box: Lucide glyphs are drawn on a square grid, and letting them
    // fit a wide button rectangle would centre them correctly but size them
    // off the wrong axis.
    const auto side = juce::jmin (box.getWidth(), box.getHeight());
    box = box.withSizeKeepingCentre (side, side);

    path.scaleToFit (box.getX(), box.getY(), box.getWidth(), box.getHeight(), true);

    g.setColour (colour);
    g.fillPath (path);
}

} // namespace omix::icons
