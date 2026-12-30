#!/usr/bin/env python3
"""Generate Disting NT v2 .json presets for the Three (GUID: Thre) plugin.

Converts voice patches from Vector-16, Halyard, and Strata-16 (without sequencer
data, converting tempo-linked LFO/delay values to exact Hz/ms at original BPM)
into valid Disting NT v2 preset files.
"""

import argparse
import json
import math
import os
import re
import sys

PLUGIN_GUID = "Thre"
PLUGIN_NAME = "Three"
NUM_PLUGIN_PARAMS = 166
LOG_MAX = 1000

# Engine enum values matching src/params.h
ENGINE_VECTOR = 0
ENGINE_HALYARD = 1
ENGINE_STRATA = 2

ENGINE_NAMES = {
    "vector": ENGINE_VECTOR,
    "halyard": ENGINE_HALYARD,
    "strata": ENGINE_STRATA,
}

# Exact defaults matching src/three_synth.cpp kParameters[] (indices 0..165)
DEFAULT_PARAMS = [
    # Common (0..13)
    1, 13, 0, 14, 0, 0, 0, 0, 0, 0, 48, 2, 25, 70,
    # Vector (14..57) - Copper Bass defaults
    0, 2, 77, 1, 1, 42, -5, 353, 38, 42, 108, 547, 37, 391, 78, 775, 46, 285, 30, 12,
    1, 1, 13, 2, 2, 63, 3, 3, 58, 4, 4, 17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    # Halyard (58..121) - DEF defaults
    1, 2, 50, 1, 2, 0, 6, 50, 80, 0, 0, 0, 0, 20, 0, 704, 15, 25, 30,
    129, 532, 20, 482, 129, 552, 70, 448, 0, 711, 1, 264, 0, 1, 50, 375, 35, 0, 527, 8, 100,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    # Strata (122..165) - Copper Current defaults
    0, 1, 7, 29, 38, 358, 105, 345, 2, 38, 76, 439, 28, 351, 12, 3, 262, 388, 19, 32,
    1, 2, 14, 3, 3, 18, 4, 5, 32, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
]

assert len(DEFAULT_PARAMS) == NUM_PLUGIN_PARAMS


def clamp_int(val, lo, hi):
    iv = int(round(val))
    return lo if iv < lo else (hi if iv > hi else iv)


def log_param(val, min_val, max_val):
    clamped = max(min_val, min(max_val, float(val)))
    n = math.log(clamped / min_val) / math.log(max_val / min_val)
    return clamp_int(n * LOG_MAX, 0, LOG_MAX)


# ---- Vector-16.html voice patch definitions (8 presets, sequencer stripped) ----

VECTOR_WAVES = {"sawtooth": 0, "square": 1, "triangle": 2, "sine": 3}
VECTOR_OCTS = {32: 0, 16: 1, 8: 2, 4: 3, 2: 4}

VECTOR_DEFAULTS = {
    "waveA": "sawtooth", "waveB": "square", "octA": 8, "octB": 16,
    "a": 77, "b": 42, "fine": -5,
    "cutoff": 335, "res": 38, "drive": 42,
    "rate": 4.8, "depth": 46, "glide": 78,
    "attack": 4, "decay": 206, "sustain": 37, "release": 104,
    "time": 285, "feedback": 30, "mix": 12,
}

