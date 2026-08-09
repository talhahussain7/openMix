#pragma once

#include <juce_graphics/juce_graphics.h>

namespace omix::fonts
{

/**
    The five typographic roles of design §3, and nothing else. Weight, tracking
    and family are baked in here so that call sites only ever choose a size —
    a call site that picks its own weight is a call site that will drift.

    Inter, Inter Tight and JetBrains Mono ship as variable fonts, so a single
    embedded file covers every weight we need via the 'wght' axis. Chakra Petch
    has no variable build, so its SemiBold instance is embedded directly.

    All four families are SIL Open Font License 1.1; the licence texts sit
    beside the fonts in Resources/Fonts and are embedded alongside them.
*/

/**
    Global type scale, applied to every role below.

    Design §3 quotes its sizes in the mock's 1600 px frame, and the plugin opens
    at 1280 — so every label was rendering at 0.8x the size it was drawn at, and
    a 9 px control label became 7 px. This puts the intended size back and adds a
    little on top: the mock's figures are tight for a plugin you read while
    working, not a screenshot you look at up close.

    Change this rather than the numbers at the call sites; the ratios between the
    five roles are part of the design, and per-site fixes would break them.
*/
constexpr float scale = 1.34f;

/** Brand wordmark — Chakra Petch 600. Design §3: lowercase "open", "Mix" in copper. */
juce::Font brand (float height);

/** Section headers — Inter Tight 600, uppercase, 0.18em tracking. 11–12 px. */
juce::Font sectionHeader (float height = 11.0f);

/** Control labels — Inter Tight 500, uppercase, 0.14em tracking. 9–10 px. */
juce::Font controlLabel (float height = 9.0f);

/** Numeric readouts — JetBrains Mono 500. Monospaced, so figures are tabular
    by construction: a readout that changes width as audio plays destroys the
    hardware illusion (design §3). 12–14 px. */
juce::Font readout (float height = 12.0f);

/** Body and tooltips — Inter 400, sentence case. 12–13 px. */
juce::Font body (float height = 12.0f);

} // namespace omix::fonts
