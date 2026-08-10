# openMix — Feature Scope

---

## Analyzer (spectrum)

- Log frequency axis 20 Hz – 20 kHz, dB scale 0 to −90
- Slope control, visible and labeled: 0 / +1 / +3 / +6 dB/oct, default 4.5 perceptual
- Draggable horizontal target line
- Mix (copper) vs reference (cyan) curves overlaid, filled + stroked
- AVG / INST mode toggle with adjustable averaging window (AVG WIN)
- Freeze to hold the current analysis
- Delta band — mix minus reference along the zero line, with plain-language advice readout
- Capture curve from the loaded reference as a new target
- Cursor readout: frequency + level under the pointer
- Range and smoothing trim controls

## Placement guides

- Genre selector and element selector (prev / next)
- Overlaid target zones per element — kick, bass, snare, clap, hat, vocal
- Guides toggle on/off
- Draggable zones, save as custom guide set

## Reference engine

- 8 named reference slots, 4 visible + overflow, `+` to add
- Auto gain-match to −14 LUFS integrated on import (capped under a −10 dBFS peak ceiling), manual GAIN override
- LUFS MATCH one-shot calibration — measures briefly while mix and reference both play, then applies a fixed gain
- BLIND A/B mode — source hidden until you commit
- Large A / B switch, color-coded copper (mix) / cyan (reference)
- LINK toggle to analyze both spectra at once
- 4 loop points (I–IV), switchable with the reference drawer closed
- Loop points bar-aligned to DAW transport
- Time-aligned A/B — same bar in mix and reference
- Text note pinned to each loop point
- Collapsible reference drawer

## Waveform / time

- Full-track waveform with playhead and elapsed / total readout
- Loop region shading with draggable handles
- Snapshot compare — today's mix against a stored previous bounce
- Crest / DR indicator

## Vectorscope

- Circular goniometer well with radial grid, density-warmed cloud
- Width / zoom slider
- Correlation bar, −1 (warn) to +1 (ok), with numeric readout
- Bass-mono / low-end width readout

## Band isolation

- Numbered band-solo buttons mapped to hotkeys 1–8
- Right-click any band to edit its frequency range
- Draggable band edges for arbitrary custom ranges
- Solo applies to mix and reference together

## Monitoring

- Stereo / mono / mid-side monitor toggles
- MONO SUM as a dedicated button
- Speaker emulation presets — studio, laptop, earbuds, club

## Metering

- Input and output meters bracketing the workspace permanently
- Peak and true-peak (dBTP)
- Short-term and integrated LUFS
- PLR
- Peak-hold line falling at 12 dB/s

## Layout & chrome

- Swappable scopes — click any mini-scope in the left rail to promote it to main
- Mini-scope stack always visible (spectrum / waveform / vectorscope)
- Full-view toggle for the main scope
- Collapse / expand for the lower pane
- Preset name field with prev / next and SAVE
- Dark and light theme, plus one alternate skin
- Compact mode
- All settings persisted between sessions