VECTOR_PRESETS = [
    ("Copper Bass", {}, [[0, 1, 13], [1, 2, 63], [2, 3, 58], [3, 4, 17]]),
    ("Glass Orchard", {
        "waveA": "triangle", "waveB": "sine", "octB": 4, "a": 78, "b": 62, "fine": 7,
        "cutoff": 1450, "res": 25, "drive": 19, "rate": 0.66, "depth": 63,
        "attack": 5, "decay": 186, "sustain": 12, "release": 245,
        "time": 397, "feedback": 56, "mix": 48,
    }, [[0, 0, 8], [1, 2, 45], [2, 4, 31], [3, 1, 6], [4, 2, 28]]),
    ("Acid Relay", {
        "waveB": "sawtooth", "a": 92, "b": 14, "cutoff": 196, "res": 79, "drive": 61,
        "attack": 3, "decay": 149, "sustain": 24, "release": 61, "glide": 61,
        "rate": 1.8, "depth": 54, "time": 176, "feedback": 33, "mix": 18,
    }, [[0, 2, 12], [1, 2, 76], [2, 2, 31], [3, 4, 22]]),
    ("Night Ferry", {
        "waveB": "sawtooth", "octB": 8, "a": 64, "b": 61, "fine": 11,
        "cutoff": 1610, "res": 24, "drive": 28, "rate": 5.3, "depth": 49, "glide": 110,
        "attack": 24, "decay": 310, "sustain": 76, "release": 262,
        "time": 440, "feedback": 43, "mix": 31,
    }, [[0, 0, 27], [1, 2, 28], [2, 4, 27], [4, 2, 36]]),
    ("Velvet Sub", {
        "waveA": "sine", "waveB": "triangle", "octB": 8, "a": 84, "b": 34, "fine": 4,
        "cutoff": 264, "res": 15, "drive": 37, "rate": 0.44, "depth": 28, "glide": 95,
        "attack": 9, "decay": 290, "sustain": 56, "release": 156,
        "time": 326, "feedback": 20, "mix": 4,
    }, [[0, 3, 21], [1, 2, 30], [2, 1, 9]]),
    ("Radio Bloom", {
        "waveA": "square", "waveB": "triangle", "octB": 4, "a": 53, "b": 61, "fine": -9,
        "cutoff": 822, "res": 48, "drive": 28, "rate": 2.36, "depth": 74,
        "attack": 18, "decay": 186, "sustain": 53, "release": 267,
        "time": 312, "feedback": 51, "mix": 39,
    }, [[0, 2, 52], [1, 1, -12], [2, 3, 62], [3, 4, 47], [4, 2, 25]]),
    ("Slow Cinema", {
        "waveA": "sawtooth", "waveB": "triangle", "octB": 16, "a": 53, "b": 83, "fine": 9,
        "cutoff": 634, "res": 33, "drive": 21, "rate": 0.21, "depth": 85, "glide": 270,
        "attack": 230, "decay": 640, "sustain": 81, "release": 1090,
        "time": 608, "feedback": 55, "mix": 42,
    }, [[0, 2, 55], [0, 1, 15], [1, 4, 22], [3, 3, 34]]),
    ("Pinball", {
        "waveA": "sine", "waveB": "square", "octB": 4, "a": 87, "b": 26,
        "cutoff": 504, "res": 51, "drive": 34, "rate": 6.4, "depth": 53,
        "attack": 2, "decay": 77, "sustain": 4, "release": 57,
        "time": 194, "feedback": 41, "mix": 29,
    }, [[0, 1, 28], [1, 0, 91], [2, 2, 43], [3, 4, 58], [4, 2, 78]]),
]


# ---- halyard-synth.html voice patch definitions (12 presets, sequencer stripped) ----

HALYARD_LDIV = [32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 1.0 / 3.0, 0.25, 0.125]
HALYARD_DDIV = [0.25, 1.0 / 3.0, 0.5, 0.75, 1.0, 2.0]

HALYARD_OUTS = {
    "vco1": 1, "vco2": 2, "sub": 3, "noise": 4, "ring": 5,
    "lfo1": 6, "lfo2": 7, "rnd": 8, "env1": 9, "env2": 10,
    "pitch": 11, "gate": 12, "acc": 13, "mod": 14, "vcf": 15,
}
HALYARD_INS = {
    "p1": 0, "fm1": 1, "w1": 2, "p2": 3, "w2": 4,
    "ra": 5, "rb": 6, "mix": 7, "cut": 8, "res": 9,
    "amp": 10, "pan": 11, "r1": 12, "r2": 13, "dly": 14,
}

HALYARD_DEFAULTS = {
    "o1w": 1, "o1o": 2, "pw1": 0.5,
    "o2w": 1, "o2o": 2, "o2t": 0, "o2f": 6, "pw2": 0.5,
    "m1": 0.8, "m2": 0.0, "ms": 0.0, "mn": 0.0, "mr": 0.0, "drv": 0.2,
    "fm": 0, "cut": 2400, "res": 0.15, "fenv": 0.25, "fkey": 0.3,
    "e1a": 0.003, "e1d": 0.35, "e1s": 0.2, "e1r": 0.25,
    "e2a": 0.003, "e2d": 0.4, "e2s": 0.7, "e2r": 0.2,
    "l1w": 0, "l1r": 5.0, "l1d": 3, "l1s": 0, "l2w": 1, "l2r": 0.2,
    "gl": 0.0, "leg": 1, "acc": 0.5,
    "dt": 3, "df": 0.35, "dm": 0.0, "rd": 1.8, "rm": 0.08, "trim": 1.0,
    "bpm": 120,
}

