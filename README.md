# openMix

> A mix-analysis plugin — spectrum matching, reference A/B, and metering in one window, so you can stop tabbing between four separate tools.

## Status

**Pre-alpha, under active development.** Core DSP engines (spectrum, loudness, stereo, waveform, reference playback, band isolation, transport sync) and UI views are implemented and covered by unit tests, but the plugin has not shipped a build for daily mixing use. Expect breaking changes and incomplete features. Not yet suitable for production sessions.

## Overview

openMix is an analysis-only plugin: it never alters the signal outside the monitor path. It exists to collapse the usual mixing-analysis workflow — a spectrum analyzer, a loudness meter, a goniometer, and a reference-track player as separate plugins — into a single window, with the reference/target curve and the current mix always visible together.

Core functionality:
- Real-time spectrum analysis with a slope-compensated target curve and a delta readout against a loaded reference
- Reference track management with gain matching, blind A/B, and loop-point A/B against the DAW transport
- Stereo field analysis (goniometer, correlation, bass-mono width)
- Full-track waveform with loop regions and a snapshot compare against a stored bounce
- Per-band solo/isolation and mono/mid-side monitoring
- Standard loudness and peak metering (LUFS, dBTP, PLR)

Built for engineers doing mix and master-bus analysis who want reference comparison and metering without breaking focus to switch plugin windows.

<p align="center">
  <img src="docs/images/screenshot-dark.png" alt="openMix spectrum analyzer, dark theme, with placement guides overlaid on a mix" width="800">
</p>

<p align="center">
  <img src="docs/images/screenshot-light.png" alt="openMix spectrum analyzer, light theme, showing the vocal placement guide" width="49%">
  <img src="docs/images/screenshot-compact.png" alt="openMix in compact mode, showing meters, spectrum, and band solo only" width="20%">
</p>

### Scope

openMix analyzes and monitors audio; it does not process or color the signal that passes through to the DAW output. It is not a compressor, EQ, or limiter — no static or dynamic processing is applied to the plugin's audio output. Genre-based placement guides are advisory overlays, not automated correction.

The monitor-path controls (A/B reference playback, mono/mid/side, band-solo) are the one exception, by design: they replace or fold down what reaches the DAW output so you can listen through them live. Meters always read the true mix regardless of these controls, but a host that bounces or renders live output while B, a mono/mid/side mode, or a band solo is engaged captures the monitor-path signal, not the original mix — return these controls to neutral before bouncing.

## Features

See [docs/features.md](docs/features.md) for the full, current feature list. Summary by area:

- **Analyzer** — log-frequency spectrum, adjustable slope target, AVG/INST modes, freeze, delta band vs. reference
- **Placement guides** — genre/element target zones (kick, bass, snare, clap, hat, vocal), draggable and savable
- **Reference engine** — 8 reference slots, auto gain-match, LUFS-matched and blind A/B, 4 bar-aligned loop points
- **Waveform** — full-track view with loop regions, snapshot compare, crest/DR indicator
- **Vectorscope** — goniometer with correlation and bass-mono width readouts
- **Band isolation** — 8-band solo (hotkeys 1–8) with custom, draggable band edges
- **Monitoring** — stereo/mono/mid-side, mono sum, speaker emulation presets
- **Metering** — peak, true-peak, short-term/integrated LUFS, PLR
- **Layout** — swappable scopes, dark/light themes, compact mode, persisted state

## Tech Stack

- **Language:** C++20
- **Framework:** [JUCE](https://juce.com/) (audio_utils, audio_formats, dsp, opengl modules)
- **Build system:** CMake ≥ 3.22
- **Formats:** AU, VST3, Standalone
- **Platform:** macOS 12+, universal binary (Apple Silicon + Intel)
- **Fonts/icons:** SIL OFL 1.1 typefaces and Lucide (ISC) icons, embedded as binary data

## Getting Started

Prebuilt alpha builds (AU, VST3, Standalone — unsigned, not notarized) are published on the [Releases](../../releases) page for tagged versions. To build from source:

### Prerequisites

- macOS 12.0 or later
- Xcode with command-line tools
- CMake 3.22+
- A checkout of [JUCE](https://github.com/juce-framework/JUCE) as a sibling directory to this project (`../JUCE` relative to the repo root — not a submodule)

### Installation

```sh
# Clone the repo alongside a JUCE checkout
git clone [REPOSITORY_URL] openMix
git clone https://github.com/juce-framework/JUCE.git

cd openMix

# Configure and build
cmake -B build -G Xcode
cmake --build build --config Release

# Run the unit test suite (spectrum, loudness, stereo, waveform, reference,
# transport sync, guide store, monitor, band isolation)
ctest --test-dir build
```

Built plugin bundles (AU/VST3) are copied to your system plugin folders automatically (`COPY_PLUGIN_AFTER_BUILD`); the Standalone app is built alongside them in `build/openMix_artefacts/`.

## License

[GNU AGPLv3](LICENSE). openMix builds on [JUCE](https://juce.com/), which is free to use under AGPLv3 or under a paid JUCE commercial license; this project uses the AGPLv3 path, so openMix itself is licensed the same way. Embedded fonts (SIL OFL 1.1) and icons (Lucide, ISC) carry their own permissive licenses, included alongside them in `Resources/`.
