#include <distingnt/api.h>

#include "dsp_common.h"
#include "fx_rack.h"
#include "halyard_voice.h"
#include "params.h"
#include "strata_voice.h"
#include "vector_voice.h"
#include "voice_controller.h"

#include <math.h>
#include <new>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace {

using namespace three;

template <typename T, size_t N>
constexpr size_t arrayCount(const T (&)[N]) {
    return N;
}

constexpr _NT_parameter makeParam(const char* name, int16_t minVal, int16_t maxVal,
                                  int16_t defVal, uint8_t unit, uint8_t scaling,
                                  char const * const * enumStrings) {
    return { name, minVal, maxVal, defVal, unit, scaling, enumStrings };
}

constexpr _NT_parameterPage makePage(const char* name, uint8_t numParams, uint8_t group,
                                     const uint8_t* params) {
    return { name, numParams, group, { 0, 0 }, params };
}

// ---- Enum String Tables (NULL-terminated per API v13 convention) ----

static char const * const kEngineStrings[] = { "Vector", "Halyard", "Strata", nullptr };
static char const * const kMidiChannelStrings[] = {
    "Omni", "1", "2", "3", "4", "5", "6", "7", "8",
    "9", "10", "11", "12", "13", "14", "15", "16", nullptr
};
static char const * const kOffOnStrings[] = { "Off", "On", nullptr };
static char const * const kOctaveStrings[] = { "32'", "16'", "8'", "4'", "2'", nullptr };

static char const * const kVectorStrataWaveStrings[] = { "Saw", "Square", "Tri", "Sine", nullptr };
static char const * const kHalyardVcoWaveStrings[] = { "Tri", "Saw", "Pulse", "Sine", nullptr };
static char const * const kHalyardLfoWaveStrings[] = { "Sine", "Tri", "Saw", "Square", nullptr };
static char const * const kHalyardFilterModeStrings[] = {
    "Low 24", "Low 12", "Band", "High", nullptr
};

static char const * const kVectorSrcStrings[] = {
    "Off", "LFO", "Env", "Accent", "Random", "Key CV", nullptr
};
static char const * const kVectorDstStrings[] = {
    "Pitch", "Osc B", "Cutoff", "VCA", "Echo", nullptr
};

static char const * const kHalyardSrcStrings[] = {
    "Off", "VCO 1", "VCO 2", "Sub", "Noise", "Ring",
    "LFO 1", "LFO 2", "Random", "Env 1", "Env 2",
    "Pitch", "Gate", "Accent", "Vel/Mod", "Filter", nullptr
};
static char const * const kHalyardDstStrings[] = {
    "1 Pitch", "1 Lin FM", "1 Width", "2 Pitch", "2 Width",
    "Ring A", "Ring B", "Mixer", "Cutoff", "Reso",
    "Amp", "Pan", "LFO1 Rt", "LFO2 Rt", "Delay T", nullptr
};

static char const * const kStrataSrcStrings[] = {
    "Off", "LFO", "Env", "Rand", "Accent", "Key", "B audio", nullptr
};
static char const * const kStrataDstStrings[] = {
    "Pitch", "B tune", "Cutoff", "Res", "Level", "Echo", nullptr
};

// ---- Parameter Definitions (166 total, permanent indices) ----