HALYARD_PRESETS = [
    ("Berlin Relay", {
        "trim": 1.93, "o1w": 2, "pw1": 0.4, "o2w": 1, "o2f": 9, "m1": 0.7, "m2": 0.55,
        "ms": 0.25, "cut": 620, "res": 0.42, "fenv": 0.38, "fkey": 0.35,
        "e1d": 0.24, "e1s": 0.05, "e2d": 0.32, "e2s": 0.18, "e2r": 0.22,
        "l1r": 0.23, "l1w": 1, "l2r": 0.045, "dt": 3, "df": 0.52, "dm": 0.36,
        "rm": 0.22, "rd": 2.8, "bpm": 122,
    }, [["lfo1", "w1", 0.75], ["lfo2", "cut", 0.5], ["mod", "cut", 0.5]]),
    ("Rubber Acid", {
        "trim": 1.05, "m1": 0.9, "drv": 0.55, "cut": 300, "res": 0.82, "fenv": 0.5,
        "fkey": 0.2, "e1d": 0.24, "e1s": 0, "e1r": 0.12, "e2d": 1.4, "e2s": 0.6,
        "e2r": 0.04, "l2r": 0.07, "acc": 0.8, "dt": 3, "df": 0.35, "dm": 0.16,
        "rm": 0.05, "bpm": 130,
    }, [["lfo2", "cut", 0.42], ["acc", "res", 0.4]]),
    ("Model Bass", {
        "trim": 1.41, "m1": 0.8, "m2": 0.7, "ms": 0.5, "o2f": 8, "drv": 0.5,
        "cut": 340, "res": 0.28, "fenv": 0.42, "fkey": 0.3, "e1a": 0.002,
        "e1d": 0.3, "e1s": 0.12, "e2d": 0.6, "e2s": 0.7, "e2r": 0.07,
        "acc": 0.55, "rm": 0.04, "bpm": 102,
    }, [["env1", "p1", 0.12]]),
    ("Bell Foundry", {
        "trim": 1.2, "o1w": 3, "o2w": 3, "o2o": 3, "o2t": 7, "o2f": 11, "m1": 0.8,
        "drv": 0, "cut": 9500, "res": 0, "fenv": 0, "fkey": 0,
        "e1d": 1.1, "e1s": 0, "e1r": 0.9, "e2a": 0.002, "e2d": 2.4, "e2s": 0,
        "e2r": 1.8, "acc": 0.45, "dt": 3, "df": 0.45, "dm": 0.28, "rm": 0.36,
        "rd": 4.0, "bpm": 92,
    }, [["vco2", "ra", 1.0], ["env1", "rb", 1.0], ["ring", "fm1", 0.72], ["rnd", "pan", 0.65]]),
    ("Night Drive", {
        "trim": 1.7, "m1": 0.75, "o2w": 2, "pw2": 0.35, "o2f": -9, "m2": 0.6,
        "ms": 0.35, "drv": 0.35, "cut": 700, "res": 0.24, "fenv": 0.4, "fkey": 0.25,
        "e1d": 0.2, "e1s": 0.1, "e2d": 0.3, "e2s": 0.45, "e2r": 0.09,
        "l1s": 1, "l1d": 1, "l1w": 1, "l2r": 0.6, "dt": 3, "df": 0.3, "dm": 0.12,
        "rm": 0.16, "rd": 1.6, "bpm": 106,
    }, [["lfo1", "cut", 0.5], ["lfo2", "w2", 0.6]]),
    ("Long Solo", {
        "trim": 0.82, "o2w": 2, "pw2": 0.4, "o2f": 7, "m1": 0.7, "m2": 0.6,
        "drv": 0.45, "cut": 1300, "res": 0.3, "fenv": 0.3, "fkey": 0.5,
        "e1a": 0.03, "e1d": 0.7, "e1s": 0.45, "e1r": 0.4, "e2a": 0.012,
        "e2d": 0.5, "e2s": 0.85, "e2r": 0.3, "l1r": 5.3, "gl": 0.09,
        "dt": 4, "df": 0.42, "dm": 0.32, "rm": 0.24, "rd": 3.0, "bpm": 84,
    }, [["lfo1", "p1", 0.065], ["lfo1", "p2", 0.065], ["lfo1", "cut", 0.15]]),
    ("Cloud Chamber", {
        "trim": 1.84, "o1w": 2, "pw1": 0.3, "o2o": 3, "m1": 0.7, "m2": 0.25,
        "cut": 520, "res": 0.76, "fenv": 0.22, "fkey": 0.2,
        "e1d": 0.12, "e1s": 0, "e2d": 0.16, "e2s": 0.08, "e2r": 0.14,
        "dt": 3, "df": 0.5, "dm": 0.3, "rm": 0.28, "rd": 2.4, "bpm": 138,
    }, [["rnd", "cut", 0.72], ["rnd", "pan", 0.8]]),
    ("Weather System", {
        "trim": 1.83, "o1w": 0, "o2w": 1, "o2t": 7, "o2f": -5, "m1": 0.7,
        "m2": 0.35, "ms": 0.3, "mn": 0.1, "mr": 0.3, "cut": 480, "res": 0.35,
        "fenv": 0.2, "fkey": 0.2, "e1a": 3.0, "e1d": 4.0, "e1s": 0.7, "e1r": 4.0,
        "e2a": 1.6, "e2d": 3.0, "e2s": 0.9, "e2r": 3.5, "l1r": 0.07, "l1w": 0,
        "l2r": 0.11, "l2w": 0, "gl": 0.7, "dt": 4, "df": 0.6, "dm": 0.35,
        "rm": 0.5, "rd": 7.0, "bpm": 48,
    }, [["lfo1", "cut", 0.6], ["lfo2", "pan", 0.75], ["lfo2", "p2", 0.05], ["lfo1", "r2", 0.4]]),
    ("Loose Wires", {
        "trim": 1.72, "o1w": 2, "pw1": 0.35, "o2w": 3, "o2o": 3, "o2t": 5,
        "m1": 0.35, "m2": 0.1, "mr": 0.8, "drv": 0.5, "fm": 1, "cut": 1500,
        "res": 0.5, "fenv": 0.35, "fkey": 0.2, "e1d": 0.14, "e1s": 0,
        "e2d": 0.2, "e2s": 0.1, "e2r": 0.1, "acc": 0.6,
        "dt": 1, "df": 0.5, "dm": 0.24, "rm": 0.14, "bpm": 116,
    }, [["rnd", "p2", 0.6], ["env1", "p1", 0.3], ["mod", "dly", 0.6]]),
    ("One-Voice Drums", {
        "trim": 1.8, "o1w": 3, "m1": 0.85, "mr": 1.0, "drv": 0.35, "fm": 3,
        "cut": 180, "res": 0.1, "fenv": 0, "fkey": 1.0, "e1d": 0.11, "e1s": 0,
        "e1r": 0.05, "e2a": 0.001, "e2d": 0.24, "e2s": 0, "e2r": 0.09, "acc": 0.55,
        "dt": 0, "df": 0.2, "dm": 0.05, "rm": 0.06, "rd": 0.7, "bpm": 124,
    }, [["env1", "p1", 0.78], ["noise", "ra", 1.0], ["mod", "rb", 1.0], ["mod", "cut", 1.0]]),
    ("Paper Flute", {
        "trim": 1.64, "o1w": 0, "o2w": 2, "pw2": 0.5, "o2f": 4, "m1": 0.85,
        "m2": 0.14, "mn": 0.07, "drv": 0.1, "cut": 1500, "res": 0.18, "fenv": 0.2,
        "fkey": 0.5, "e1a": 0.01, "e1d": 0.12, "e1s": 0, "e2a": 0.05, "e2d": 0.4,
        "e2s": 0.8, "e2r": 0.22, "l1r": 4.8, "gl": 0.03,
        "dt": 3, "df": 0.35, "dm": 0.2, "rm": 0.36, "rd": 3.2, "bpm": 96,
    }, [["env1", "p1", -0.17], ["lfo1", "p1", 0.045], ["lfo1", "amp", 0.35]]),
    ("Init", {"trim": 3.12}, []),
]


