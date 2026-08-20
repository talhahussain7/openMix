#include "Theme.h"

namespace omix
{

Palette Palette::dark()
{
    Palette p;

    // Core accents, design §2.
    // Primary accent is warm/amber yellow #FFB300, with the hover / pressed /
    // highlight variants derived from it at the same contrast offsets the
    // original orange family used.
    p.copper           = juce::Colour (0xffFFB300);
    p.copperBright     = juce::Colour (0xffFFD166);
    p.copperDeep       = juce::Colour (0xffB57A00);
    p.ember            = juce::Colour (0xffFFE4A0);

    // Chassis greys, design §2.
    p.graphite900      = juce::Colour (0xff0D0F12);
    p.graphite800      = juce::Colour (0xff14171B);
    p.graphite700      = juce::Colour (0xff1C2026);
    p.graphite600      = juce::Colour (0xff252A31);
    p.graphite500      = juce::Colour (0xff333A43);

    p.slate300         = juce::Colour (0xff9A948D);
    p.slate100         = juce::Colour (0xffE0DBD4);

    // Data colours, design §2.
    p.dataPrimary      = p.copperBright;
    p.dataReference    = juce::Colour (0xffF2C94C);
    p.dataTertiary     = juce::Colour (0xffF2C94C);
    p.correlationOk    = juce::Colour (0xff6ED7A0);
    p.correlationWarn  = juce::Colour (0xffE2543A);
    p.grid             = juce::Colour (0xff2C333B);
    p.gridMajor        = juce::Colour (0xff3D4650);

    // Material gradients, design §4 and the HTML mock.
    p.panelTop         = juce::Colour (0xff232830);
    p.panelMid         = juce::Colour (0xff1A1E24);
    p.panelBottom      = juce::Colour (0xff15181D);

    p.wellTop          = juce::Colour (0xff0A0C0F);
    p.wellBottom       = juce::Colour (0xff101317);

    p.buttonTop        = p.graphite600;
    p.buttonBottom     = juce::Colour (0xff1B1F25);

    p.buttonEngagedTop    = juce::Colour (0xffFFC23A);
    p.buttonEngagedBottom = juce::Colour (0xffB57A00);

    p.knobHighlight    = juce::Colour (0xff3A424C);
    p.knobMid          = juce::Colour (0xff20252C);
    p.knobShadow       = juce::Colour (0xff171B21);

    p.meterLow         = p.buttonEngagedBottom;
    p.meterHigh        = p.copperBright;

    // Outer frame, from the mock's .om element.
    p.chassisTop       = juce::Colour (0xff1E232A);
    p.chassisMid       = juce::Colour (0xff101318);
    p.chassisBottom    = juce::Colour (0xff0C0E12);

    p.hairline         = juce::Colours::white.withAlpha (0.045f);

    return p;
}

Palette Palette::bypassedDim() const
{
    // saturate(.12) brightness(.72), applied per colour (html line 857).
    // withMultipliedSaturation/Brightness are the JUCE equivalents of the two
    // CSS filter functions - same math, just not compositor-side.
    const auto dim = [] (juce::Colour c)
    {
        return c.withMultipliedSaturation (0.12f).withMultipliedBrightness (0.72f);
    };

    Palette d = *this;

    d.copper = dim (d.copper);           d.copperBright = dim (d.copperBright);
    d.copperDeep = dim (d.copperDeep);   d.ember = dim (d.ember);

    d.graphite900 = dim (d.graphite900); d.graphite800 = dim (d.graphite800);
    d.graphite700 = dim (d.graphite700); d.graphite600 = dim (d.graphite600);
    d.graphite500 = dim (d.graphite500);

    d.slate300 = dim (d.slate300);       d.slate100 = dim (d.slate100);

    d.dataPrimary = dim (d.dataPrimary);       d.dataReference = dim (d.dataReference);
    d.dataTertiary = dim (d.dataTertiary);     d.correlationOk = dim (d.correlationOk);
    d.correlationWarn = dim (d.correlationWarn);
    d.grid = dim (d.grid);                     d.gridMajor = dim (d.gridMajor);

    d.panelTop = dim (d.panelTop);       d.panelMid = dim (d.panelMid);       d.panelBottom = dim (d.panelBottom);
    d.wellTop = dim (d.wellTop);         d.wellBottom = dim (d.wellBottom);
    d.buttonTop = dim (d.buttonTop);     d.buttonBottom = dim (d.buttonBottom);
    d.buttonEngagedTop = dim (d.buttonEngagedTop);       d.buttonEngagedBottom = dim (d.buttonEngagedBottom);
    d.knobHighlight = dim (d.knobHighlight);   d.knobMid = dim (d.knobMid);   d.knobShadow = dim (d.knobShadow);
    d.meterLow = dim (d.meterLow);       d.meterHigh = dim (d.meterHigh);

    d.chassisTop = dim (d.chassisTop);   d.chassisMid = dim (d.chassisMid);   d.chassisBottom = dim (d.chassisBottom);

    return d;
}

} // namespace omix
