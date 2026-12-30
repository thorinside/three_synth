#pragma once

#include "dsp_common.h"
#include "voice_controller.h"

#include <stdint.h>

namespace three {

struct StrataRoute {
    uint8_t src; // 0=Off, 1=LFO, 2=Env, 3=Rand, 4=Accent, 5=Key, 6=B audio
    uint8_t dst; // 0=Pitch, 1=B tune, 2=Cutoff, 3=Res, 4=Level, 5=Echo
    int8_t depth; // -100..+100
};

struct StrataParams {
    int waveA;        // 0=Saw, 1=Square, 2=Tri, 3=Sine
    int waveB;        // 0=Saw, 1=Square, 2=Tri, 3=Sine
    float tuneBSemis; // -24..+24 st
    float mixAB;      // 0..1 (ga=1-mix, gb=mix)
    float subLevel;   // 0..1
    float cutoffHz;   // 45..15000 Hz
    float resDb;      // 0..19 (Web Audio Q dB)
    float envOct;     // -4..+6 oct
    float noiseLevel; // 0..1
    float drive;      // 0..1
    float attackSec;  // 0.003..2.5 s
    float decaySec;   // 0.02..3.0 s
    float sustain;    // 0..1
    float releaseSec; // 0.012..4.0 s
    float glideSec;   // 0..0.6 s
    int lfoWave;      // 0=Saw, 1=Square, 2=Tri, 3=Sine
    float lfoRateHz;  // 0.05..20 Hz
    float echoTimeMs; // 45..1500 ms (45000/bpm for factory patches)
    float echoMix;    // 0..1
    float echoRegen;  // 0..0.84
    StrataRoute routes[8];

    StrataParams();
};

struct StrataVoiceOutput {
    float dry;       // Post-mod voice signal feeding bus & delay
    float delaySend; // Pre-scaled delay send signal
};

class StrataVoice {
public:
    static const int kMaxRoutes = 8;
    static const int kNumSources = 6;
    static const int kNumDestinations = 6;
    static const int kBTapBufLen = 512;

    StrataVoice();

    void reset(float sampleRate);
    void setSampleRate(float sampleRate);
    void setParams(const StrataParams& params);
    void hardSilence();
    void syncOnActivate(const NoteControl& nc);

    void processSample(const NoteControl& nc, StrataVoiceOutput& out);

    // Post-sum Strata bus + limiter matching Strata-16.html (.68 bus -> soft limiter).
    static float applyOutputLimiter(float sumSignal);

    float envValue() const { return envVal_; }
    float sampleHoldValue() const { return randTarget_; }
    int bTapDelaySamples() const { return bTapDelaySamples_; }

private:
    enum EnvStage {
        kEnvIdle = 0,
        kEnvAttack,
        kEnvDecay,
        kEnvHold,
        kEnvRelease,
        kEnvFastRelease,
    };

    struct CachedRoute {
        uint8_t src;
        uint8_t dst;
        float scaledGain;
    };

    void rebuildRouteCache();

    float sampleRate_;
    StrataParams params_;

    CachedRoute activeRoutes_[kMaxRoutes];
    int activeRouteCount_;
    bool hasAudioRateFilterMod_;

    float phaseA_;
    float phaseB_;
    float phaseSub_;
    float lfoPhase_;

    // B-audio feedback-breaking delay tap (~2.67 ms = round(128 * sr / 48000))
    float bTapBuf_[kBTapBufLen];
    int bTapWritePos_;
    int bTapDelaySamples_;

    // Smoothed parameters
    float smoothTuneBCents_;
    float smoothMix_;
    float smoothSub_;
    float smoothNoise_;
    float smoothCutoff_;
    float smoothResDb_;
    float smoothEnvCents_;
    float smoothPreDrive_;
    float smoothEchoSend_;
    float paramSmoothCoeff_;

    // Pitch & control voltage state
    float currentFreqHz_;
    float heldRefNoteCents_;
    int onsetWindowSamples_;
    int onsetSamplesRemaining_;
    float keyCv_;
    float randTarget_;
    float randSmooth_;
    float accentSmooth_;
    float accentHardSmooth_;
    bool prevGate_;
    bool isLegato_;

    // Envelope state
    EnvStage envStage_;
    float envVal_;
    int attackSamplesRemaining_;

    TptSvf filter_;
    Saturator2x sat_;
    int filterUpdateCounter_;
    Xorshift32 rng_;
};

} // namespace three