# ---- Strata-16.html voice patch definitions (8 presets, sequencer stripped) ----

STRATA_KEYS = [
    "a", "b", "tune", "mix", "sub",
    "cut", "q", "cont", "noise", "drive",
    "att", "dec", "sus", "rel", "glide",
    "shape", "rate", "echo", "fb", "volume",
]

STRATA_PRESETS = [
    ("Copper Current",
     [0, 1, 0.07, 0.29, 0.38, 360, 10.5, 3.45, 0.02, 0.38,
      0.005, 0.18, 0.28, 0.092, 0.012, 3, 0.24, 0.19, 0.32, 0.66],
     116, [[0, 2, 14], [2, 3, 18], [3, 5, 32]]),
    ("Velvet Sub",
     [2, 0, -11.96, 0.18, 0.55, 215, 3.1, 2.1, 0, 0.46,
      0.012, 0.3, 0.62, 0.14, 0.052, 3, 4.8, 0.06, 0.21, 0.66],
     88, [[4, 2, 29], [0, 0, 3]]),
    ("Glass Orchard",
     [3, 2, 12.03, 0.34, 0.03, 1550, 4.7, 1.9, 0.014, 0.08,
      0.004, 0.24, 0.08, 0.49, 0.004, 3, 5.2, 0.43, 0.51, 0.66],
     106, [[5, 0, 49], [2, 5, 27], [0, 0, 5]]),
    ("Acid Fault",
     [0, 1, -12, 0.12, 0.08, 202, 15.6, 4.72, 0, 0.58,
      0.003, 0.135, 0.13, 0.071, 0.025, 0, 0.13, 0.14, 0.31, 0.66],
     132, [[3, 3, 23], [2, 2, 9], [0, 2, 11]]),
    ("Northlight",
     [0, 0, 0.13, 0.49, 0.12, 960, 6.4, 1.38, 0.04, 0.19,
      0.055, 0.42, 0.71, 0.61, 0.088, 3, 5.6, 0.37, 0.46, 0.66],
     79, [[0, 0, 9], [4, 2, 17], [1, 1, -1], [2, 5, 25]]),
    ("Relay Dust",
     [1, 3, 19.01, 0.35, 0.02, 720, 12.2, 2.52, 0.23, 0.32,
      0.003, 0.077, 0.018, 0.065, 0, 1, 3.2, 0.31, 0.45, 0.66],
     124, [[2, 2, 43], [2, 1, 21], [3, 5, 38], [0, 4, 19]]),
    ("Slow Tides",
     [2, 0, 7.04, 0.37, 0.3, 610, 7.3, 1.8, 0.095, 0.24,
      0.24, 0.8, 0.81, 1.42, 0.19, 3, 0.18, 0.49, 0.61, 0.66],
     58, [[0, 2, 44], [0, 4, 26], [4, 3, -25], [2, 5, 14]]),
    ("Neon Reed",
     [1, 0, -0.08, 0.28, 0.09, 1250, 5.8, 1.62, 0.03, 0.26,
      0.023, 0.16, 0.53, 0.17, 0.041, 3, 5.1, 0.26, 0.38, 0.66],
     101, [[0, 0, 13], [1, 2, -18], [4, 2, 21]]),
]

