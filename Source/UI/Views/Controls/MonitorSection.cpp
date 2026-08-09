#include "MonitorSection.h"

#include "Fonts.h"
#include "Materials.h"

namespace omix
{

const std::array<MonitorSection::ModeEntry, MonitorSection::numModes> MonitorSection::modeButtons {{
    { MonitorProcessor::Mode::stereo, "STEREO" },
    { MonitorProcessor::Mode::mono,   "MONO"   },
    { MonitorProcessor::Mode::mid,    "MID"    },
    { MonitorProcessor::Mode::side,   "SIDE"   }
}};

MonitorSection::MonitorSection (const Palette& p) : livePalette (p), palette (p)
{
    setInterceptsMouseClicks (true, false);
}

void MonitorSection::setMode (MonitorProcessor::Mode newMode, juce::NotificationType notify)
{
    if (mode == newMode)
        return;

    mode = newMode;
    repaint();

    if (notify != juce::dontSendNotification && onModeChanged != nullptr)
        onModeChanged (mode);
}

void MonitorSection::setMonoSumEnabled (bool shouldSum, juce::NotificationType notify)
{
    if (monoSumEnabled == shouldSum)
        return;

    monoSumEnabled = shouldSum;
    repaint();

    if (notify != juce::dontSendNotification && onMonoSumChanged != nullptr)
        onMonoSumChanged (monoSumEnabled);
}

void MonitorSection::resized()
{
    // Proportional for the same reason BandSoloView is: the editor sizes this
    // panel in scaled mock pixels, and the old fixed layout wanted
    // 8 + 14 + 6 + 26 + 6 + 32 + 8 = 100 px in a panel that is 85 px at the
    // default window size. MONO SUM was being pushed off the bottom edge.
    auto bounds = getLocalBounds();

    if (bounds.isEmpty())
        return;

    const auto h = bounds.getHeight();
    bounds = bounds.reduced (juce::jmax (10, h / 9), juce::jmax (6, h / 12));

    headerArea = bounds.removeFromTop (juce::jmax (12, h / 7));
    bounds.removeFromTop (juce::jmax (5, h / 14));

    // The two rows split what is left, with a real gap between them: the mode
    // selector and the mono-sum latch are different kinds of control and were
    // reading as one six-button block.
    const auto rowGap = juce::jmax (6, h / 12);
    const auto rowHeight = (bounds.getHeight() - rowGap) / 2;

    auto modeRow = bounds.removeFromTop (rowHeight);
    const auto gap = juce::jmax (4, h / 16);
    const auto buttonWidth = (modeRow.getWidth() - gap * (numModes - 1)) / numModes;

    for (int i = 0; i < numModes; ++i)
    {
        modeAreas[(size_t) i] = modeRow.removeFromLeft (buttonWidth);

        if (i + 1 < numModes)
            modeRow.removeFromLeft (gap);
    }

    bounds.removeFromTop (rowGap);
    monoSumArea = bounds.removeFromTop (rowHeight);

    headerFontHeight  = juce::jlimit (9.0f, 13.0f, (float) headerArea.getHeight() * 0.82f);
    buttonFontHeight  = juce::jlimit (8.0f, 11.0f, (float) rowHeight * 0.38f);
    monoSumFontHeight = juce::jlimit (10.0f, 15.0f, (float) rowHeight * 0.5f);
}

void MonitorSection::paint (juce::Graphics& g)
{
    const auto& pal = palette;

    omix::materials::drawPanel (g, getLocalBounds().toFloat(), pal);

    omix::materials::drawEngravedText (g, "MONITOR", headerArea.toFloat(),
                                       omix::fonts::sectionHeader (headerFontHeight), pal.slate300,
                                       juce::Justification::centredLeft);

    for (int i = 0; i < numModes; ++i)
    {
        const auto& entry = modeButtons[(size_t) i];
        auto area = modeAreas[(size_t) i].toFloat();
        const auto engaged = entry.mode == mode;

        omix::materials::drawButton (g, area, pal, engaged, false, false, radius::control);

        if (engaged)
            omix::materials::drawIlluminatedText (g, entry.label, area, omix::fonts::controlLabel (buttonFontHeight),
                                                  pal.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, entry.label, area, omix::fonts::controlLabel (buttonFontHeight),
                                               pal.slate300, juce::Justification::centred);
    }

    {
        auto area = monoSumArea.toFloat();
        omix::materials::drawButton (g, area, pal, monoSumEnabled, false, false, radius::control);

        if (monoSumEnabled)
            omix::materials::drawIlluminatedText (g, "MONO SUM", area, omix::fonts::brand (monoSumFontHeight),
                                                  pal.graphite900, juce::Justification::centred);
        else
            omix::materials::drawEngravedText (g, "MONO SUM", area, omix::fonts::brand (monoSumFontHeight),
                                               pal.slate300, juce::Justification::centred);
    }
}

void MonitorSection::mouseDown (const juce::MouseEvent& event)
{
    const auto position = event.getPosition();

    for (int i = 0; i < numModes; ++i)
    {
        if (modeAreas[(size_t) i].contains (position))
        {
            setMode (modeButtons[(size_t) i].mode, juce::sendNotification);
            return;
        }
    }

    if (monoSumArea.contains (position))
        setMonoSumEnabled (! monoSumEnabled, juce::sendNotification);
}

} // namespace omix
