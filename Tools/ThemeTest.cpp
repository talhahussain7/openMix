/*
    Theme checks: the primary accent color is warm/amber yellow #FFB300
    rather than the original orange, across the palette tokens and the
    material gradient stops derived from them.

    The palette is the single source of truth for every accent in the UI -
    buttons, toggles, selection indicators, hover/active states, highlights,
    meter fills and data traces all read their colour from here. If these
    tokens are the new amber, the whole UI is amber; if any one of them is
    still the old orange, that element is still orange on screen.

    Exit code is the result.
*/

#include "../Source/UI/Theme/Theme.h"

#include <cstdio>
#include <cstdlib>

namespace
{
    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }
}

int main()
{
    omix::Palette p = omix::Palette::dark();

    //== Primary accent ========================================================
    // The headline acceptance criterion: the primary accent is the specified
    // warm/amber yellow, not the original orange.
    check (p.copper == juce::Colour (0xffFFB300),
           "copper (primary accent) is #FFB300 warm/amber yellow");

    //== Accent family ========================================================
    // copperBright / copperDeep / ember are the hover, pressed and highlight
    // variants of the same accent - they all have to move to amber together
    // or the engaged button glows orange while the idle one is already yellow.
    check (p.copperBright == juce::Colour (0xffFFD166),
           "copperBright (hover/peak) is the amber bright variant");
    check (p.copperDeep == juce::Colour (0xffB57A00),
           "copperDeep (pressed) is the amber deep variant");
    check (p.ember == juce::Colour (0xffFFE4A0),
           "ember (highlight glints) is the amber pale variant");

    //== Material gradient stops ==============================================
    // The engaged-button gradient and the meter fill gradient are specified as
    // explicit stops rather than derived from the accent tokens, so they have
    // to be migrated by hand as well.
    check (p.buttonEngagedTop == juce::Colour (0xffFFC23A),
           "buttonEngagedTop is the amber engaged-top gradient stop");
    check (p.buttonEngagedBottom == juce::Colour (0xffB57A00),
           "buttonEngagedBottom is the amber engaged-bottom gradient stop");

    //== Data / meter colours that track the accent ===========================
    // dataPrimary, meterLow and meterHigh were set to the old copperBright /
    // copperDeep values - they have to follow the accent or the waveform trace
    // and the meter bar still render in orange.
    check (p.dataPrimary == p.copperBright,
           "dataPrimary tracks copperBright (amber)");
    check (p.meterHigh == p.copperBright,
           "meterHigh tracks copperBright (amber)");
    check (p.meterLow == p.buttonEngagedBottom,
           "meterLow tracks buttonEngagedBottom (amber deep)");

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