# Curated starter set (2 per engine = 6 presets) per V1 scope lock §11.5
STARTER_PRESETS = [
    ("vector", "Copper Bass"),
    ("vector", "Acid Relay"),
    ("halyard", "Berlin Relay"),
    ("halyard", "Bell Foundry"),
    ("strata", "Copper Current"),
    ("strata", "Glass Orchard"),
]


def encode_vector_params(overrides, routes, routing=None):
    params = list(DEFAULT_PARAMS)
    params[0] = ENGINE_VECTOR
    p = dict(VECTOR_DEFAULTS)
    p.update(overrides)

    params[14] = VECTOR_WAVES[p["waveA"]]
    params[15] = VECTOR_OCTS[p["octA"]]
    params[16] = clamp_int(p["a"], 0, 100)
    params[17] = VECTOR_WAVES[p["waveB"]]
    params[18] = VECTOR_OCTS[p["octB"]]
    params[19] = clamp_int(p["b"], 0, 100)
    params[20] = clamp_int(p["fine"], -50, 50)
    params[21] = log_param(p["cutoff"], 42.0, 15000.0)
    params[22] = clamp_int(p["res"], 0, 100)
    params[23] = clamp_int(p["drive"], 0, 100)
    params[24] = log_param(p["attack"], 2.0, 1200.0)
    params[25] = log_param(p["decay"], 15.0, 1800.0)
    params[26] = clamp_int(p["sustain"], 0, 100)
    params[27] = log_param(p["release"], 12.0, 3000.0)
    params[28] = clamp_int(p["glide"], 0, 500)
    params[29] = log_param(p["rate"], 0.05, 18.0)
    params[30] = clamp_int(p["depth"], 0, 100)
    params[31] = clamp_int(p["time"], 45, 880)
    params[32] = clamp_int(p["feedback"], 0, 80)
    params[33] = clamp_int(p["mix"], 0, 85)

    for slot in range(8):
        base = 34 + slot * 3
        if slot < len(routes):
            src, dst, depth = routes[slot]
            params[base] = clamp_int(src + 1, 0, 5)
            params[base + 1] = clamp_int(dst, 0, 4)
            params[base + 2] = clamp_int(depth, -100, 100)
        else:
            params[base] = 0
            params[base + 1] = 0
            params[base + 2] = 0

    apply_common_routing(params, routing)
    return params


