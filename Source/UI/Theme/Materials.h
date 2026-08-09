#pragma once

#include "Theme.h"

namespace omix::materials
{

/**
    Every material in the design system as a free drawing routine. These are the
    primitives; OpenMixLookAndFeel routes standard JUCE widgets through them, and
    bespoke components (scopes, meters, readouts) call them directly.

    Design §1 rule 1 — one light source, top-left and warm — is baked into every
    routine here: highlights on top edges, shadows on bottom edges. No caller
    gets to invert it.
*/

//==============================================================================
/** CSS blur radii are roughly twice JUCE's shadow radius for the same visual
    weight, so the design doc's numbers convert through here rather than being
    hand-tuned per call site. */
constexpr float cssBlurToShadowRadius (float cssBlurPx) { return cssBlurPx * 0.5f; }

//==============================================================================
/** The outer frame the whole plugin sits in. Not a panel — it is the case. */
void drawChassis (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&);

/** Raised module face (design §4). Sits *on* the chassis: outer drop shadow,
    1 px light bevel along the top, dark line along the bottom.
    @param active  adds the copper wash along the top edge that marks the
                   module currently being driven. */
void drawPanel (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&, bool active = false);

/** Recessed display, scope or meter track (design §4). Sits *into* the panel:
    inner shadow at the top, faint light line at the bottom, plus a 1 px glass
    edge along the top inner border. */
void drawWell (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&,
               float cornerRadius = radius::well);

/** Button face (design §4). Idle and engaged are the sharpest contrast in the
    whole UI: engaged is copper-anodized, glowing, and inset along the bottom so
    it reads as depressed *and* lit rather than merely recoloured. */
/** @param accent  engaged-state colour to anodize with, instead of the usual
                   copper (BYPASS's red, mock html line 860: #E2543A/#8E2C18).
                   Transparent (the default) means "use copper as normal". */
void drawButton (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&,
                 bool engaged, bool hover = false, bool pressed = false,
                 float cornerRadius = radius::control,
                 juce::Colour accent = juce::Colour());

/** Knob body with a copper arc indicator sweeping the outer ring and a single
    dot marker at the pointer (design §4). Primary knobs are 72–88 px, trim
    knobs 40–48 px; the routine scales its ring and marker from the bounds.
    @param proportion  0–1 position along the arc. */
void drawKnob (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&,
               float proportion,
               float startAngleRadians = juce::MathConstants<float>::pi * 1.2f,
               float endAngleRadians   = juce::MathConstants<float>::pi * 2.8f);

/** Vertical fader: 4 px recessed track, ridged copper-tinted cap with three
    ember hairlines, ticks at 30% alpha with only the ends labelled (design §4).
    @param proportion  0–1, measured from the bottom of the track. */
void drawFader (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&, float proportion);

/** Vertical meter bar in a well (design §4). The top 3 dB of the scale render
    in the tertiary data colour, anything at or above 0 dBFS in the warn colour,
    and the peak hold is a 2 px ember line.

    Levels are in dB rather than proportions so that the 3 dB warning band stays
    correct whatever scale the caller chooses. */
void drawMeter (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&,
                float levelDb, float peakHoldDb,
                float floorDb = -60.0f, float ceilingDb = 0.0f);

/** The printed scale that sits to the left of a meter, 9 px mono (design §4). */
void drawMeterScale (juce::Graphics&, juce::Rectangle<float> bounds, const Palette&,
                     float floorDb = -60.0f, float ceilingDb = 0.0f, float stepDb = 12.0f);

//==============================================================================
/** Engraved text — labels. Cut *into* the surface with a 1 px dark bottom edge.
    Design §3: labels are engraved, values are illuminated, never both on one
    element. The two treatments are separate functions so they cannot be mixed. */
void drawEngravedText (juce::Graphics&, const juce::String& text, juce::Rectangle<float> area,
                       const juce::Font&, juce::Colour, juce::Justification);

/** Illuminated text — values. Lit from within with the two-layer copper glow.
    Design §9 forbids glow on text under 10 px, so below that the glow is
    dropped automatically and the text simply draws flat. */
void drawIlluminatedText (juce::Graphics&, const juce::String& text, juce::Rectangle<float> area,
                          const juce::Font&, juce::Colour, juce::Justification,
                          float glowStrength = 1.0f);

/** The two-layer copper glow of design §2, applied to an arbitrary path.
    Never a single flat blur. */
void drawGlow (juce::Graphics&, const juce::Path&, juce::Colour, float strength = 1.0f);

} // namespace omix::materials
