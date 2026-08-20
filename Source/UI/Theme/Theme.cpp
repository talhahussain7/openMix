#include "Theme.h"

namespace omix
{

namespace
{
    /** Accent colours for the copper skin — the house accent since v0.1. */
    struct Accents
    {
        juce::Colour copper;
        juce::Colour copperBright;
        juce::Colour copperDeep;
        juce::Colour ember;
        juce::Colour dataPrimary;
    };

    Accents copperAccents()
    {
        return {
            juce::Colour (0xffE2703A),  // copper
            juce::Colour (0xffFF8A50),  // copperBright
            juce::Colour (0xffA84A21),  // copperDeep
            juce::Colour (0xffFFB07C),  // ember
            juce::Colour (0xffFF8A50),  // dataPrimary
        };
    }

    Accents blueAccents()
    {
        return {
            juce::Colour (0xff3B82F6),  // copper → blue
            juce::Colour (0xff60A5FA),  // copperBright → blueBright
            juce::Colour (0xff1E40AF),  // copperDeep → blueDeep
            juce::Colour (0xff93C5FD),  // ember → blueEmber
            juce::Colour (0xff60A5FA),  // dataPrimary → blueBright
        };
    }

    /** Wire the accent colours into the palette's accent-dependent fields.
        Called from both dark() and light() so the greys diverge but the accent
        logic stays in one place. */
    void applyAccents (Palette& p, Skin skin)
    {
        const auto a = (skin == Skin::blue) ? blueAccents() : copperAccents();

        p.copper         = a.copper;
        p.copperBright   = a.copperBright;
        p.copperDeep     = a.copperDeep;
        p.ember          = a.ember;
        p.dataPrimary    = a.dataPrimary;
    }
}

Palette Palette::dark (Skin skin)
{
    Palette p;

    // Core accents, skin-dependent.
    applyAccents (p, skin);

    // Chassis greys, design §2.
    p.graphite900      = juce::Colour (0xff0D0F12);
    p.graphite800      = juce::Colour (0xff14171B);
    p.graphite700      = juce::Colour (0xff1C2026);
    p.graphite600      = juce::Colour (0xff252A31);
    p.graphite500      = juce::Colour (0xff333A43);

    p.slate300         = juce::Colour (0xff9A948D);
    p.slate100         = juce::Colour (0xffE0DBD4);

    // Data colours (accent already set by applyAccents).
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

    p.buttonEngagedTop    = juce::Colour (0xffF08C55);
    p.buttonEngagedBottom = juce::Colour (0xffC25A28);

    p.knobHighlight    = juce::Colour (0xff3A424C);
    p.knobMid          = juce::Colour (0xff20252C);
    p.knobShadow       = juce::Colour (0xff171B21);

    p.meterLow         = juce::Colour (0xffC25A28);
    p.meterHigh        = juce::Colour (0xffFF8A50);

    // Outer frame, from the mock's .om element.
    p.chassisTop       = juce::Colour (0xff1E232A);
    p.chassisMid       = juce::Colour (0xff101318);
    p.chassisBottom    = juce::Colour (0xff0C0E12);

    p.hairline         = juce::Colours::white.withAlpha (0.045f);

    return p;
}

Palette Palette::light (Skin skin)
{
    Palette p;

    // Core accents, skin-dependent — same accents, different chassis.
    applyAccents (p, skin);

    // Chassis greys — inverted from dark: light surfaces, dark text.
    p.graphite900      = juce::Colour (0xffF8F9FA);   // near-white (well recesses)
    p.graphite800      = juce::Colour (0xffF1F3F5);   // panel background
    p.graphite700      = juce::Colour (0xffE9ECEF);   // raised faces
    p.graphite600      = juce::Colour (0xffDEE2E6);   // button faces
    p.graphite500      = juce::Colour (0xFFCED4DA);   // bevel highlights

    p.slate300         = juce::Colour (0xff6C757D);   // secondary labels
    p.slate100         = juce::Colour (0xff212529);   // primary text

    // Data colours (accent already set by applyAccents).
    p.dataReference    = juce::Colour (0xffB8860B);   // dark gold for contrast on light
    p.dataTertiary     = juce::Colour (0xffB8860B);
    p.correlationOk    = juce::Colour (0xff1B7A4A);   // darker green for light bg
    p.correlationWarn  = juce::Colour (0xFFC0392B);   // muted red for light bg
    p.grid             = juce::Colour (0xFFDEE2E6);   // subtle gridlines
    p.gridMajor        = juce::Colour (0xFFADB5BD);   // stronger gridlines

    // Material gradients — light faces, light wells, light buttons.
    p.panelTop         = juce::Colour (0xFFF8F9FA);
    p.panelMid         = juce::Colour (0xFFF1F3F5);
    p.panelBottom      = juce::Colour (0xFFE9ECEF);

    p.wellTop          = juce::Colour (0xFFE2E6EA);   // wells recede slightly
    p.wellBottom       = juce::Colour (0xFFE9ECEF);

    p.buttonTop        = p.graphite600;
    p.buttonBottom     = juce::Colour (0xFFF1F3F5);

    p.buttonEngagedTop    = juce::Colour (0xFF60A5FA);
    p.buttonEngagedBottom = juce::Colour (0xFF1E40AF);

    p.knobHighlight    = juce::Colour (0xFFE9ECEF);
    p.knobMid          = juce::Colour (0xFFDEE2E6);
    p.knobShadow       = juce::Colour (0xFFF1F3F5);

    p.meterLow         = juce::Colour (0xFF1E40AF);
    p.meterHigh        = juce::Colour (0xFF60A5FA);

    // Outer frame — light chassis.
    p.chassisTop       = juce::Colour (0xFFF8F9FA);
    p.chassisMid       = juce::Colour (0xFFF1F3F5);
    p.chassisBottom    = juce::Colour (0xFFE9ECEF);

    p.hairline         = juce::Colours::black.withAlpha (0.06f);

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