def encode_halyard_params(overrides, cables, routing=None):
    params = list(DEFAULT_PARAMS)
    params[0] = ENGINE_HALYARD
    p = dict(HALYARD_DEFAULTS)
    p.update(overrides)

    bpm = float(p["bpm"])
    l1_hz = (bpm / 60.0) / HALYARD_LDIV[int(p["l1d"])] if int(p["l1s"]) else float(p["l1r"])
    delay_ms = (60.0 / bpm) * HALYARD_DDIV[int(p["dt"])] * 1000.0

    params[58] = clamp_int(p["o1w"], 0, 3)
    params[59] = clamp_int(p["o1o"], 0, 4)
    params[60] = clamp_int(p["pw1"] * 100.0, 0, 100)
    params[61] = clamp_int(p["o2w"], 0, 3)
    params[62] = clamp_int(p["o2o"], 0, 4)
    params[63] = clamp_int(p["o2t"], -12, 12)
    params[64] = clamp_int(p["o2f"], -50, 50)
    params[65] = clamp_int(p["pw2"] * 100.0, 0, 100)
    params[66] = clamp_int(p["m1"] * 100.0, 0, 100)
    params[67] = clamp_int(p["m2"] * 100.0, 0, 100)
    params[68] = clamp_int(p["ms"] * 100.0, 0, 100)
    params[69] = clamp_int(p["mn"] * 100.0, 0, 100)
    params[70] = clamp_int(p["mr"] * 100.0, 0, 100)
    params[71] = clamp_int(p["drv"] * 100.0, 0, 100)
    params[72] = clamp_int(p["fm"], 0, 3)
    params[73] = log_param(p["cut"], 20.0, 18000.0)
    params[74] = clamp_int(p["res"] * 100.0, 0, 100)
    params[75] = clamp_int(p["fenv"] * 100.0, -100, 100)
    params[76] = clamp_int(p["fkey"] * 100.0, 0, 100)
    params[77] = log_param(p["e1a"] * 1000.0, 1.0, 5000.0)
    params[78] = log_param(p["e1d"] * 1000.0, 10.0, 8000.0)
    params[79] = clamp_int(p["e1s"] * 100.0, 0, 100)
    params[80] = log_param(p["e1r"] * 1000.0, 10.0, 8000.0)
    params[81] = log_param(p["e2a"] * 1000.0, 1.0, 5000.0)
    params[82] = log_param(p["e2d"] * 1000.0, 10.0, 8000.0)
    params[83] = clamp_int(p["e2s"] * 100.0, 0, 100)
    params[84] = log_param(p["e2r"] * 1000.0, 10.0, 8000.0)
    params[85] = clamp_int(p["l1w"], 0, 3)
    params[86] = log_param(l1_hz, 0.03, 40.0)
    params[87] = clamp_int(p["l2w"], 0, 3)
    params[88] = log_param(p["l2r"], 0.03, 40.0)
    params[89] = clamp_int(p["gl"] * 1000.0, 0, 1000)
    params[90] = clamp_int(p["leg"], 0, 1)
    params[91] = clamp_int(p["acc"] * 100.0, 0, 100)
    params[92] = clamp_int(delay_ms, 10, 1500)
    params[93] = clamp_int(p["df"] * 100.0, 0, 92)
    params[94] = clamp_int(p["dm"] * 100.0, 0, 100)
    params[95] = log_param(p["rd"], 0.3, 9.0)
    params[96] = clamp_int(p["rm"] * 100.0, 0, 100)
    params[97] = clamp_int(p["trim"] * 100.0, 5, 400)

    for slot in range(8):
        base = 98 + slot * 3
        if slot < len(cables):
            src_key, dst_key, d = cables[slot]
            params[base] = HALYARD_OUTS[src_key]
            params[base + 1] = HALYARD_INS[dst_key]
            params[base + 2] = clamp_int(d * 100.0, -100, 100)
        else:
            params[base] = 0
            params[base + 1] = 0
            params[base + 2] = 0

    apply_common_routing(params, routing)
    return params