static const _NT_parameter kParameters[] = {
    // Common (0..13)
    makeParam("Engine",        0, 2, 1, kNT_unitEnum, 0, kEngineStrings),
    NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE("Output L", 1, 13)
    NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE("Output R", 1, 14)
    NT_PARAMETER_CV_INPUT("Pitch CV",      0, 0)
    NT_PARAMETER_CV_INPUT("Gate CV",       0, 0)
    NT_PARAMETER_CV_INPUT("Accent/Vel CV", 0, 0)
    NT_PARAMETER_CV_INPUT("Vel/Mod CV",    0, 0)
    makeParam("MIDI channel",  0, 16, 0, kNT_unitEnum, 0, kMidiChannelStrings),
    makeParam("0V Note",       0, 127, 48, kNT_unitMIDINote, 0, nullptr),
    makeParam("Bend range",    1, 24, 2, kNT_unitSemitones, 0, nullptr),
    makeParam("Accent thresh", 5, 50, 25, kNT_unitVolts, kNT_scaling10, nullptr),
    makeParam("Volume",        0, 100, 70, kNT_unitPercent, 0, nullptr),

    // Vector (14..57) — defaults match Vector-16.html Copper Bass
    makeParam("V: Wave A",      0, 3, 0, kNT_unitEnum, 0, kVectorStrataWaveStrings),
    makeParam("V: Oct A",       0, 4, 2, kNT_unitEnum, 0, kOctaveStrings),
    makeParam("V: Osc A",       0, 100, 77, kNT_unitPercent, 0, nullptr),
    makeParam("V: Wave B",      0, 3, 1, kNT_unitEnum, 0, kVectorStrataWaveStrings),
    makeParam("V: Oct B",       0, 4, 1, kNT_unitEnum, 0, kOctaveStrings),
    makeParam("V: Osc B",       0, 100, 42, kNT_unitPercent, 0, nullptr),
    makeParam("V: Fine B",      -50, 50, -5, kNT_unitCents, 0, nullptr),
    makeParam("V: Cutoff",      0, kLogParamMax, 353, kNT_unitHasStrings, 0, nullptr),
    makeParam("V: Reso",        0, 100, 38, kNT_unitPercent, 0, nullptr),
    makeParam("V: Drive",       0, 100, 42, kNT_unitPercent, 0, nullptr),
    makeParam("V: Attack",      0, kLogParamMax, 108, kNT_unitHasStrings, 0, nullptr),
    makeParam("V: Decay",       0, kLogParamMax, 547, kNT_unitHasStrings, 0, nullptr),
    makeParam("V: Sustain",     0, 100, 37, kNT_unitPercent, 0, nullptr),
    makeParam("V: Release",     0, kLogParamMax, 391, kNT_unitHasStrings, 0, nullptr),
    makeParam("V: Glide",       0, 500, 78, kNT_unitMs, 0, nullptr),
    makeParam("V: LFO Rate",    0, kLogParamMax, 775, kNT_unitHasStrings, 0, nullptr),
    makeParam("V: LFO Depth",   0, 100, 46, kNT_unitPercent, 0, nullptr),
    makeParam("V: Echo Time",   45, 880, 285, kNT_unitMs, 0, nullptr),
    makeParam("V: Echo Repeat", 0, 80, 30, kNT_unitPercent, 0, nullptr),
    makeParam("V: Echo Mix",    0, 85, 12, kNT_unitPercent, 0, nullptr),
    makeParam("V: R1 Src", 0, 5, 1, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R1 Dst", 0, 4, 1, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R1 Amt", -100, 100, 13, kNT_unitPercent, 0, nullptr),
    makeParam("V: R2 Src", 0, 5, 2, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R2 Dst", 0, 4, 2, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R2 Amt", -100, 100, 63, kNT_unitPercent, 0, nullptr),
    makeParam("V: R3 Src", 0, 5, 3, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R3 Dst", 0, 4, 3, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R3 Amt", -100, 100, 58, kNT_unitPercent, 0, nullptr),
    makeParam("V: R4 Src", 0, 5, 4, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R4 Dst", 0, 4, 4, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R4 Amt", -100, 100, 17, kNT_unitPercent, 0, nullptr),
    makeParam("V: R5 Src", 0, 5, 0, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R5 Dst", 0, 4, 0, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R5 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("V: R6 Src", 0, 5, 0, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R6 Dst", 0, 4, 0, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R6 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("V: R7 Src", 0, 5, 0, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R7 Dst", 0, 4, 0, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R7 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("V: R8 Src", 0, 5, 0, kNT_unitEnum, 0, kVectorSrcStrings),
    makeParam("V: R8 Dst", 0, 4, 0, kNT_unitEnum, 0, kVectorDstStrings),
    makeParam("V: R8 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),

    // Halyard (58..121) — defaults match halyard-synth.html DEF
    makeParam("H: VCO1 Wave",  0, 3, 1, kNT_unitEnum, 0, kHalyardVcoWaveStrings),
    makeParam("H: VCO1 Range", 0, 4, 2, kNT_unitEnum, 0, kOctaveStrings),
    makeParam("H: VCO1 Width", 0, 100, 50, kNT_unitPercent, 0, nullptr),
    makeParam("H: VCO2 Wave",  0, 3, 1, kNT_unitEnum, 0, kHalyardVcoWaveStrings),
    makeParam("H: VCO2 Range", 0, 4, 2, kNT_unitEnum, 0, kOctaveStrings),
    makeParam("H: VCO2 Semi",  -12, 12, 0, kNT_unitSemitones, 0, nullptr),
    makeParam("H: VCO2 Fine",  -50, 50, 6, kNT_unitCents, 0, nullptr),
    makeParam("H: VCO2 Width", 0, 100, 50, kNT_unitPercent, 0, nullptr),
    makeParam("H: VCO1 Mix",   0, 100, 80, kNT_unitPercent, 0, nullptr),
    makeParam("H: VCO2 Mix",   0, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: Sub Mix",    0, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: Noise Mix",  0, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: Ring Mix",   0, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: Drive",      0, 100, 20, kNT_unitPercent, 0, nullptr),
    makeParam("H: Flt Mode",   0, 3, 0, kNT_unitEnum, 0, kHalyardFilterModeStrings),
    makeParam("H: Cutoff",     0, kLogParamMax, 704, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: Reso",       0, 100, 15, kNT_unitPercent, 0, nullptr),
    makeParam("H: Env1 Amt",   -100, 100, 25, kNT_unitPercent, 0, nullptr),
    makeParam("H: Key Track",  0, 100, 30, kNT_unitPercent, 0, nullptr),
    makeParam("H: E1 Attack",  0, kLogParamMax, 129, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: E1 Decay",   0, kLogParamMax, 532, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: E1 Sustain", 0, 100, 20, kNT_unitPercent, 0, nullptr),
    makeParam("H: E1 Release", 0, kLogParamMax, 482, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: E2 Attack",  0, kLogParamMax, 129, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: E2 Decay",   0, kLogParamMax, 552, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: E2 Sustain", 0, 100, 70, kNT_unitPercent, 0, nullptr),
    makeParam("H: E2 Release", 0, kLogParamMax, 448, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: LFO1 Wave",  0, 3, 0, kNT_unitEnum, 0, kHalyardLfoWaveStrings),
    makeParam("H: LFO1 Rate",  0, kLogParamMax, 711, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: LFO2 Wave",  0, 3, 1, kNT_unitEnum, 0, kHalyardLfoWaveStrings),
    makeParam("H: LFO2 Rate",  0, kLogParamMax, 264, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: Glide",      0, 1000, 0, kNT_unitMs, 0, nullptr),
    makeParam("H: Legato",     0, 1, 1, kNT_unitEnum, 0, kOffOnStrings),
    makeParam("H: Accent",     0, 100, 50, kNT_unitPercent, 0, nullptr),
    makeParam("H: Delay Time", 10, 1500, 375, kNT_unitMs, 0, nullptr),
    makeParam("H: Delay FB",   0, 92, 35, kNT_unitPercent, 0, nullptr),
    makeParam("H: Delay Mix",  0, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: Reverb Dec", 0, kLogParamMax, 527, kNT_unitHasStrings, 0, nullptr),
    makeParam("H: Reverb Mix", 0, 100, 8, kNT_unitPercent, 0, nullptr),
    makeParam("H: Trim",       5, 400, 100, kNT_unitPercent, 0, nullptr),
    makeParam("H: R1 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R1 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R1 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R2 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R2 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R2 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R3 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R3 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R3 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R4 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R4 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R4 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R5 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R5 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R5 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R6 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R6 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R6 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R7 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R7 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R7 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("H: R8 Src", 0, 15, 0, kNT_unitEnum, 0, kHalyardSrcStrings),
    makeParam("H: R8 Dst", 0, 14, 0, kNT_unitEnum, 0, kHalyardDstStrings),
    makeParam("H: R8 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),

    // Strata (122..165) — defaults match Strata-16.html Copper Current
    makeParam("S: Wave A",     0, 3, 0, kNT_unitEnum, 0, kVectorStrataWaveStrings),
    makeParam("S: Wave B",     0, 3, 1, kNT_unitEnum, 0, kVectorStrataWaveStrings),
    makeParam("S: Tune B",     -2400, 2400, 7, kNT_unitSemitones, kNT_scaling100, nullptr),
    makeParam("S: Mix A/B",    0, 100, 29, kNT_unitPercent, 0, nullptr),
    makeParam("S: Sub",        0, 100, 38, kNT_unitPercent, 0, nullptr),
    makeParam("S: Cutoff",     0, kLogParamMax, 358, kNT_unitHasStrings, 0, nullptr),
    makeParam("S: Reso",       0, 190, 105, kNT_unitHasStrings, kNT_scaling10, nullptr),
    makeParam("S: Env Amt",    -400, 600, 345, kNT_unitHasStrings, kNT_scaling100, nullptr),
    makeParam("S: Noise",      0, 100, 2, kNT_unitPercent, 0, nullptr),
    makeParam("S: Drive",      0, 100, 38, kNT_unitPercent, 0, nullptr),
    makeParam("S: Attack",     0, kLogParamMax, 76, kNT_unitHasStrings, 0, nullptr),
    makeParam("S: Decay",      0, kLogParamMax, 439, kNT_unitHasStrings, 0, nullptr),
    makeParam("S: Sustain",    0, 100, 28, kNT_unitPercent, 0, nullptr),
    makeParam("S: Release",    0, kLogParamMax, 351, kNT_unitHasStrings, 0, nullptr),
    makeParam("S: Glide",      0, 600, 12, kNT_unitMs, 0, nullptr),
    makeParam("S: LFO Wave",   0, 3, 3, kNT_unitEnum, 0, kVectorStrataWaveStrings),
    makeParam("S: LFO Rate",   0, kLogParamMax, 262, kNT_unitHasStrings, 0, nullptr),
    makeParam("S: Echo Time",  45, 1500, 388, kNT_unitMs, 0, nullptr),
    makeParam("S: Echo Mix",   0, 100, 19, kNT_unitPercent, 0, nullptr),
    makeParam("S: Echo Regen", 0, 84, 32, kNT_unitPercent, 0, nullptr),
    makeParam("S: R1 Src", 0, 6, 1, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R1 Dst", 0, 5, 2, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R1 Amt", -100, 100, 14, kNT_unitPercent, 0, nullptr),
    makeParam("S: R2 Src", 0, 6, 3, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R2 Dst", 0, 5, 3, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R2 Amt", -100, 100, 18, kNT_unitPercent, 0, nullptr),
    makeParam("S: R3 Src", 0, 6, 4, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R3 Dst", 0, 5, 5, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R3 Amt", -100, 100, 32, kNT_unitPercent, 0, nullptr),
    makeParam("S: R4 Src", 0, 6, 0, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R4 Dst", 0, 5, 0, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R4 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("S: R5 Src", 0, 6, 0, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R5 Dst", 0, 5, 0, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R5 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("S: R6 Src", 0, 6, 0, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R6 Dst", 0, 5, 0, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R6 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("S: R7 Src", 0, 6, 0, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R7 Dst", 0, 5, 0, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R7 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
    makeParam("S: R8 Src", 0, 6, 0, kNT_unitEnum, 0, kStrataSrcStrings),
    makeParam("S: R8 Dst", 0, 5, 0, kNT_unitEnum, 0, kStrataDstStrings),
    makeParam("S: R8 Amt", -100, 100, 0, kNT_unitPercent, 0, nullptr),
};

static_assert(arrayCount(kParameters) == kNumParams, "Parameter table size mismatch");

// ---- Per-Engine Dynamic Parameter Pages (zero duplicate indices per active view) ----

static const uint8_t kPageRouting[] = {
    kParamOutputL, kParamOutputLMode, kParamOutputR, kParamOutputRMode,
    kParamPitchCv, kParamGateCv, kParamAccentCv, kParamVelModCv,
    kParamMidiChannel, kParamZeroVoltNote, kParamBendRange, kParamAccentThresh,
};

// Vector pages (7 pages)
static const uint8_t kPageVMain[] = {
    kParamEngine, kParamVCutoff, kParamVReso, kParamVDrive, kParamVolume,
};
static const uint8_t kPageVOsc[] = {
    kParamVWaveA, kParamVOctA, kParamVLevelA,
    kParamVWaveB, kParamVOctB, kParamVLevelB, kParamVFineB, kParamVGlide,
};
static const uint8_t kPageVEnvLfo[] = {
    kParamVAttack, kParamVDecay, kParamVSustain, kParamVRelease,
    kParamVLfoRate, kParamVLfoDepth,
};
static const uint8_t kPageVEcho[] = {
    kParamVEchoTime, kParamVEchoRepeat, kParamVEchoMix,
};
static const uint8_t kPageVPatchA[] = {
    kParamVR1Src, kParamVR1Dst, kParamVR1Amt,
    kParamVR2Src, kParamVR2Dst, kParamVR2Amt,
    kParamVR3Src, kParamVR3Dst, kParamVR3Amt,
    kParamVR4Src, kParamVR4Dst, kParamVR4Amt,
};
static const uint8_t kPageVPatchB[] = {
    kParamVR5Src, kParamVR5Dst, kParamVR5Amt,
    kParamVR6Src, kParamVR6Dst, kParamVR6Amt,
    kParamVR7Src, kParamVR7Dst, kParamVR7Amt,
    kParamVR8Src, kParamVR8Dst, kParamVR8Amt,
};

static const _NT_parameterPage kVectorPages[] = {
    makePage("Main",      static_cast<uint8_t>(arrayCount(kPageVMain)),   0, kPageVMain),
    makePage("Osc",       static_cast<uint8_t>(arrayCount(kPageVOsc)),    0, kPageVOsc),
    makePage("Env & LFO", static_cast<uint8_t>(arrayCount(kPageVEnvLfo)), 0, kPageVEnvLfo),
    makePage("Echo",      static_cast<uint8_t>(arrayCount(kPageVEcho)),   0, kPageVEcho),
    makePage("Patch 1-4", static_cast<uint8_t>(arrayCount(kPageVPatchA)), 1, kPageVPatchA),
    makePage("Patch 5-8", static_cast<uint8_t>(arrayCount(kPageVPatchB)), 1, kPageVPatchB),
    makePage("Routing",   static_cast<uint8_t>(arrayCount(kPageRouting)), 0, kPageRouting),
};

// Halyard pages (9 pages)
static const uint8_t kPageHMain[] = {
    kParamEngine, kParamHFltMode, kParamHCutoff, kParamHReso,
    kParamHFltEnv, kParamHKeyTrack, kParamHDrive, kParamVolume,
};
static const uint8_t kPageHVco[] = {
    kParamHO1Wave, kParamHO1Oct, kParamHPw1,
    kParamHO2Wave, kParamHO2Oct, kParamHO2Semi, kParamHO2Fine, kParamHPw2,
};
static const uint8_t kPageHMixer[] = {
    kParamHM1, kParamHM2, kParamHMs, kParamHMn, kParamHMr, kParamHTrim,
};
static const uint8_t kPageHEnvs[] = {
    kParamHE1Attack, kParamHE1Decay, kParamHE1Sustain, kParamHE1Release,
    kParamHE2Attack, kParamHE2Decay, kParamHE2Sustain, kParamHE2Release,
};
static const uint8_t kPageHLfoPlay[] = {
    kParamHLfo1Wave, kParamHLfo1Rate, kParamHLfo2Wave, kParamHLfo2Rate,
    kParamHGlide, kParamHLegato, kParamHAccent,
};
static const uint8_t kPageHFx[] = {
    kParamHDelayTime, kParamHDelayFb, kParamHDelayMix, kParamHRevDecay, kParamHRevMix,
};
static const uint8_t kPageHPatchA[] = {
    kParamHR1Src, kParamHR1Dst, kParamHR1Amt,
    kParamHR2Src, kParamHR2Dst, kParamHR2Amt,
    kParamHR3Src, kParamHR3Dst, kParamHR3Amt,
    kParamHR4Src, kParamHR4Dst, kParamHR4Amt,
};
static const uint8_t kPageHPatchB[] = {
    kParamHR5Src, kParamHR5Dst, kParamHR5Amt,
    kParamHR6Src, kParamHR6Dst, kParamHR6Amt,
    kParamHR7Src, kParamHR7Dst, kParamHR7Amt,
    kParamHR8Src, kParamHR8Dst, kParamHR8Amt,
};

static const _NT_parameterPage kHalyardPages[] = {
    makePage("Main",       static_cast<uint8_t>(arrayCount(kPageHMain)),    0, kPageHMain),
    makePage("VCO",        static_cast<uint8_t>(arrayCount(kPageHVco)),     0, kPageHVco),
    makePage("Mixer",      static_cast<uint8_t>(arrayCount(kPageHMixer)),   0, kPageHMixer),
    makePage("Envelopes",  static_cast<uint8_t>(arrayCount(kPageHEnvs)),    0, kPageHEnvs),
    makePage("LFO & Play", static_cast<uint8_t>(arrayCount(kPageHLfoPlay)), 0, kPageHLfoPlay),
    makePage("FX",         static_cast<uint8_t>(arrayCount(kPageHFx)),      0, kPageHFx),
    makePage("Patch 1-4",  static_cast<uint8_t>(arrayCount(kPageHPatchA)),  2, kPageHPatchA),
    makePage("Patch 5-8",  static_cast<uint8_t>(arrayCount(kPageHPatchB)),  2, kPageHPatchB),
    makePage("Routing",    static_cast<uint8_t>(arrayCount(kPageRouting)),  0, kPageRouting),
};

// Strata pages (7 pages)
static const uint8_t kPageSMain[] = {
    kParamEngine, kParamSCutoff, kParamSReso, kParamSEnvOct, kParamSDrive, kParamVolume,
};
static const uint8_t kPageSOsc[] = {
    kParamSWaveA, kParamSWaveB, kParamSTuneB, kParamSMixAB,
    kParamSSub, kParamSNoise, kParamSGlide,
};
static const uint8_t kPageSEnvLfo[] = {
    kParamSAttack, kParamSDecay, kParamSSustain, kParamSRelease,
    kParamSLfoWave, kParamSLfoRate,
};
static const uint8_t kPageSEcho[] = {
    kParamSEchoTime, kParamSEchoMix, kParamSEchoRegen,
};
static const uint8_t kPageSPatchA[] = {
    kParamSR1Src, kParamSR1Dst, kParamSR1Amt,
    kParamSR2Src, kParamSR2Dst, kParamSR2Amt,
    kParamSR3Src, kParamSR3Dst, kParamSR3Amt,
    kParamSR4Src, kParamSR4Dst, kParamSR4Amt,
};
static const uint8_t kPageSPatchB[] = {
    kParamSR5Src, kParamSR5Dst, kParamSR5Amt,
    kParamSR6Src, kParamSR6Dst, kParamSR6Amt,
    kParamSR7Src, kParamSR7Dst, kParamSR7Amt,
    kParamSR8Src, kParamSR8Dst, kParamSR8Amt,
};

static const _NT_parameterPage kStrataPages[] = {
    makePage("Main",      static_cast<uint8_t>(arrayCount(kPageSMain)),   0, kPageSMain),
    makePage("Osc",       static_cast<uint8_t>(arrayCount(kPageSOsc)),    0, kPageSOsc),
    makePage("Env & LFO", static_cast<uint8_t>(arrayCount(kPageSEnvLfo)), 0, kPageSEnvLfo),
    makePage("Echo",      static_cast<uint8_t>(arrayCount(kPageSEcho)),   0, kPageSEcho),
    makePage("Patch 1-4", static_cast<uint8_t>(arrayCount(kPageSPatchA)), 3, kPageSPatchA),
    makePage("Patch 5-8", static_cast<uint8_t>(arrayCount(kPageSPatchB)), 3, kPageSPatchB),
    makePage("Routing",   static_cast<uint8_t>(arrayCount(kPageRouting)), 0, kPageRouting),
};

static const size_t kMaxActivePages = arrayCount(kHalyardPages);

// ---- Algorithm Instance ----

struct ThreeAlgorithm : public _NT_algorithm {
    explicit ThreeAlgorithm(FxRackDram* dramIn, float sr)
        : dram(dramIn),
          sampleRate(sr),
          activeEngine(kEngineHalyard),
          pendingEngine(kEngineHalyard),
          fadingFromEngine(-1),
          fadeProgress(1.0f),
          fadeStep(1.0f / (0.012f * sr)),
          volumeTarget(0.7f),
          volumeSmooth(0.7f),
          volumeSmoothCoeff(tauToCoeff(0.012f, sr)),
          fxDirty(true),
          fxMutedAfterPanic(false),
          hasStepped(false),
          lastNote(),
          pageSet() {
        parameters = kParameters;
        parameterPages = &pageSet;
        vIncludingCommon = nullptr;
        v = nullptr;
        memset(pageDefinitions, 0, sizeof(pageDefinitions));
        lastNote.midiPitch = 48.0f;
        outDcL.setCutoff(16.0f, sr);
        outDcR.setCutoff(16.0f, sr);
        controller.reset(sr);
        vectorVoice.reset(sr);
        halyardVoice.reset(sr);
        strataVoice.reset(sr);
        fxRack.init(dramIn, sr);
    }

    FxRackDram* dram;
    float sampleRate;

    VoiceController controller;
    VectorVoice vectorVoice;
    HalyardVoice halyardVoice;
    StrataVoice strataVoice;
    FxRack fxRack;

    VectorParams vectorParams;
    HalyardParams halyardParams;
    StrataParams strataParams;

    int activeEngine;
    int pendingEngine;
    int fadingFromEngine;
    float fadeProgress;
    float fadeStep;

    float volumeTarget;
    float volumeSmooth;
    float volumeSmoothCoeff;
    bool fxDirty;
    bool fxMutedAfterPanic;
    bool hasStepped;

    NoteControl lastNote;
    DcBlocker outDcL;
    DcBlocker outDcR;

    _NT_parameterPage pageDefinitions[kMaxActivePages];
    _NT_parameterPages pageSet;
};

static void loadEnginePages(ThreeAlgorithm* alg, int engine) {
    const _NT_parameterPage* srcPages = kHalyardPages;
    size_t count = arrayCount(kHalyardPages);
    if (engine == kEngineVector) {
        srcPages = kVectorPages;
        count = arrayCount(kVectorPages);
    } else if (engine == kEngineStrata) {
        srcPages = kStrataPages;
        count = arrayCount(kStrataPages);
    }
    memcpy(alg->pageDefinitions, srcPages, count * sizeof(_NT_parameterPage));
    alg->pageSet.numPages = static_cast<uint32_t>(count);
    alg->pageSet.pages = alg->pageDefinitions;
}

static void pushFxSettings(ThreeAlgorithm* alg, int engine) {
    FxSettings fx = {};
    if (engine == kEngineVector) {
        fx.delayTimeMs = alg->vectorParams.echoTimeMs;
        fx.delayFeedback = alg->vectorParams.echoFbPct * 0.01f;
        fx.delayLpHz = 3600.0f;
        fx.delaySendGain = alg->vectorParams.echoMixPct * 0.01f * 0.83f;
        fx.delayReturnGain = 1.0f;
        fx.delayToReverbGain = 0.0f;
        fx.updateReverbDecay = false;
        fx.reverbSendGain = 0.0f;
        fx.reverbDecaySec = alg->halyardParams.reverbDecay;
        fx.reverbWetGain = 0.0f;
    } else if (engine == kEngineHalyard) {
        fx.delayTimeMs = alg->halyardParams.delayTimeMs;
        fx.delayFeedback = alg->halyardParams.delayFb;
        fx.delayLpHz = 3600.0f;
        fx.delaySendGain = alg->halyardParams.delayMix;
        fx.delayReturnGain = 1.0f;
        fx.delayToReverbGain = 1.0f;
        fx.updateReverbDecay = true;
        fx.reverbSendGain = 1.0f;
        fx.reverbDecaySec = alg->halyardParams.reverbDecay;
        fx.reverbWetGain = alg->halyardParams.reverbMix * 1.4f;
    } else {
        fx.delayTimeMs = alg->strataParams.echoTimeMs;
        fx.delayFeedback = alg->strataParams.echoRegen;
        fx.delayLpHz = 3400.0f;
        fx.delaySendGain = alg->strataParams.echoMix * 0.84f;
        fx.delayReturnGain = 1.0f;
        fx.delayToReverbGain = 0.0f;
        fx.updateReverbDecay = false;
        fx.reverbSendGain = 0.0f;
        fx.reverbDecaySec = alg->halyardParams.reverbDecay;
        fx.reverbWetGain = 0.0f;
    }
    alg->fxRack.setSettings(fx);
    alg->fxDirty = false;
}

static void renderEngineSample(ThreeAlgorithm* alg, int engine, const NoteControl& nc,
                               float& dryL, float& dryR,
                               float& delaySend, float& delayModSec) {
    if (engine == kEngineVector) {
        VectorVoiceOutput vo;
        alg->vectorVoice.processSample(nc, vo);
        dryL = vo.dry;
        dryR = vo.dry;
        delaySend = vo.delaySend;
        delayModSec = 0.0f;
    } else if (engine == kEngineHalyard) {
        HalyardVoiceOutput ho;
        alg->halyardVoice.processSample(nc, ho);
        dryL = ho.dryL;
        dryR = ho.dryR;
        delaySend = ho.delaySend;
        delayModSec = ho.delayModSec;
    } else {
        StrataVoiceOutput so;
        alg->strataVoice.processSample(nc, so);
        dryL = so.dry;
        dryR = so.dry;
        delaySend = so.delaySend;
        delayModSec = 0.0f;
    }
}

static float applyEngineLimiter(int engine, float x) {
    if (engine == kEngineVector)
        return VectorVoice::applyOutputLimiter(x);
    if (engine == kEngineHalyard)
        return HalyardVoice::applyOutputLimiter(x);
    return StrataVoice::applyOutputLimiter(x);
}

// ---- API Callbacks ----

static void calculateRequirements(_NT_algorithmRequirements& req, const int32_t*) {
    req.numParameters = static_cast<uint32_t>(kNumParams);
    req.sram = sizeof(ThreeAlgorithm);
    req.dram = sizeof(FxRackDram);
    req.dtc = 0;
    req.itc = 0;
}

static _NT_algorithm* construct(const _NT_algorithmMemoryPtrs& ptrs,
                                const _NT_algorithmRequirements&,
                                const int32_t*) {
    const float sr = (NT_globals.sampleRate > 0u)
        ? static_cast<float>(NT_globals.sampleRate)
        : 48000.0f;
    FxRackDram* dram = new (ptrs.dram) FxRackDram();
    ThreeAlgorithm* alg = new (ptrs.sram) ThreeAlgorithm(dram, sr);
    loadEnginePages(alg, kEngineHalyard);
    pushFxSettings(alg, kEngineHalyard);
    return alg;
}

static void parameterChanged(_NT_algorithm* self, int p) {
    ThreeAlgorithm* alg = static_cast<ThreeAlgorithm*>(self);
    if (p < 0 || p >= kNumParams)
        return;

    const int16_t raw = alg->v[p];

    // Vector route slots (34..57)
    if (p >= kParamVR1Src && p <= kParamVR8Amt) {
        const int offset = p - kParamVR1Src;
        const int slot = offset / 3;
        const int field = offset % 3;
        if (field == 0)
            alg->vectorParams.routes[slot].src = static_cast<uint8_t>(raw);
        else if (field == 1)
            alg->vectorParams.routes[slot].dst = static_cast<uint8_t>(raw);
        else
            alg->vectorParams.routes[slot].depth = static_cast<int8_t>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        return;
    }

    // Halyard route slots (98..121)
    if (p >= kParamHR1Src && p <= kParamHR8Amt) {
        const int offset = p - kParamHR1Src;
        const int slot = offset / 3;
        const int field = offset % 3;
        if (field == 0)
            alg->halyardParams.routes[slot].src = static_cast<uint8_t>(raw);
        else if (field == 1)
            alg->halyardParams.routes[slot].dst = static_cast<uint8_t>(raw);
        else
            alg->halyardParams.routes[slot].depth = static_cast<int8_t>(raw);
        alg->halyardVoice.setParams(alg->halyardParams);
        return;
    }

    // Strata route slots (142..165, final block of kParameters)
    if (p >= kParamSR1Src) {
        const int offset = p - kParamSR1Src;
        const int slot = offset / 3;
        const int field = offset % 3;
        if (field == 0)
            alg->strataParams.routes[slot].src = static_cast<uint8_t>(raw);
        else if (field == 1)
            alg->strataParams.routes[slot].dst = static_cast<uint8_t>(raw);
        else
            alg->strataParams.routes[slot].depth = static_cast<int8_t>(raw);
        alg->strataVoice.setParams(alg->strataParams);
        return;
    }

    switch (p) {
    // Common
    case kParamEngine: {
        const int nextEngine = (raw < 0) ? 0 : (raw >= kNumEngines ? (kNumEngines - 1) : raw);
        if (nextEngine != alg->pendingEngine) {
            alg->pendingEngine = nextEngine;
            loadEnginePages(alg, nextEngine);
            const int32_t algIdx = NT_algorithmIndex(alg);
            if (algIdx >= 0)
                NT_updateParameterPages(static_cast<uint32_t>(algIdx));
        }
        break;
    }
    case kParamMidiChannel:
        alg->controller.setMidiChannel(raw);
        break;
    case kParamZeroVoltNote:
        alg->controller.setZeroVoltMidiNote(raw);
        break;
    case kParamBendRange:
        alg->controller.setBendRangeSemitones(static_cast<float>(raw));
        break;
    case kParamAccentThresh:
        alg->controller.setAccentThresholdVolts(static_cast<float>(raw) * 0.1f);
        break;
    case kParamVolume:
        alg->volumeTarget = clampf(static_cast<float>(raw) * 0.01f, 0.0f, 1.0f);
        break;

    // Vector voice
    case kParamVWaveA:
        alg->vectorParams.waveA = raw;
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVOctA:
        alg->vectorParams.octA = raw;
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVLevelA:
        alg->vectorParams.levelA = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVWaveB:
        alg->vectorParams.waveB = raw;
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVOctB:
        alg->vectorParams.octB = raw;
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVLevelB:
        alg->vectorParams.levelB = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVFineB:
        alg->vectorParams.fineB = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVCutoff:
        alg->vectorParams.cutoffHz = logParamToValue(
            raw, kLogParamMax, kVCutoffMinHz, kVCutoffMaxHz);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVReso:
        alg->vectorParams.resonance = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVDrive:
        alg->vectorParams.drive = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVAttack:
        alg->vectorParams.attackMs = logParamToValue(
            raw, kLogParamMax, kVAttackMinMs, kVAttackMaxMs);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVDecay:
        alg->vectorParams.decayMs = logParamToValue(
            raw, kLogParamMax, kVDecayMinMs, kVDecayMaxMs);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVSustain:
        alg->vectorParams.sustainPct = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVRelease:
        alg->vectorParams.releaseMs = logParamToValue(
            raw, kLogParamMax, kVReleaseMinMs, kVReleaseMaxMs);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVGlide:
        alg->vectorParams.glideMs = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVLfoRate:
        alg->vectorParams.lfoRateHz = logParamToValue(
            raw, kLogParamMax, kVLfoRateMinHz, kVLfoRateMaxHz);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVLfoDepth:
        alg->vectorParams.lfoDepthPct = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        break;
    case kParamVEchoTime:
        alg->vectorParams.echoTimeMs = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        alg->fxDirty = true;
        break;
    case kParamVEchoRepeat:
        alg->vectorParams.echoFbPct = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        alg->fxDirty = true;
        break;
    case kParamVEchoMix:
        alg->vectorParams.echoMixPct = static_cast<float>(raw);
        alg->vectorVoice.setParams(alg->vectorParams);
        alg->fxDirty = true;
        break;

    // Halyard voice
    case kParamHO1Wave:
        alg->halyardParams.o1Wave = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHO1Oct:
        alg->halyardParams.o1Oct = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHPw1:
        alg->halyardParams.pw1 = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHO2Wave:
        alg->halyardParams.o2Wave = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHO2Oct:
        alg->halyardParams.o2Oct = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHO2Semi:
        alg->halyardParams.o2Semi = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHO2Fine:
        alg->halyardParams.o2Fine = static_cast<float>(raw);
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHPw2:
        alg->halyardParams.pw2 = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHM1:
        alg->halyardParams.mixVco1 = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHM2:
        alg->halyardParams.mixVco2 = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHMs:
        alg->halyardParams.mixSub = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHMn:
        alg->halyardParams.mixNoise = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHMr:
        alg->halyardParams.mixRing = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHDrive:
        alg->halyardParams.drive = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHFltMode:
        alg->halyardParams.filterMode = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHCutoff:
        alg->halyardParams.cutoffHz = logParamToValue(
            raw, kLogParamMax, kHCutoffMinHz, kHCutoffMaxHz);
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHReso:
        alg->halyardParams.resonance = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHFltEnv:
        alg->halyardParams.filterEnv = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHKeyTrack:
        alg->halyardParams.keyTrack = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE1Attack:
        alg->halyardParams.e1AttackSec = logParamToValue(
            raw, kLogParamMax, kHAttackMinMs, kHAttackMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE1Decay:
        alg->halyardParams.e1DecaySec = logParamToValue(
            raw, kLogParamMax, kHDecRelMinMs, kHDecRelMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE1Sustain:
        alg->halyardParams.e1Sustain = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE1Release:
        alg->halyardParams.e1ReleaseSec = logParamToValue(
            raw, kLogParamMax, kHDecRelMinMs, kHDecRelMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE2Attack:
        alg->halyardParams.e2AttackSec = logParamToValue(
            raw, kLogParamMax, kHAttackMinMs, kHAttackMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE2Decay:
        alg->halyardParams.e2DecaySec = logParamToValue(
            raw, kLogParamMax, kHDecRelMinMs, kHDecRelMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE2Sustain:
        alg->halyardParams.e2Sustain = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHE2Release:
        alg->halyardParams.e2ReleaseSec = logParamToValue(
            raw, kLogParamMax, kHDecRelMinMs, kHDecRelMaxMs) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHLfo1Wave:
        alg->halyardParams.lfo1Wave = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHLfo1Rate:
        alg->halyardParams.lfo1RateHz = logParamToValue(
            raw, kLogParamMax, kHLfoRateMinHz, kHLfoRateMaxHz);
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHLfo2Wave:
        alg->halyardParams.lfo2Wave = raw;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHLfo2Rate:
        alg->halyardParams.lfo2RateHz = logParamToValue(
            raw, kLogParamMax, kHLfoRateMinHz, kHLfoRateMaxHz);
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHGlide:
        alg->halyardParams.glideSec = static_cast<float>(raw) * 0.001f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHLegato:
        alg->halyardParams.legato = (raw != 0);
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHAccent:
        alg->halyardParams.accentAmt = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;
    case kParamHDelayTime:
        alg->halyardParams.delayTimeMs = static_cast<float>(raw);
        alg->halyardVoice.setParams(alg->halyardParams);
        alg->fxDirty = true;
        break;
    case kParamHDelayFb:
        alg->halyardParams.delayFb = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        alg->fxDirty = true;
        break;
    case kParamHDelayMix:
        alg->halyardParams.delayMix = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        alg->fxDirty = true;
        break;
    case kParamHRevDecay:
        alg->halyardParams.reverbDecay = logParamToValue(
            raw, kLogParamMax, kHRevDecayMinSec, kHRevDecayMaxSec);
        alg->halyardVoice.setParams(alg->halyardParams);
        alg->fxDirty = true;
        break;
    case kParamHRevMix:
        alg->halyardParams.reverbMix = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        alg->fxDirty = true;
        break;
    case kParamHTrim:
        alg->halyardParams.trim = static_cast<float>(raw) * 0.01f;
        alg->halyardVoice.setParams(alg->halyardParams);
        break;

    // Strata voice
    case kParamSWaveA:
        alg->strataParams.waveA = raw;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSWaveB:
        alg->strataParams.waveB = raw;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSTuneB:
        alg->strataParams.tuneBSemis = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSMixAB:
        alg->strataParams.mixAB = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSSub:
        alg->strataParams.subLevel = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSCutoff:
        alg->strataParams.cutoffHz = logParamToValue(
            raw, kLogParamMax, kSCutoffMinHz, kSCutoffMaxHz);
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSReso:
        alg->strataParams.resDb = static_cast<float>(raw) * 0.1f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSEnvOct:
        alg->strataParams.envOct = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSNoise:
        alg->strataParams.noiseLevel = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSDrive:
        alg->strataParams.drive = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSAttack:
        alg->strataParams.attackSec = logParamToValue(
            raw, kLogParamMax, kSAttackMinMs, kSAttackMaxMs) * 0.001f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSDecay:
        alg->strataParams.decaySec = logParamToValue(
            raw, kLogParamMax, kSDecayMinMs, kSDecayMaxMs) * 0.001f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSSustain:
        alg->strataParams.sustain = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSRelease:
        alg->strataParams.releaseSec = logParamToValue(
            raw, kLogParamMax, kSReleaseMinMs, kSReleaseMaxMs) * 0.001f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSGlide:
        alg->strataParams.glideSec = static_cast<float>(raw) * 0.001f;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSLfoWave:
        alg->strataParams.lfoWave = raw;
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSLfoRate:
        alg->strataParams.lfoRateHz = logParamToValue(
            raw, kLogParamMax, kSLfoRateMinHz, kSLfoRateMaxHz);
        alg->strataVoice.setParams(alg->strataParams);
        break;
    case kParamSEchoTime:
        alg->strataParams.echoTimeMs = static_cast<float>(raw);
        alg->strataVoice.setParams(alg->strataParams);
        alg->fxDirty = true;
        break;
    case kParamSEchoMix:
        alg->strataParams.echoMix = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        alg->fxDirty = true;
        break;
    case kParamSEchoRegen:
        alg->strataParams.echoRegen = static_cast<float>(raw) * 0.01f;
        alg->strataVoice.setParams(alg->strataParams);
        alg->fxDirty = true;
        break;
    default:
        break;
    }
}

static void midiMessage(_NT_algorithm* self, uint8_t b0, uint8_t b1, uint8_t b2) {
    ThreeAlgorithm* alg = static_cast<ThreeAlgorithm*>(self);
    alg->controller.midiMessage(b0, b1, b2);
}

static void midiRealtime(_NT_algorithm* self, uint8_t byte) {
    ThreeAlgorithm* alg = static_cast<ThreeAlgorithm*>(self);
    alg->controller.midiRealtime(byte);
}

static void step(_NT_algorithm* self, float* busFrames, int numFramesBy4) {
    ThreeAlgorithm* alg = static_cast<ThreeAlgorithm*>(self);
    const int numFrames = numFramesBy4 * 4;
    if (numFrames <= 0)
        return;

    // Handle runtime sample rate changes safely
    const float hostSr = (NT_globals.sampleRate > 0u)
        ? static_cast<float>(NT_globals.sampleRate)
        : 48000.0f;
    if (fabsf(hostSr - alg->sampleRate) > 1.0f) {
        alg->sampleRate = hostSr;
        alg->fadeStep = 1.0f / (0.012f * hostSr);
        alg->volumeSmoothCoeff = tauToCoeff(0.012f, hostSr);
        alg->outDcL.setCutoff(16.0f, hostSr);
        alg->outDcR.setCutoff(16.0f, hostSr);
        alg->controller.setSampleRate(hostSr);
        alg->vectorVoice.setSampleRate(hostSr);
        alg->halyardVoice.setSampleRate(hostSr);
        alg->strataVoice.setSampleRate(hostSr);
        alg->fxRack.setSampleRate(hostSr);
        alg->fxDirty = true;
    }

    const bool hardSilence = alg->controller.consumeHardSilenceFlag();

    // Handle hard panic (CC 120 / System Reset 0xFF) first, cancelling any active crossfade
    if (hardSilence) {
        alg->fadingFromEngine = -1;
        alg->fadeProgress = 1.0f;
        if (alg->pendingEngine != alg->activeEngine) {
            alg->activeEngine = alg->pendingEngine;
            alg->fxDirty = true;
        }
        alg->lastNote.gate = false;
        alg->lastNote.retrigger = false;
        alg->lastNote.legatoChange = false;
        alg->lastNote.pitchBendSemis = 0.0f;
        alg->vectorVoice.hardSilence();
        alg->halyardVoice.hardSilence();
        alg->strataVoice.hardSilence();
        alg->fxRack.clear();
        alg->fxMutedAfterPanic = true;
    } else if (!alg->hasStepped) {
        // First audio block after construct/preset load: apply selected engine and snap smoothers.
        alg->activeEngine = alg->pendingEngine;
        alg->fadingFromEngine = -1;
        alg->fadeProgress = 1.0f;
        if (alg->activeEngine == kEngineVector)
            alg->vectorVoice.syncOnActivate(alg->lastNote);
        else if (alg->activeEngine == kEngineHalyard)
            alg->halyardVoice.syncOnActivate(alg->lastNote);
        else
            alg->strataVoice.syncOnActivate(alg->lastNote);
        alg->fxDirty = true;
    } else if (alg->fadingFromEngine < 0 && alg->pendingEngine != alg->activeEngine) {
        // Start a 12 ms click-safe crossfade once any previous crossfade completes; preserve FX tails.
        alg->fadingFromEngine = alg->activeEngine;
        alg->activeEngine = alg->pendingEngine;
        alg->fadeProgress = 0.0f;
        if (alg->activeEngine == kEngineVector)
            alg->vectorVoice.syncOnActivate(alg->lastNote);
        else if (alg->activeEngine == kEngineHalyard)
            alg->halyardVoice.syncOnActivate(alg->lastNote);
        else
            alg->strataVoice.syncOnActivate(alg->lastNote);
        alg->fxDirty = true;
    }

    alg->hasStepped = true;

    if (alg->fxDirty) {
        pushFxSettings(alg, alg->activeEngine);
    }

    // Validate 1-based bus indices once at the boundary (0 = None)
    const int outLBus = alg->v[kParamOutputL];
    const int outRBus = alg->v[kParamOutputR];
    const bool replaceL = alg->v[kParamOutputLMode] != 0;
    const bool replaceR = alg->v[kParamOutputRMode] != 0;

    float* outL = (outLBus > 0 && outLBus <= kNT_lastBus)
        ? busFrames + (outLBus - 1) * numFrames
        : nullptr;
    float* outR = (outRBus > 0 && outRBus <= kNT_lastBus)
        ? busFrames + (outRBus - 1) * numFrames
        : nullptr;

    const int pitchBus = alg->v[kParamPitchCv];
    const int gateBus = alg->v[kParamGateCv];
    const int accBus = alg->v[kParamAccentCv];
    const int modBus = alg->v[kParamVelModCv];

    const float* pitchCv = (pitchBus > 0 && pitchBus <= kNT_lastBus)
        ? busFrames + (pitchBus - 1) * numFrames
        : nullptr;
    const float* gateCv = (gateBus > 0 && gateBus <= kNT_lastBus)
        ? busFrames + (gateBus - 1) * numFrames
        : nullptr;
    const float* accCv = (accBus > 0 && accBus <= kNT_lastBus)
        ? busFrames + (accBus - 1) * numFrames
        : nullptr;
    const float* modCv = (modBus > 0 && modBus <= kNT_lastBus)
        ? busFrames + (modBus - 1) * numFrames
        : nullptr;

    const bool allowMidiLegato = (alg->activeEngine != kEngineHalyard) || alg->halyardParams.legato;

    for (int i = 0; i < numFrames; ++i) {
        CvSample cv;
        cv.hasPitchCv = (pitchCv != nullptr);
        cv.pitchCvVolts = cv.hasPitchCv ? pitchCv[i] : 0.0f;
        cv.hasGateCv = (gateCv != nullptr);
        cv.gateCvVolts = cv.hasGateCv ? gateCv[i] : 0.0f;
        cv.hasAccentCv = (accCv != nullptr);
        cv.accentCvVolts = cv.hasAccentCv ? accCv[i] : 0.0f;
        cv.hasVelModCv = (modCv != nullptr);
        cv.velModCvVolts = cv.hasVelModCv ? modCv[i] : 0.0f;

        NoteControl nc;
        alg->controller.processSample(cv, allowMidiLegato, nc);
        alg->lastNote = nc;
        if (nc.gate || nc.retrigger) {
            alg->fxMutedAfterPanic = false;
        }

        float dryL = 0.0f;
        float dryR = 0.0f;
        float delaySend = 0.0f;
        float delayModSec = 0.0f;

        renderEngineSample(alg, alg->activeEngine, nc, dryL, dryR, delaySend, delayModSec);

        const int fadeFrom = alg->fadingFromEngine;
        float wNew = 1.0f;
        float wOld = 0.0f;
        if (fadeFrom >= 0) {
            // Smoothstep (C1 zero-slope endpoints) keeps switch start/end strictly continuous
            const float p = clampf(alg->fadeProgress, 0.0f, 1.0f);
            wNew = p * p * (3.0f - 2.0f * p);
            wOld = 1.0f - wNew;

            float oldL = 0.0f;
            float oldR = 0.0f;
            float oldSend = 0.0f;
            float oldMod = 0.0f;
            renderEngineSample(alg, fadeFrom, nc, oldL, oldR, oldSend, oldMod);

            dryL = oldL * wOld + dryL * wNew;
            dryR = oldR * wOld + dryR * wNew;
            delaySend = oldSend * wOld + delaySend * wNew;
            delayModSec = oldMod * wOld + delayModSec * wNew;
        }

        float fxL = dryL;
        float fxR = dryR;
        if (!alg->fxMutedAfterPanic) {
            alg->fxRack.processSampleWithSend(dryL, dryR, delaySend, delayModSec, fxL, fxR);
        }

        alg->volumeSmooth += alg->volumeSmoothCoeff * (alg->volumeTarget - alg->volumeSmooth);
        float limL = applyEngineLimiter(alg->activeEngine, fxL);
        float limR = applyEngineLimiter(alg->activeEngine, fxR);
        if (fadeFrom >= 0) {
            // Crossfade the per-engine limiter output with the same weight so neither dry audio
            // nor shared delay/reverb tails step in level at the switch boundary.
            const float oldLimL = applyEngineLimiter(fadeFrom, fxL);
            const float oldLimR = applyEngineLimiter(fadeFrom, fxR);
            limL = oldLimL * wOld + limL * wNew;
            limR = oldLimR * wOld + limR * wNew;

            alg->fadeProgress += alg->fadeStep;
            if (alg->fadeProgress >= 1.0f) {
                alg->fadeProgress = 1.0f;
                alg->fadingFromEngine = -1;
            }
        }

        // Scale normalized audio [-1, +1] to Eurorack +-5 V nominal ceiling
        const float outSampleL = clampf(
            alg->outDcL.process(limL * alg->volumeSmooth) * 5.0f, -5.0f, 5.0f);
        const float outSampleR = clampf(
            alg->outDcR.process(limR * alg->volumeSmooth) * 5.0f, -5.0f, 5.0f);

        if (outL != nullptr)
            outL[i] = replaceL ? outSampleL : (outL[i] + outSampleL);
        if (outR != nullptr) {
            if (outR == outL) {
                // If user routes L and R to the same bus, average cleanly rather than doubling
                const float mono = 0.5f * (outSampleL + outSampleR);
                outL[i] = replaceL ? mono : (outL[i] - outSampleL + mono);
            } else {
                outR[i] = replaceR ? outSampleR : (outR[i] + outSampleR);
            }
        }
    }
}

// ---- Lightweight String Formatting (zero snprintf / double dependencies) ----

static int appendUInt(int value, char* buf) {
    char rev[12];
    int n = 0;
    int v = value < 0 ? -value : value;
    do {
        rev[n++] = static_cast<char>('0' + (v % 10));
        v /= 10;
    } while (v > 0);
    for (int i = 0; i < n; ++i)
        buf[i] = rev[n - 1 - i];
    return n;
}

static int appendStr(const char* s, char* buf) {
    int n = 0;
    while (s[n] != '\0') {
        buf[n] = s[n];
        ++n;
    }
    return n;
}

static int appendFixed(int scaledValue, int decimals, bool showPlus, char* buf) {
    int len = 0;
    int mag = scaledValue;
    if (scaledValue < 0) {
        buf[len++] = '-';
        mag = -scaledValue;
    } else if (showPlus && scaledValue > 0) {
        buf[len++] = '+';
    }
    int div = 1;
    for (int i = 0; i < decimals; ++i)
        div *= 10;
    const int whole = mag / div;
    const int frac = mag % div;
    len += appendUInt(whole, buf + len);
    if (decimals > 0) {
        buf[len++] = '.';
        for (int i = decimals - 1; i >= 0; --i) {
            int p = 1;
            for (int j = 0; j < i; ++j)
                p *= 10;
            buf[len++] = static_cast<char>('0' + ((frac / p) % 10));
        }
    }
    return len;
}

static int formatFreqHz(float hz, char* buf) {
    int len = 0;
    if (hz >= 10000.0f) {
        const int scaled = static_cast<int>(hz * 0.01f + 0.5f); // tenths of kHz
        len += appendFixed(scaled, 1, false, buf + len);
        len += appendStr(" kHz", buf + len);
    } else if (hz >= 1000.0f) {
        const int scaled = static_cast<int>(hz * 0.1f + 0.5f); // hundredths of kHz
        len += appendFixed(scaled, 2, false, buf + len);
        len += appendStr(" kHz", buf + len);
    } else if (hz >= 20.0f) {
        len += appendUInt(static_cast<int>(hz + 0.5f), buf + len);
        len += appendStr(" Hz", buf + len);
    } else {
        const int scaled = static_cast<int>(hz * 100.0f + 0.5f);
        len += appendFixed(scaled, 2, false, buf + len);
        len += appendStr(" Hz", buf + len);
    }
    buf[len] = '\0';
    return len;
}

static int formatTimeMs(float ms, char* buf) {
    int len = 0;
    if (ms >= 1000.0f) {
        const int scaled = static_cast<int>(ms * 0.1f + 0.5f); // hundredths of s
        len += appendFixed(scaled, 2, false, buf + len);
        len += appendStr(" s", buf + len);
    } else if (ms < 10.0f) {
        const int scaled = static_cast<int>(ms * 10.0f + 0.5f);
        len += appendFixed(scaled, 1, false, buf + len);
        len += appendStr(" ms", buf + len);
    } else {
        len += appendUInt(static_cast<int>(ms + 0.5f), buf + len);
        len += appendStr(" ms", buf + len);
    }
    buf[len] = '\0';
    return len;
}

static int parameterString(_NT_algorithm*, int p, int value, char* buff) {
    switch (p) {
    case kParamVCutoff:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kVCutoffMinHz, kVCutoffMaxHz), buff);
    case kParamVAttack:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kVAttackMinMs, kVAttackMaxMs), buff);
    case kParamVDecay:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kVDecayMinMs, kVDecayMaxMs), buff);
    case kParamVRelease:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kVReleaseMinMs, kVReleaseMaxMs), buff);
    case kParamVLfoRate:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kVLfoRateMinHz, kVLfoRateMaxHz), buff);

    case kParamHCutoff:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kHCutoffMinHz, kHCutoffMaxHz), buff);
    case kParamHE1Attack:
    case kParamHE2Attack:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kHAttackMinMs, kHAttackMaxMs), buff);
    case kParamHE1Decay:
    case kParamHE1Release:
    case kParamHE2Decay:
    case kParamHE2Release:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kHDecRelMinMs, kHDecRelMaxMs), buff);
    case kParamHLfo1Rate:
    case kParamHLfo2Rate:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kHLfoRateMinHz, kHLfoRateMaxHz), buff);
    case kParamHRevDecay: {
        const float sec = logParamToValue(value, kLogParamMax, kHRevDecayMinSec, kHRevDecayMaxSec);
        int len = appendFixed(static_cast<int>(sec * 100.0f + 0.5f), 2, false, buff);
        len += appendStr(" s", buff + len);
        buff[len] = '\0';
        return len;
    }

    case kParamSCutoff:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kSCutoffMinHz, kSCutoffMaxHz), buff);
    case kParamSReso: {
        const int clamped = value < 0 ? 0 : (value > 190 ? 190 : value);
        int len = appendFixed(clamped, 1, false, buff);
        len += appendStr(" dB", buff + len);
        buff[len] = '\0';
        return len;
    }
    case kParamSEnvOct: {
        const int clamped = value < -400 ? -400 : (value > 600 ? 600 : value);
        int len = appendFixed(clamped, 2, true, buff);
        len += appendStr(" oct", buff + len);
        buff[len] = '\0';
        return len;
    }
    case kParamSAttack:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kSAttackMinMs, kSAttackMaxMs), buff);
    case kParamSDecay:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kSDecayMinMs, kSDecayMaxMs), buff);
    case kParamSRelease:
        return formatTimeMs(logParamToValue(value, kLogParamMax, kSReleaseMinMs, kSReleaseMaxMs), buff);
    case kParamSLfoRate:
        return formatFreqHz(logParamToValue(value, kLogParamMax, kSLfoRateMinHz, kSLfoRateMaxHz), buff);

    default:
        return 0;
    }
}

static const _NT_factory kFactory = {
    NT_MULTICHAR('T', 'h', 'r', 'e'),
    "Three",
    "Three-engine monosynth (Vector, Halyard, Strata)",
    0,
    nullptr,
    nullptr,
    nullptr,
    calculateRequirements,
    construct,
    parameterChanged,
    step,
    nullptr,
    midiRealtime,
    midiMessage,
    kNT_tagInstrument,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    parameterString,
};

} // namespace

extern "C" uintptr_t pluginEntry(_NT_selector selector, uint32_t data) {
    switch (selector) {
    case kNT_selector_version:
        return kNT_apiVersionCurrent;
    case kNT_selector_numFactories:
        return 1;
    case kNT_selector_factoryInfo:
        return data == 0 ? reinterpret_cast<uintptr_t>(&kFactory) : 0;
    }
    return 0;
}
