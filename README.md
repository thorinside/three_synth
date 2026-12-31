# Three — Three-Engine Monosynth for disting NT

[**Start here: Play Three on the disting NT**](docs/PLAYING.md) — Install the plug-in, play your first note with MIDI or CV, and explore all three sounds with pictures.

**Three** (`GUID: Thre`) is a monophonic, single-slot synthesizer plug-in for the Expert Sleepers **disting NT** combining three distinct semi-modular synthesis engines—**Vector**, **Halyard**, and **Strata**—behind one shared external CV/Gate + MIDI performance controller and one shared stereo Delay + Reverb FX rack.

It has no internal step sequencer by design: drive it from an external Eurorack sequencer, a MIDI controller/sequencer, or an upstream disting NT algorithm over Aux buses.

---

## Requirements & Installation

- **Firmware:** Expert Sleepers disting NT firmware **1.15.0 or later** (uses plug-in API v13 for 64 logical buses and dynamic parameter pages).
- **Package:** Get `three_synth.zip` from [GitHub Releases](https://github.com/thorinside/three_synth/releases) or [download a build before the first release](docs/PLAYING.md#get-a-build-before-the-first-release). Extract it directly onto the root of your disting NT MicroSD card. This installs the plug-in at `/programs/plug-ins/three_synth.o` and all six starter presets directly under `/presets/Three/`. With the rack off, reinsert the card and then switch on.
- **Manual installation:** Copy `three_synth.o` to `/programs/plug-ins/three_synth.o` and copy the six starter `.json` presets from `presets/` into `/presets/Three/` on the MicroSD card. With the rack off, reinsert the card and then switch on.

---

## The Three Engines

Select the active engine on the **Main** page with `Engine` (`Vector`, `Halyard`, or `Strata`; default: **Halyard**). Each engine keeps its own independent parameter values and 8 modulation routes, and switching engines automatically swaps the visible parameter pages.

- **Click-safe engine switching:** Switching `Engine` performs a ~12 ms crossfade and hands the currently held note state to the incoming engine.
- **Shared FX tail bridging:** Delay and reverb buffers are never cleared on an engine switch. Because **Vector** and **Strata** have no reverb controls, switching away from **Halyard** sets reverb send to `0` while allowing Halyard's existing reverb tail to decay naturally.

### Halyard (Default) — Semi-Modular Voice
- **Oscillators & sources:** Two band-limited VCOs (`Tri`, `Saw`, `Pulse` with modulatable width, `Sine`), octave range `32'`–`2'`, VCO 2 semitone (`-12..+12 st`) and fine (`-50..+50 ct`), square sub oscillator (one octave below VCO 1, tracking VCO 1 pitch mod), white noise through a 1.8 kHz `-7 dB` high-shelf filter, and a ring modulator.
- **Ring normalization:** By default, `Ring A` receives VCO 1 and `Ring B` receives VCO 2. Assigning any patch route whose destination is `Ring A` or `Ring B` mutes that default normaled feed—allowing VCA-gated FM modulation (such as *Bell Foundry*) and noise/mod percussion (such as *One-Voice Drums*).
- **Filter & saturation:** Squared-gain mixer → 14 Hz DC blocker → pre-filter drive (`2×` oversampled `tanh`) → stable 4-mode filter (`Low 24`, `Low 12`, `Band`, `High`) with bipolar `Env 1` and `Key Track` → post-filter `2×` saturation.
- **Envelopes & modulation:** Two ADSR envelopes (`Env 1` filter, `Env 2` amp) with continuous retrigger pinning and accent peak scaling; two LFOs with modulatable rates; per-note S&H random; **separate exponential pitch (`1 Pitch`, `2 Pitch`) and linear FM in Hz (`1 Lin FM`)**; 8 patch routes across 15 sources × 15 destinations using a squared depth taper (`sign(d) * d²`); equal-power stereo pan; trim; delay (with modulatable delay time); and FDN room reverb.

### Vector — Dual-VCO Acid / Lead Voice
- **Oscillators:** Two band-limited oscillators (`Saw`, `Square`, `Tri`, `Sine`), independent `32'`–`2'` octaves and mix levels, plus Osc B fine detune (`-50..+50 ct`).
- **Signal order:** Oscillator mix → lowpass filter → **post-filter** `2×` oversampled `tanh` drive → modulatable VCA → hard-wired exponential ADSR → accent gain (`0.79` normal to `1.0` accented). Placing drive after the filter preserves gritty harmonics even at low cutoff settings.
- **Modulation & echo:** Fixed sine LFO scaled by global `V: LFO Depth` before the matrix, S&H random per non-legato trigger, 8 linear modulation routes across 5 sources (`LFO`, `Env`, `Accent`, `Random`, `Key CV`) × 5 destinations (`Pitch`, `Osc B`, `Cutoff`, `VCA`, `Echo`), and LP-filtered echo.

### Strata — Glassy / FM-Tinged Voice
- **Oscillators:** Two band-limited oscillators (`Saw`, `Square`, `Tri`, `Sine`) with **A/B crossfade** (`S: Mix A/B`), Osc B tuning (`-24.00..+24.00 st`), sine sub oscillator (`0.5×` pitch), and white noise.
- **Signal order:** Mix → lowpass filter with hard-wired envelope contour (`-4.00..+6.00 oct`) and **hard-wired accent brightness (`+760 ct`)** → post-filter `2×` `tanh` drive → ADSR VCA → post-VCA gain with **hard-wired accent pop (`+0.36`)**.
- **Modulation & echo:** Multi-wave LFO, single ADSR with legato level hold (tied notes over either CV/Gate or overlapping MIDI freeze the envelope at its current level until release instead of decaying to sustain), ~2.67 ms `B audio` delay tap for audio-rate FM without algebraic feedback loops, 8 linear modulation routes across 6 sources (`LFO`, `Env`, `Rand`, `Accent`, `Key`, `B audio`) × 6 destinations (`Pitch`, `B tune`, `Cutoff`, `Res`, `Level`, `Echo`), and LP-filtered echo.

---

## External Control: Auto CV/MIDI & Routing

**Three** exposes **4 dedicated CV bus inputs** on the **Routing** page (all default to `None`). Ordinary knob modulation (Cutoff, Resonance, Drive, LFO Rate, FX Mix, etc.) uses the disting NT's built-in **CV / MIDI Mapping** system.

| Input | Default | Behavior |
|---|---|---|
| `Pitch CV` | `None` (0) | 1 V/Oct. `0 V` maps to `0V Note` (default **MIDI note 48 / 130.81 Hz**, C3 in C4=60 convention). |
| `Gate CV` | `None` (0) | Schmitt trigger: rises above **1.5 V**, falls below **1.0 V** (1.0–1.5 V dead band rejects chatter). |
| `Accent/Vel CV` | `None` (0) | 0–5 V normalized to 0–100% continuously feeds the modulation matrix `Accent` source; voltages `>= Accent thresh` (default **2.5 V**) engage the full hard-wired accent in each engine (Vector accent gain `1.0`, Halyard full `Env 1`/`Env 2` peaks, Strata `+760 ct` cutoff and `+0.36` post-VCA gain), while voltages below `Accent thresh` leave the hard-wired accent off (Vector `0.79`, Halyard peaks attenuated by `H: Accent`, Strata `+0 ct` / `0.82`). |
| `Vel/Mod CV` | `None` (0) | 0–5 V maps to `0..1` (clamped `±1` for bipolar ±5 V CV), feeding Halyard's `Vel/Mod` patch source. |

### Auto CV/MIDI Ownership Rule
- **When `Gate CV` is assigned (buses 1–64):** CV Gate owns note triggering and release.
  - Rising edge above 1.5 V triggers a new note (retriggering envelopes and sampling S&H random). A brief 3 ms onset window after each gate rise absorbs slightly late or analog-settling CV: in Vector and Halyard (`H: Legato = On`), `Pitch CV` tracks directly during the window so detached notes start on pitch rather than gliding (and Vector ignores small CV noise `< 12 ct / ~10 mV` when deciding whether to engage slide); in Strata, `Pitch CV` arriving or settling during the 3 ms onset window does not freeze the envelope, and small held-note `Pitch CV` noise within the `25 ct / ~21 mV` deadband (covering up to `±12 ct` peak noise) does not trigger a tie hold; in Halyard (both `H: Legato = On` and `Off`), `Accent/Vel CV` crossing `Accent thresh` during the window smoothly engages the full `Env 1` / `Env 2` accented peaks and sustain levels, while accent changes after the window or on tied notes do not re-accent a held note.
  - While Gate stays high (after the onset window), `Pitch CV` (if assigned) tracks continuously for legato glides without retriggering envelopes; in Strata, a held-gate `Pitch CV` note change exceeding the `25 ct` deadband freezes the envelope at its current level until Gate falls (matching an overlapping MIDI tie), while MIDI Pitch Bend does not trigger a hold. If `Pitch CV` is `None`, the active or last-played MIDI note supplies pitch (latched across MIDI Note Off so releasing a MIDI key while `Gate CV` stays high or retriggers keeps that note's pitch, falling back to `0V Note` before any MIDI note has been played) while CV Gate still owns gating.
  - MIDI Note On/Off messages do not gate or release the voice while `Gate CV` is assigned.
- **When `Gate CV` is `None` (0):** MIDI owns note gating on the selected `MIDI channel` (`Omni` or `1..16`) using a 128-note last-note priority stack and **CC 64 Sustain** (`>= 64`).
  - Overlapping MIDI notes glide legato without retriggering envelopes (in Halyard, setting `H: Legato = Off` retriggers on overlap; in Strata, an overlapping MIDI note holds the envelope at its current level until release, while MIDI Pitch Bend does not).
  - If `Pitch CV` is also assigned while `Gate CV` is `None`, `Pitch CV` acts as a V/Oct transpose offset added to the active or last-released MIDI note (so release tails stay on the released note plus transpose; before any MIDI note has been played, pitch falls back to `0V Note + Pitch CV`).
- **MIDI Pitch Bend** (`0xE0`, scaled by `Bend range`, default `±2 st`) is always active in both CV and MIDI modes.
- **MIDI fallbacks when CV buses are `None`:**
  - `Accent/Vel CV = None`: MIDI velocity (`vel / 127`) continuously feeds the modulation matrix `Accent` source, while velocity `>= 100` engages the full hard-wired accent path (velocity `< 100` leaves the hard-wired accent off).
  - `Vel/Mod CV = None`: uses MIDI **CC 1 (Mod Wheel)** when non-zero, otherwise falls back to the active MIDI note velocity.

### Panic Messages
**Three** responds to the following MIDI channel-mode, realtime, and setup events:
- **CC 123 (All Notes Off)**, MIDI Realtime **Stop (`0xFC`)**, and changing **`MIDI channel`**: soft MIDI reset — clears held MIDI notes, sustain pedal, pitch bend, and CC 1. When `Gate CV` is `None`, this triggers normal envelope release. When `Gate CV` is assigned and held high, the CV-held note continues sounding uninterrupted without retriggering (removing only any active MIDI pitch bend).
- **CC 120 (All Sound Off)** and MIDI Realtime **System Reset (`0xFF`)**: hard panic — performs the same MIDI state reset, applies an internal fast anti-click fade (~5–9 ms, separate from the user envelope `Release` parameter), and clears the shared delay and reverb buffers. If `Gate CV` is currently held high, the voice latches off until the CV gate drops below 1.0 V and rises above 1.5 V again.

### Audio Outputs & Level Ceiling
- Stereo **`Output L`** (default Output 1 / bus 13) and **`Output R`** (default Output 2 / bus 14), each with independent **`Add` / `Replace`** mode (default `Add`).
- Each engine passes through its own soft limiter and output DC blocker before scaling to **±5 V (10 Vpp)** nominal full scale. This ±5 V ceiling bounds **Three**'s own output contribution; in `Add` mode, pre-existing audio already on the destination bus sums on top of it.

---

## Parameter Reference

### Common Parameters (Always Available)

| Page | Parameter | Range | Default | Notes |
|---|---|---|---|---|
| Main | `Engine` | `Vector`, `Halyard`, `Strata` | `Halyard` | Switches engine (12 ms crossfade) and updates pages |
| Main | `Volume` | `0..100 %` | `70 %` | Shared master output level |
| Routing | `Output L` / `Output L mode` | Bus `1..64` / `Add`, `Replace` | `Output 1` / `Add` | Left stereo output bus and mix mode |
| Routing | `Output R` / `Output R mode` | Bus `1..64` / `Add`, `Replace` | `Output 2` / `Add` | Right stereo output bus and mix mode |
| Routing | `Pitch CV` | `None`, Bus `1..64` | `None` | 1 V/Oct pitch (or transpose when `Gate CV = None`) |
| Routing | `Gate CV` | `None`, Bus `1..64` | `None` | Schmitt gate (`>1.5 V` rise, `<1.0 V` fall) |
| Routing | `Accent/Vel CV` | `None`, Bus `1..64` | `None` | 0–5 V accent/velocity lane |
| Routing | `Vel/Mod CV` | `None`, Bus `1..64` | `None` | 0–5 V / ±5 V external mod lane |
| Routing | `MIDI channel` | `Omni`, `1..16` | `Omni` | MIDI channel filter (changing channels clears held MIDI state without interrupting a CV-held note) |
| Routing | `0V Note` | MIDI `0..127` | `48` (C3, 130.81 Hz) | Pitch CV 0 V reference note |
| Routing | `Bend range` | `1..24 st` | `2 st` | MIDI Pitch Bend range |
| Routing | `Accent thresh` | `0.5..5.0 V` | `2.5 V` | Binary threshold on `Accent/Vel CV` for each engine's hard-wired accent path (off below, full at/above); matrix `Accent` source stays continuous 0–5 V |

### Halyard Pages (9 Pages Active When `Engine = Halyard`)

| Page | Parameters (Default / Range) |
|---|---|
| **Main** | `Engine`, `H: Flt Mode` (`Low 24` / `Low 24, Low 12, Band, High`), `H: Cutoff` (`2.40 kHz` / `20 Hz..18.0 kHz`), `H: Reso` (`15%` / `0..100%`), `H: Env1 Amt` (`25%` / `-100..100%`), `H: Key Track` (`30%` / `0..100%`), `H: Drive` (`20%` / `0..100%`), `Volume` |
| **VCO** | `H: VCO1 Wave` (`Saw` / `Tri, Saw, Pulse, Sine`), `H: VCO1 Range` (`8'` / `32'..2'`), `H: VCO1 Width` (`50%` / `0..100%`), `H: VCO2 Wave` (`Saw`), `H: VCO2 Range` (`8'`), `H: VCO2 Semi` (`0 st` / `-12..12 st`), `H: VCO2 Fine` (`+6 ct` / `-50..50 ct`), `H: VCO2 Width` (`50%`) |
| **Mixer** | `H: VCO1 Mix` (`80%`), `H: VCO2 Mix` (`0%`), `H: Sub Mix` (`0%`), `H: Noise Mix` (`0%`), `H: Ring Mix` (`0%`), `H: Trim` (`100%` / `5..400%`) |
| **Envelopes** | `H: E1 Attack` (`3.0 ms` / `1 ms..5.00 s`), `H: E1 Decay` (`350 ms` / `10 ms..8.00 s`), `H: E1 Sustain` (`20%`), `H: E1 Release` (`250 ms` / `10 ms..8.00 s`); `H: E2 Attack` (`3.0 ms`), `H: E2 Decay` (`400 ms`), `H: E2 Sustain` (`70%`), `H: E2 Release` (`200 ms`) |
| **LFO & Play** | `H: LFO1 Wave` (`Sine` / `Sine, Tri, Saw, Square`), `H: LFO1 Rate` (`5.00 Hz` / `0.03..40.0 Hz`), `H: LFO2 Wave` (`Tri`), `H: LFO2 Rate` (`0.20 Hz` / `0.03..40.0 Hz`), `H: Glide` (`0 ms` / `0..1000 ms`), `H: Legato` (`On` / `Off, On`), `H: Accent` (`50%` / `0..100%`) |
| **FX** | `H: Delay Time` (`375 ms` / `10..1500 ms`), `H: Delay FB` (`35%` / `0..92%`), `H: Delay Mix` (`0%` / `0..100%`), `H: Reverb Dec` (`1.80 s` / `0.30..9.00 s`), `H: Reverb Mix` (`8%` / `0..100%`) |
| **Patch 1-4 / 5-8** | 8 slots (`H: R1..R8 Src / Dst / Amt`, default `Off`). Sources: `Off, VCO 1, VCO 2, Sub, Noise, Ring, LFO 1, LFO 2, Random, Env 1, Env 2, Pitch, Gate, Accent, Vel/Mod, Filter`. Destinations: `1 Pitch, 1 Lin FM, 1 Width, 2 Pitch, 2 Width, Ring A, Ring B, Mixer, Cutoff, Reso, Amp, Pan, LFO1 Rt, LFO2 Rt, Delay T`. Depth: `-100..100%` (squared taper). |
| **Routing** | Shared audio, CV, and MIDI setup parameters. |

### Vector Pages (7 Pages Active When `Engine = Vector`)

Defaults match the *Copper Bass* voice patch:

| Page | Parameters (Default / Range) |
|---|---|
| **Main** | `Engine`, `V: Cutoff` (`335 Hz` / `42 Hz..15.0 kHz`), `V: Reso` (`38%` / `0..100%`), `V: Drive` (`42%` / `0..100%`), `Volume` |
| **Osc** | `V: Wave A` (`Saw` / `Saw, Square, Tri, Sine`), `V: Oct A` (`8'` / `32'..2'`), `V: Osc A` (`77%`), `V: Wave B` (`Square`), `V: Oct B` (`16'`), `V: Osc B` (`42%`), `V: Fine B` (`-5 ct` / `-50..50 ct`), `V: Glide` (`78 ms` / `0..500 ms`) |
| **Env & LFO** | `V: Attack` (`4.0 ms` / `2 ms..1.20 s`), `V: Decay` (`206 ms` / `15 ms..1.80 s`), `V: Sustain` (`37%`), `V: Release` (`104 ms` / `12 ms..3.00 s`), `V: LFO Rate` (`4.80 Hz` / `0.05..18.0 Hz`), `V: LFO Depth` (`46%` / `0..100%`) |
| **Echo** | `V: Echo Time` (`285 ms` / `45..880 ms`), `V: Echo Repeat` (`30%` / `0..80%`), `V: Echo Mix` (`12%` / `0..85%`) |
| **Patch 1-4 / 5-8** | 8 slots (`V: R1..R8 Src / Dst / Amt`). Sources: `Off, LFO, Env, Accent, Random, Key CV`. Destinations: `Pitch, Osc B, Cutoff, VCA, Echo`. Depth: `-100..100%` (linear). Default routes: R1 `LFO→Osc B +13%`, R2 `Env→Cutoff +63%`, R3 `Accent→VCA +58%`, R4 `Random→Echo +17%`. |
| **Routing** | Shared audio, CV, and MIDI setup parameters. |

### Strata Pages (7 Pages Active When `Engine = Strata`)

Defaults match the *Copper Current* voice patch:

| Page | Parameters (Default / Range) |
|---|---|
| **Main** | `Engine`, `S: Cutoff` (`360 Hz` / `45 Hz..15.0 kHz`), `S: Reso` (`10.5 dB` / `0.0..19.0 dB`), `S: Env Amt` (`+3.45 oct` / `-4.00..+6.00 oct`), `S: Drive` (`38%` / `0..100%`), `Volume` |
| **Osc** | `S: Wave A` (`Saw` / `Saw, Square, Tri, Sine`), `S: Wave B` (`Square`), `S: Tune B` (`+0.07 st` / `-24.00..+24.00 st`), `S: Mix A/B` (`29%` / `0..100%`), `S: Sub` (`38%`), `S: Noise` (`2%`), `S: Glide` (`12 ms` / `0..600 ms`) |
| **Env & LFO** | `S: Attack` (`5.0 ms` / `3 ms..2.50 s`), `S: Decay` (`180 ms` / `20 ms..3.00 s`), `S: Sustain` (`28%`), `S: Release` (`92 ms` / `12 ms..4.00 s`), `S: LFO Wave` (`Sine`), `S: LFO Rate` (`0.24 Hz` / `0.05..20.0 Hz`) |
| **Echo** | `S: Echo Time` (`388 ms` / `45..1500 ms`), `S: Echo Mix` (`19%` / `0..100%`), `S: Echo Regen` (`32%` / `0..84%`) |
| **Patch 1-4 / 5-8** | 8 slots (`S: R1..R8 Src / Dst / Amt`). Sources: `Off, LFO, Env, Rand, Accent, Key, B audio`. Destinations: `Pitch, B tune, Cutoff, Res, Level, Echo`. Depth: `-100..100%` (linear). Default routes: R1 `LFO→Cutoff +14%`, R2 `Rand→Res +18%`, R3 `Accent→Echo +32%`. |
| **Routing** | Shared audio, CV, and MIDI setup parameters. |

---

## Practical Patch Recipes

1. **External Eurorack Acid Line (Vector):**
   - Set `Engine = Vector`, assign `Pitch CV = Input 1`, `Gate CV = Input 2`, `Accent/Vel CV = Input 3`.
   - Overlap sequencer gates on slide steps to glide pitch smoothly without retriggering the envelope; drive accent gates `> 2.5 V` to kick `V: R3 (Accent → VCA)` and accent gain simultaneously.
2. **Velocity-Driven FM Bells (Halyard):**
   - Load `/presets/Three/halyard_bell_foundry.json`. `VCO 2 → Ring A` and `Env 1 → Ring B` turn the ring modulator into a decaying FM index VCA feeding `1 Lin FM`, while `Random → Pan` spreads every note across stereo L/R into the FDN reverb.
3. **Glassy Audio-Rate FM Plucks (Strata):**
   - Load `/presets/Three/strata_glass_orchard.json`. `B audio → Pitch` routes the ~2.67 ms delayed Osc B tap into pitch FM for crystalline chime harmonics over dotted-eighth echo.

---

## Troubleshooting

- **No sound over MIDI:** Check `Routing / Gate CV` is set to `None` (when a Gate CV bus is assigned, CV Gate owns triggering) and confirm `MIDI channel` matches your controller (`Omni` accepts all channels).
- **Stuck note after stopping a sequencer:** For MIDI notes, send MIDI Stop (`0xFC`), CC 123 (All Notes Off), or CC 120 (All Sound Off). When using `Gate CV`, CC 123 and Stop intentionally leave a CV-held note sounding; send CC 120 (All Sound Off) or System Reset (`0xFF`) for immediate silence, or ensure the gate cable returns below `1.0 V`.
- **Pitch is an octave off on CV:** Adjust `Routing / 0V Note` (default MIDI 48 = C3 / 130.81 Hz; set to `60` for C4 = 261.63 Hz).

For building from source, running tests, and generating all 28 converted browser presets, see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).