def encode_strata_params(values, bpm, wires, routing=None):
    params = list(DEFAULT_PARAMS)
    params[0] = ENGINE_STRATA
    p = dict(zip(STRATA_KEYS, values))

    echo_ms = 45000.0 / float(bpm)

    params[122] = clamp_int(p["a"], 0, 3)
    params[123] = clamp_int(p["b"], 0, 3)
    params[124] = clamp_int(p["tune"] * 100.0, -2400, 2400)
    params[125] = clamp_int(p["mix"] * 100.0, 0, 100)
    params[126] = clamp_int(p["sub"] * 100.0, 0, 100)
    params[127] = log_param(p["cut"], 45.0, 15000.0)
    params[128] = clamp_int(p["q"] * 10.0, 0, 190)
    params[129] = clamp_int(p["cont"] * 100.0, -400, 600)
    params[130] = clamp_int(p["noise"] * 100.0, 0, 100)
    params[131] = clamp_int(p["drive"] * 100.0, 0, 100)
    params[132] = log_param(p["att"] * 1000.0, 3.0, 2500.0)
    params[133] = log_param(p["dec"] * 1000.0, 20.0, 3000.0)
    params[134] = clamp_int(p["sus"] * 100.0, 0, 100)
    params[135] = log_param(p["rel"] * 1000.0, 12.0, 4000.0)
    params[136] = clamp_int(p["glide"] * 1000.0, 0, 600)
    params[137] = clamp_int(p["shape"], 0, 3)
    params[138] = log_param(p["rate"], 0.05, 20.0)
    params[139] = clamp_int(echo_ms, 45, 1500)
    params[140] = clamp_int(p["echo"] * 100.0, 0, 100)
    params[141] = clamp_int(p["fb"] * 100.0, 0, 84)

    for slot in range(8):
        base = 142 + slot * 3
        if slot < len(wires):
            src, dst, depth = wires[slot]
            params[base] = clamp_int(src + 1, 0, 6)
            params[base + 1] = clamp_int(dst, 0, 5)
            params[base + 2] = clamp_int(depth, -100, 100)
        else:
            params[base] = 0
            params[base + 1] = 0
            params[base + 2] = 0

    apply_common_routing(params, routing)
    return params


def apply_common_routing(params, routing):
    if not routing:
        return
    if routing.get("out_l") is not None:
        params[1] = clamp_int(routing["out_l"], 1, 64)
    if routing.get("out_r") is not None:
        params[3] = clamp_int(routing["out_r"], 1, 64)
    if routing.get("pitch_cv") is not None:
        params[5] = clamp_int(routing["pitch_cv"], 0, 64)
    if routing.get("gate_cv") is not None:
        params[6] = clamp_int(routing["gate_cv"], 0, 64)
    if routing.get("accent_cv") is not None:
        params[7] = clamp_int(routing["accent_cv"], 0, 64)
    if routing.get("vel_mod_cv") is not None:
        params[8] = clamp_int(routing["vel_mod_cv"], 0, 64)
    if routing.get("midi_channel") is not None:
        params[9] = clamp_int(routing["midi_channel"], 0, 16)
    if routing.get("volume") is not None:
        params[13] = clamp_int(routing["volume"], 0, 100)


def build_nt_preset_document(preset_name, plugin_params, author="Three Synth"):
    assert len(plugin_params) == NUM_PLUGIN_PARAMS
    # Disting NT v2 preset JSON expects common Bypass (0 = Off) at index 0,
    # followed by plugin parameters 0..165.
    full_params = [0] + list(plugin_params)
    return {
        "kind": "disting NT preset",
        "author": author,
        "engine": {
            "sampleRate": 48000,
            "blockSize": 24,
        },
        "version": 2,
        "name": preset_name[:20],
        "slots": [
            {
                "guid": PLUGIN_GUID,
                "specs": [0, 0, 0],
                "name": PLUGIN_NAME,
                "parameters": full_params,
                "ui": {
                    "page": 0,
                    "items": [0] * 16,
                    "display": "params",
                },
            }
        ],
        "ui": {
            "currentSlot": 0,
            "displayMode": "overview",
            "perfPage": {
                "display": "params",
                "item": 0,
            },
        },
    }


