# Development & Verification Guide

## Prerequisites

- **ARM hardware toolchain:** `arm-none-eabi-g++`, `arm-none-eabi-nm`, `arm-none-eabi-readelf`, `arm-none-eabi-size` (Cortex-M7 hard-float target)
- **Native compiler:** `clang++` (macOS) or `g++` (Linux) with AddressSanitizer + UndefinedBehaviorSanitizer
- **Static analysis:** `cppcheck`
- **Python 3:** for ELF inspection (`scripts/inspect_elf.py`), preset generation (`scripts/generate_presets.py`), SD-card archive packaging (`scripts/package_release.py`), and Python verification tests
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
make unit             # Compile & run all C++ ASan/UBSan tests + Python preset/packaging suites
make static-analysis  # Run cppcheck with --error-exitcode=1
make presets          # Regenerate the 6 starter presets under presets/
make package          # Build & verify SD-card zip archive -> build/three_synth.zip
make clean            # Remove build/ and plugins/
```

## Packaging & GitHub Actions Release

`make package` builds `plugins/three_synth.o` and runs `scripts/package_release.py` to create and verify `build/three_synth.zip` with the Disting NT SD-card root layout:

- `programs/plug-ins/three_synth.o`
- `presets/Three/*.json` (all 6 starter presets flattened directly inside `presets/Three/` with no nested subfolders)

The packager validates JSON syntax, rejects empty preset sets or exact/case-insensitive filename collisions, checks ZIP CRC integrity, and confirms byte-for-byte fidelity against the source `.o` and preset files.

`.github/workflows/release.yml` (**Verify and release**) runs on `ubuntu-latest` in [`thorinside/three_synth`](https://github.com/thorinside/three_synth) for branch pushes, `v*` tag pushes, pull requests, and manual `workflow_dispatch` runs:

- **`verify` job:** Checks out with recursive submodules, installs the ARM Linux toolchain and check tools (`gcc-arm-none-eabi`, `libnewlib-arm-none-eabi`, `libstdc++-arm-none-eabi-dev`, `cppcheck`, `unzip`), runs `make ci` and `make package`, verifies the archive and extracted ELF object, and uploads `build/three_synth.zip` as artifact `three-synth-package`.
- **`release` job (`v*` tags only):** Downloads `three-synth-package`, validates semver tags (`^v[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$`), marks hyphenated tags as `--prerelease` (and stable tags as `--latest`), and publishes a GitHub Release attaching `build/three_synth.zip` with `.github/release-notes.md`.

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
   - Native ASan/UBSan unit suites: `core_dsp_test`, `vector_strata_test`, `halyard_voice_test`, `plugin_integration_test` (32–96 kHz, block sizes 4/8/24/64, Add/Replace, Auto CV/MIDI, panic, 10,000 engine switches), `preset_loader_test` (all 28 generated presets), and Python suites (`test_preset_generator.py`, `test_package.py`).
   - ARM Cortex-M7 relocatable `.o` build with `-fPIC -fno-rtti -fno-exceptions -Os`, ELF32 LE REL header check, exported `pluginEntry`, strict undefined-symbol allowlist (no heap, RTTI, exceptions, `snprintf`, or double-precision `__aeabi_d*` math), and zero `R_ARM_GOT_BREL` relocation collisions.
   - SD-card archive packaging (`make package` -> `build/three_synth.zip`) verified for exact layout (`programs/plug-ins/three_synth.o` and flat `presets/Three/*.json`), CRC integrity, and extracted ELF inspection.
   - Desktop `.dylib`/`.so` build and `cppcheck` clean pass.
   - Memory footprint: per-instance `req.sram = 5,184 B`, `req.dram = 765,952 B` (~748 KiB), `req.dtc = 0`, `req.itc = 0`; ARM ELF `fast .text ≈ 30.3 KiB`, `.rodata ≈ 2.6 KiB`, `.data/.bss ≈ 3.4 KiB`.
2. **Manual / Hardware Acceptance (separate owner check, not automated here):**
   - Loading `plugins/three_synth.dylib` in `nt_emu` (VCV Rack) to inspect dynamic page switching and interactive patching.
   - Deploying `plugins/three_synth.o` and starter `.json` presets onto physical disting NT hardware (firmware ≥ 1.15), verifying `check_memory`, measuring live CPU per engine (`show_cpu`), testing external Eurorack CV/Gate/Accent/Vel-Mod + USB/DIN MIDI, and auditioning all three engines side-by-side against the browser synths.
