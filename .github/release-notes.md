# Three — Three-Engine Monosynth for disting NT

**Three** (`GUID: Thre`) is a single-slot monophonic synthesizer plug-in for Expert Sleepers **disting NT** combining three synthesis engines (**Vector**, **Halyard**, and **Strata**) with a shared CV/Gate + MIDI controller and stereo Delay + Reverb FX rack.

## Requirements

- Expert Sleepers disting NT firmware **1.15.0 or later** (plug-in API v13)

## Package Contents (`three_synth.zip`)

- `programs/plug-ins/three_synth.o` — ARM Cortex-M7 plug-in object
- `presets/Three/` — 6 curated starter presets (two per engine):
  - `vector_copper_bass.json`
  - `vector_acid_relay.json`
  - `halyard_berlin_relay.json`
  - `halyard_bell_foundry.json`
  - `strata_copper_current.json`
  - `strata_glass_orchard.json`

## Installation

1. Download `three_synth.zip` from this release.
2. Extract `three_synth.zip` directly onto the root of your disting NT MicroSD card so the files land at:
   - `/programs/plug-ins/three_synth.o`
   - `/presets/Three/*.json`
3. Reinsert the MicroSD card and rescan plug-ins or reboot the module.
4. Load **Three** as an algorithm or open any starter preset from `/presets/Three/` in the disting NT preset menu.

See [README.md](https://github.com/thorinside/three_synth/blob/main/README.md) in [thorinside/three_synth](https://github.com/thorinside/three_synth) for full parameter tables, CV/Gate + MIDI routing details, and patch recipes.