def slugify(text):
    return re.sub(r"[^a-z0-9]+", "_", text.lower()).strip("_")


def catalog(routing=None):
    """Return list of (engine_key, name, filename, nt_json_doc) for all 28 patches."""
    entries = []
    for name, overrides, routes in VECTOR_PRESETS:
        params = encode_vector_params(overrides, routes, routing)
        label = f"V {name}"
        entries.append(("vector", name, f"vector_{slugify(name)}.json",
                        build_nt_preset_document(label, params)))
    for name, overrides, cables in HALYARD_PRESETS:
        params = encode_halyard_params(overrides, cables, routing)
        label = f"H {name}"
        entries.append(("halyard", name, f"halyard_{slugify(name)}.json",
                        build_nt_preset_document(label, params)))
    for name, values, bpm, wires in STRATA_PRESETS:
        params = encode_strata_params(values, bpm, wires, routing)
        label = f"S {name}"
        entries.append(("strata", name, f"strata_{slugify(name)}.json",
                        build_nt_preset_document(label, params)))
    return entries


def main():
    parser = argparse.ArgumentParser(
        description="Generate Disting NT v2 .json presets for Three (GUID: Thre)."
    )
    parser.add_argument("--out-dir", default="presets", help="Output directory for .json files")
    parser.add_argument("--starter", action="store_true",
                        help="Generate the curated 6-preset starter set (2 per engine)")
    parser.add_argument("--all", action="store_true",
                        help="Generate all 28 converted browser voice presets")
    parser.add_argument("--engine", choices=["vector", "halyard", "strata"],
                        help="Filter presets by engine")
    parser.add_argument("--preset", help="Generate one preset matching name (case-insensitive)")
    parser.add_argument("--list", action="store_true", help="List all 28 available voice patches")
    parser.add_argument("--out-l", type=int, default=None, help="Override Output L bus (1..64)")
    parser.add_argument("--out-r", type=int, default=None, help="Override Output R bus (1..64)")
    parser.add_argument("--pitch-cv", type=int, default=None, help="Override Pitch CV bus (0..64)")
    parser.add_argument("--gate-cv", type=int, default=None, help="Override Gate CV bus (0..64)")
    parser.add_argument("--accent-cv", type=int, default=None, help="Override Accent/Vel CV bus (0..64)")
    parser.add_argument("--vel-mod-cv", type=int, default=None, help="Override Vel/Mod CV bus (0..64)")
    parser.add_argument("--midi-channel", type=int, default=None, help="Override MIDI channel (0=Omni, 1..16)")
    parser.add_argument("--volume", type=int, default=None, help="Override master Volume (0..100)")
    args = parser.parse_args()

    routing = {
        "out_l": args.out_l,
        "out_r": args.out_r,
        "pitch_cv": args.pitch_cv,
        "gate_cv": args.gate_cv,
        "accent_cv": args.accent_cv,
        "vel_mod_cv": args.vel_mod_cv,
        "midi_channel": args.midi_channel,
        "volume": args.volume,
    }

    all_entries = catalog(routing)
    if args.list:
        for eng, name, fname, _ in all_entries:
            marker = " [starter]" if (eng, name) in STARTER_PRESETS else ""
            print(f"{eng:8s}  {name:18s}  -> {fname}{marker}")
        return 0

    selected = []
    if args.preset:
        target = args.preset.strip().lower()
        selected = [
            e for e in all_entries
            if e[1].lower() == target and (not args.engine or e[0] == args.engine)
        ]
    elif args.all:
        selected = [e for e in all_entries if not args.engine or e[0] == args.engine]
    elif args.starter or not args.engine:
        selected = [
            e for e in all_entries
            if (e[0], e[1]) in STARTER_PRESETS and (not args.engine or e[0] == args.engine)
        ]
    else:
        selected = [e for e in all_entries if e[0] == args.engine]

    if not selected:
        print("No matching presets selected.", file=sys.stderr)
        return 1

    os.makedirs(args.out_dir, exist_ok=True)
    for _, _, fname, doc in selected:
        path = os.path.join(args.out_dir, fname)
        with open(path, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=2)
            f.write("\n")
        print(f"Wrote {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
