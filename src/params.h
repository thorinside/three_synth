#pragma once

#include <stdint.h>

namespace three {

enum EngineType {
    kEngineVector = 0,
    kEngineHalyard = 1,
    kEngineStrata = 2,
    kNumEngines = 3,
};

// Fixed, permanent parameter indices (0..165, total 166 < 256).
// Never renumber after release; append new parameters at the end.
enum ParamId {
    // ---- Common block (0..13, 14 params) ----
    kParamEngine = 0,
    kParamOutputL,
    kParamOutputLMode,
    kParamOutputR,
    kParamOutputRMode,
    kParamPitchCv,
    kParamGateCv,
    kParamAccentCv,
    kParamVelModCv,
    kParamMidiChannel,
    kParamZeroVoltNote,
    kParamBendRange,
    kParamAccentThresh,
    kParamVolume,

    // ---- Vector block (14..57, 44 params) ----
    kParamVWaveA,
    kParamVOctA,
    kParamVLevelA,
    kParamVWaveB,
    kParamVOctB,
    kParamVLevelB,
    kParamVFineB,
    kParamVCutoff,
    kParamVReso,
    kParamVDrive,
    kParamVAttack,
    kParamVDecay,
    kParamVSustain,
    kParamVRelease,
    kParamVGlide,
    kParamVLfoRate,
    kParamVLfoDepth,
    kParamVEchoTime,
    kParamVEchoRepeat,
    kParamVEchoMix,
    kParamVR1Src, kParamVR1Dst, kParamVR1Amt,
    kParamVR2Src, kParamVR2Dst, kParamVR2Amt,
    kParamVR3Src, kParamVR3Dst, kParamVR3Amt,
    kParamVR4Src, kParamVR4Dst, kParamVR4Amt,
    kParamVR5Src, kParamVR5Dst, kParamVR5Amt,
    kParamVR6Src, kParamVR6Dst, kParamVR6Amt,
    kParamVR7Src, kParamVR7Dst, kParamVR7Amt,
    kParamVR8Src, kParamVR8Dst, kParamVR8Amt,

    // ---- Halyard block (58..121, 64 params) ----
    kParamHO1Wave,
    kParamHO1Oct,
    kParamHPw1,
    kParamHO2Wave,
    kParamHO2Oct,
    kParamHO2Semi,
    kParamHO2Fine,
    kParamHPw2,
    kParamHM1,
    kParamHM2,
    kParamHMs,
    kParamHMn,
    kParamHMr,
    kParamHDrive,
    kParamHFltMode,
    kParamHCutoff,
    kParamHReso,
    kParamHFltEnv,
    kParamHKeyTrack,
    kParamHE1Attack,
    kParamHE1Decay,
    kParamHE1Sustain,
    kParamHE1Release,
    kParamHE2Attack,
    kParamHE2Decay,
    kParamHE2Sustain,
    kParamHE2Release,
    kParamHLfo1Wave,
    kParamHLfo1Rate,
    kParamHLfo2Wave,
    kParamHLfo2Rate,
    kParamHGlide,
    kParamHLegato,
    kParamHAccent,
    kParamHDelayTime,
    kParamHDelayFb,
    kParamHDelayMix,
    kParamHRevDecay,
    kParamHRevMix,
    kParamHTrim,
    kParamHR1Src, kParamHR1Dst, kParamHR1Amt,
    kParamHR2Src, kParamHR2Dst, kParamHR2Amt,
    kParamHR3Src, kParamHR3Dst, kParamHR3Amt,
    kParamHR4Src, kParamHR4Dst, kParamHR4Amt,
    kParamHR5Src, kParamHR5Dst, kParamHR5Amt,
    kParamHR6Src, kParamHR6Dst, kParamHR6Amt,
    kParamHR7Src, kParamHR7Dst, kParamHR7Amt,
    kParamHR8Src, kParamHR8Dst, kParamHR8Amt,

    // ---- Strata block (122..165, 44 params) ----
    kParamSWaveA,
    kParamSWaveB,
    kParamSTuneB,
    kParamSMixAB,
    kParamSSub,
    kParamSCutoff,
    kParamSReso,
    kParamSEnvOct,
    kParamSNoise,
    kParamSDrive,
    kParamSAttack,
    kParamSDecay,
    kParamSSustain,
    kParamSRelease,
    kParamSGlide,
    kParamSLfoWave,
    kParamSLfoRate,
    kParamSEchoTime,
    kParamSEchoMix,
    kParamSEchoRegen,
    kParamSR1Src, kParamSR1Dst, kParamSR1Amt,
    kParamSR2Src, kParamSR2Dst, kParamSR2Amt,
    kParamSR3Src, kParamSR3Dst, kParamSR3Amt,
    kParamSR4Src, kParamSR4Dst, kParamSR4Amt,
    kParamSR5Src, kParamSR5Dst, kParamSR5Amt,
    kParamSR6Src, kParamSR6Dst, kParamSR6Amt,
    kParamSR7Src, kParamSR7Dst, kParamSR7Amt,
    kParamSR8Src, kParamSR8Dst, kParamSR8Amt,

    kNumParams
};

static_assert(kNumParams == 166, "Unexpected parameter count");
static_assert(kNumParams <= 256, "Parameter count exceeds uint8_t page index limit");

// Logarithmic parameter bounds (raw 0..1000) shared by plugin & preset generator.
static const int kLogParamMax = 1000;

// Vector log ranges
static const float kVCutoffMinHz = 42.0f;
static const float kVCutoffMaxHz = 15000.0f;
static const float kVAttackMinMs = 2.0f;
static const float kVAttackMaxMs = 1200.0f;
static const float kVDecayMinMs = 15.0f;
static const float kVDecayMaxMs = 1800.0f;
static const float kVReleaseMinMs = 12.0f;
static const float kVReleaseMaxMs = 3000.0f;
static const float kVLfoRateMinHz = 0.05f;
static const float kVLfoRateMaxHz = 18.0f;

// Halyard log ranges
static const float kHCutoffMinHz = 20.0f;
static const float kHCutoffMaxHz = 18000.0f;
static const float kHAttackMinMs = 1.0f;
static const float kHAttackMaxMs = 5000.0f;
static const float kHDecRelMinMs = 10.0f;
static const float kHDecRelMaxMs = 8000.0f;
static const float kHLfoRateMinHz = 0.03f;
static const float kHLfoRateMaxHz = 40.0f;
static const float kHRevDecayMinSec = 0.3f;
static const float kHRevDecayMaxSec = 9.0f;

// Strata log ranges
static const float kSCutoffMinHz = 45.0f;
static const float kSCutoffMaxHz = 15000.0f;
static const float kSAttackMinMs = 3.0f;
static const float kSAttackMaxMs = 2500.0f;
static const float kSDecayMinMs = 20.0f;
static const float kSDecayMaxMs = 3000.0f;
static const float kSReleaseMinMs = 12.0f;
static const float kSReleaseMaxMs = 4000.0f;
static const float kSLfoRateMinHz = 0.05f;
static const float kSLfoRateMaxHz = 20.0f;

} // namespace three
