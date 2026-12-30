# Development & Verification Guide

## Prerequisites

- **ARM hardware toolchain:** `arm-none-eabi-g++`, `arm-none-eabi-nm`, `arm-none-eabi-readelf`, `arm-none-eabi-size` (Cortex-M7 hard-float target)
- **Native compiler:** `clang++` (macOS) or `g++` (Linux) with AddressSanitizer + UndefinedBehaviorSanitizer
- **Static analysis:** `cppcheck`
- **Python 3:** for ELF inspection (`scripts/inspect_elf.py`), preset generation (`scripts/generate_presets.py`), and preset verification tests
- **Pinned API submodule:** `distingNT_API` pinned at commit `cd12d876dbe060859828053efab1cbc98c9df251` (API v13 / firmware 1.15+)

```bash
git submodule update --init --recursive
```

## Build & Verification Targets

```bash
# Run full automated CI verification suite (unit tests, ARM build + ELF inspect,
# desktop nt_emu build, cppcheck static analysis, and ARM size report)
make ci

# Individual targets
make hardware         # Build ARM Cortex-M7 relocatable object -> plugins/three_synth.o
make inspect          # Verify ELF32 LE ARM REL, pluginEntry, import allowlist, zero GOT collisions
make size             # Print ARM section sizes and largest symbols
make test             # Build native desktop library for nt_emu -> plugins/three_synth.dylib (.so)
make unit             # Compile & run all C++ ASan/UBSan tests + Python preset validation suite
make static-analysis  # Run cppcheck with --error-exitcode=1
make presets          # Regenerate the 6 starter presets under presets/
make clean            # Remove build/ and plugins/
```

## Generating Disting NT `.json` Presets

`scripts/generate_presets.py` converts all 28 voice patches from the original Vector-16 (8), Halyard (12), and Strata-16 (8) synths into Disting NT v2 `.json` presets (`guid: "Thre"`, leading `Bypass = 0` plus all 166 plugin parameters), stripping all sequencer data and converting tempo-linked delay/LFO divisions into exact ms/Hz at their original BPM:

```bash
# List all 28 built-in voice patches
python3 scripts/generate_presets.py --list

# Emit the 6 curated starter presets into presets/
python3 scripts/generate_presets.py --starter --out-dir presets

# Emit all 28 converted voice presets into a custom folder
python3 scripts/generate_presets.py --all --out-dir out_presets

# Emit one preset pre-wired for specific CV/audio buses
python3 scripts/generate_presets.py --preset "Bell Foundry" \
  --pitch-cv 1 --gate-cv 2 --accent-cv 3 --vel-mod-cv 4 --out-dir out_presets
```

## Verification Evidence Separation

Automated build/test verification and interactive emulator/hardware acceptance are tracked separately:

1. **Automated (verified in CI / local build):**
   - Native ASan/UBSan unit suites: `core_dsp_test`, `vector_strata_test`, `halyard_voice_test`, `plugin_integration_test` (32–96 kHz, block sizes 4/8/24/64, Add/Replace, Auto CV/MIDI, panic, 10,000 engine switches), and `preset_loader_test` (all 28 generated presets).
   - ARM Cortex-M7 relocatable `.o` build with `-fPIC -fno-rtti -fno-exceptions -Os`, ELF32 LE REL header check, exported `pluginEntry`, strict undefined-symbol allowlist (no heap, RTTI, exceptions, `snprintf`, or double-precision `__aeabi_d*` math), and zero `R_ARM_GOT_BREL` relocation collisions.
   - Desktop `.dylib`/`.so` build and `cppcheck` clean pass.
   - Memory footprint: per-instance `req.sram = 5,144 B`, `req.dram = 765,952 B` (~748 KiB), `req.dtc = 0`, `req.itc = 0`; ARM ELF `fast .text ≈ 29.3 KiB`, `.rodata ≈ 2.6 KiB`, `.data/.bss ≈ 3.4 KiB`.
2. **Manual / Hardware Acceptance (separate owner check, not automated here):**
   - Loading `plugins/three_synth.dylib` in `nt_emu` (VCV Rack) to inspect dynamic page switching and interactive patching.
   - Deploying `plugins/three_synth.o` and starter `.json` presets onto physical disting NT hardware (firmware ≥ 1.15), verifying `check_memory`, measuring live CPU per engine (`show_cpu`), testing external Eurorack CV/Gate/Accent/Vel-Mod + USB/DIN MIDI, and auditioning all three engines side-by-side against the browser synths.
