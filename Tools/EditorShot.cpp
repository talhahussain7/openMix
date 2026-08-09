#include "../Source/Core/PluginEditor.h"
#include "../Source/Core/PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdlib>

/**
    Renders the real plugin editor to a PNG offscreen, with no window and no
    host.

    galleryShot next to this one renders the design-system catalogue - the
    specimens, not the chassis. This renders the thing the user actually looks
    at, which is the only way to check that panels do not overflow, that labels
    clear each other, and that a control group reads as a group. Taking a live
    screenshot needs screen-recording permission and a display large enough for
    the window; neither is available on a build machine, and neither is
    deterministic.

    Usage: editorShot [output.png] [width] [height]
*/
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto out = argc > 1
                       ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                       : juce::File::getCurrentWorkingDirectory().getChildFile ("editor.png");

    const auto width  = argc > 2 ? std::atoi (argv[2]) : OpenMixAudioProcessorEditor::baseWidth;
    const auto height = argc > 3 ? std::atoi (argv[3]) : OpenMixAudioProcessorEditor::baseHeight;

    OpenMixAudioProcessor processor;

    // The editor reads meter/analysis snapshots on a timer; prepared with a
    // plausible rate so anything that divides by the sample rate has a real
    // number to work with rather than zero.
    processor.prepareToPlay (48000.0, 512);

    // BYPASS dims and desaturates every analysis pane, which is a change you can
    // only check by looking at it - so the shot can be taken bypassed.
    if (std::getenv ("OPENMIX_SHOT_BYPASS") != nullptr)
        processor.getAPVTS().getParameter (OpenMixAudioProcessor::bypassParamID)->setValueNotifyingHost (1.0f);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    if (editor == nullptr)
    {
        std::fprintf (stderr, "editorShot: no editor\n");
        return 1;
    }

    editor->setSize (width, height);

    // Let the constructor's async work (font loading, the first layout pass,
    // any triggerAsyncUpdate) drain before the pixels are taken - otherwise the
    // shot catches the editor mid-construction.
    for (int i = 0; i < 20; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);

    juce::Image image (juce::Image::ARGB, width, height, true);

    {
        juce::Graphics g (image);
        editor->paintEntireComponent (g, true);
    }

    out.deleteFile();

    auto stream = out.createOutputStream();

    if (stream == nullptr)
    {
        std::fprintf (stderr, "editorShot: cannot write %s\n", out.getFullPathName().toRawUTF8());
        return 1;
    }

    juce::PNGImageFormat png;

    if (! png.writeImageToStream (image, *stream))
    {
        std::fprintf (stderr, "editorShot: PNG encode failed\n");
        return 1;
    }

    // The editor holds a reference to the processor, so it has to go first.
    editor.reset();

    std::printf ("editorShot: wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), width, height);
    return 0;
}
