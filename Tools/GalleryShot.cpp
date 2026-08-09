#include "../Source/UI/Views/Gallery/GalleryView.h"

#include <juce_gui_basics/juce_gui_basics.h>

/**
    Renders the design system gallery straight to a PNG at full 1680x1060,
    with no window involved.

    A live screenshot cannot do this on a laptop display — the plugin window is
    larger than the screen in logical points, so the capture would be clipped or
    scaled. Rendering offscreen also makes the output deterministic: the same
    build always produces the same pixels, which is what makes a comparison
    against the static HTML mock meaningful.

    Usage: galleryShot [output.png]
*/
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto out = argc > 1
                       ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                       : juce::File::getCurrentWorkingDirectory().getChildFile ("gallery.png");

    // Deliberately not the editor's base size. This is a catalogue, not the
    // chassis: it needs room to lay every state out side by side. True scale
    // comes from the specimens themselves - an 80 px knob is drawn at 80 px
    // whatever the canvas is - so the canvas is free to be as large as the
    // catalogue needs.
    constexpr int width  = 1680;
    constexpr int height = 900;

    const auto palette = omix::Palette::dark();

    omix::GalleryView gallery { palette };
    gallery.setSize (width, height);

    juce::Image image (juce::Image::ARGB, width, height, true);

    {
        juce::Graphics g (image);
        gallery.paintEntireComponent (g, false);
    }

    out.deleteFile();

    auto stream = out.createOutputStream();

    if (stream == nullptr)
    {
        std::fprintf (stderr, "galleryShot: cannot write %s\n", out.getFullPathName().toRawUTF8());
        return 1;
    }

    juce::PNGImageFormat png;

    if (! png.writeImageToStream (image, *stream))
    {
        std::fprintf (stderr, "galleryShot: PNG encode failed\n");
        return 1;
    }

    std::printf ("galleryShot: wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), width, height);
    return 0;
}
