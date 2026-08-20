#pragma once

#include <juce_graphics/juce_graphics.h>

namespace omix
{

/** Accent-skin selector: copper (default) or blue. The skin changes the
    primary accent colour across the whole UI — spectrum mix curve, A/B
    switch, engaged-button faces, illuminated values, focus rings. */
enum class Skin { copper, blue };

/** Overall brightness: dark (default) or light. The theme changes the
    chassis greys and panel/well gradients. Any theme-skin combination is
    available. */
enum class Theme { dark, light };

/**
    Every colour in openMix, in one place. The factory functions take a Skin
    and a Theme so that any combination of the two is available.

    Nothing outside this struct is allowed to name a hex value. If a drawing
    routine needs a colour that is not here, the colour is missing from the
    design system, not from the caller.
*/
struct Palette
{
    //== Core accents (design §2) ==============================================
    juce::Colour copper;         // primary accent: active controls, values
    juce::Colour copperBright;   // hover, peak states, top of gradients
    juce::Colour copperDeep;     // pressed states, bottom of gradients
    juce::Colour ember;          // highlight glints, LED cores, focus rings

    //== Chassis greys =========================================================
    juce::Colour graphite900;    // deepest recesses, scope wells, meter troughs
    juce::Colour graphite800;    // panel background (base chassis)
    juce::Colour graphite700;    // raised module faces
    juce::Colour graphite600;    // button faces, knob bodies
    juce::Colour graphite500;    // top-edge bevel highlight

    juce::Colour slate300;       // secondary labels, tick marks
    juce::Colour slate100;       // primary label text

    //== Data colours (scopes and analyzers) ==================================
    juce::Colour dataPrimary;    // your mix
    juce::Colour dataReference;  // reference track
    juce::Colour dataTertiary;   // peak hold, true-peak markers, clip flags
    juce::Colour correlationOk;  // positive phase correlation
    juce::Colour correlationWarn;// negative correlation, out-of-phase
    juce::Colour grid;           // frequency/amplitude gridlines
    juce::Colour gridMajor;      // octave lines, 0 dB line

    //== Material gradient stops ==============================================
    // Design §4 specifies these as gradients rather than as tokens, so their
    // stops live here rather than being re-derived from the greys above.
    juce::Colour panelTop, panelMid, panelBottom;        // raised module face
    juce::Colour wellTop, wellBottom;                    // recessed display
    juce::Colour buttonTop, buttonBottom;                // idle button face
    juce::Colour buttonEngagedTop, buttonEngagedBottom;  // copper-anodized face
    juce::Colour knobHighlight, knobMid, knobShadow;     // knob body radial
    juce::Colour meterLow, meterHigh;                    // meter fill gradient

    //== Chassis frame =========================================================
    juce::Colour chassisTop, chassisMid, chassisBottom;
    juce::Colour hairline;       // 1 px material border

    static Palette dark  (Skin skin = Skin::copper);
    static Palette light (Skin skin = Skin::copper);

    /** Bypassed workspace: the mock desaturates and dims everything under the
        header/footer with `filter: saturate(.12) brightness(.72)` (html
        bypassFilter, line 857) rather than swapping to literal greyscale.
        JUCE has no per-component CSS-filter equivalent, so this returns a
        copy with every colour passed through the same saturate/brighten
        multipliers - callers that draw the spectrum or meters swap to it
        while bypassed instead of touching every setColour call individually. */
    Palette bypassedDim() const;
};

/**
    Corner radii, design §5: "Never larger." Exceeding these breaks the
    milled-aluminium read, so every drawing routine takes its radius from here.
*/
namespace radius
{
    constexpr float panel   = 10.0f;
    constexpr float well    =  6.0f;
    constexpr float control =  4.0f;  // buttons and readout fields
    constexpr float chassis = 12.0f;  // the outer frame: .om's own border-radius:12px
}

/**
    The two-layer copper glow of design §2 — a tight core plus a wide bloom.
    Flat single-blur shadows are explicitly not the house style.
*/
namespace glow
{
    constexpr float coreRadius  =  4.0f;
    constexpr float bloomRadius = 18.0f;
    constexpr float coreAlpha   = 0.55f;
    constexpr float bloomAlpha  = 0.28f;
}

/**
    Opacity values that aren't gradient stops or glow layers, but still count
    as design-system values rather than local magic numbers.
*/
namespace alpha
{
    // Loop-select cells and their labels, when there's no playhead to make
    // bar-aligned loop points mean anything (spec §4).
    constexpr float dimmedNoPlayhead = 0.4f;
}

} // namespace omix
