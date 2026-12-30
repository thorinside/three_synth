#pragma once

#include "dsp_common.h"
#include "voice_controller.h"

#include <stdint.h>

namespace three {

struct VectorRoute {
    uint8_t src; // 0=Off, 1=LFO, 2=Env, 3=Accent, 4=Random, 5=Key CV
    uint8_t dst; // 0=Pitch, 1=Osc B, 2=Cutoff, 3=VCA, 4=Echo
    int8_t depth; // -100..+100
};

struct VectorParams {
    int waveA;         // 0=Saw, 1=Square, 2=Tri, 3=Sine
    int octA;          // 0=32', 1=16', 2=8', 3=4', 4=2'
    float levelA;      // 0..100
    int waveB;         // 0=Saw, 1=Square, 2=Tri, 3=Sine
    int octB;          // 0=32', 1=16', 2=8', 3=4', 4=2'
    float levelB;      // 0..100
    float fineB;       // -50..+50 ct
    float cutoffHz;    // 42..15000 Hz
    float resonance;   // 0..100 %
    float drive;       // 0..100 %
    float attackMs;    // 2..1200 ms
    float decayMs;     // 15..1800 ms
    float sustainPct;  // 0..100 %
    float releaseMs;   // 12..3000 ms
    float glideMs;     // 0..500 ms
    float lfoRateHz;   // 0.05..18 Hz
    float lfoDepthPct; // 0..100 %
    float echoTimeMs;  // 45..880 ms
    float echoFbPct;   // 0..80 %
    float echoMixPct;  // 0..85 %
    VectorRoute routes[8];

    VectorParams();
};

struct VectorVoiceOutput {
    float dry;       // Pre-sum voice signal (accentAmp output)
    float delaySend; // Pre-scaled delay send signal (accentAmp * sendGain)
};

class VectorVoice {
public:
    static const int kMaxRoutes = 8;
    static const int kNumSources = 5;
    static const int kNumDestinations = 5;

    VectorVoice();

    void reset(float sampleRate);
    void setSampleRate(float sampleRate);
    void setParams(const VectorParams& params);
    void hardSilence();

    // Sync pitch/gate smoothly when switching into this engine while a note is held.
    void syncOnActivate(const NoteControl& nc);

    void processSample(const NoteControl& nc, VectorVoiceOutput& out);

    // Post-sum Vector limiter matching Vector-16.html: sum(.79) -> tanh(1.28*x)*0.9.
    static float applyOutputLimiter(float sumSignal);

    float envValue() const { return envVal_; }
    float sampleHoldValue() const { return randTarget_; }

private:
    enum EnvStage {
        kEnvIdle = 0,
        kEnvAttack,
        kEnvDecay,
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
    VectorParams params_;

    CachedRoute activeRoutes_[kMaxRoutes];
    int activeRouteCount_;

    float phaseA_;
    float phaseB_;
    float lfoPhase_;

    // Smoothed parameters
    float smoothLevelA_;
    float smoothLevelB_;
    float smoothCutoff_;
    float smoothRes_;
    float smoothDrivePush_;
    float smoothDrivePost_;
    float smoothLfoDepth_;
    float smoothEchoMix_;
    float paramSmoothCoeff_;

    // Pitch & control voltage state
    float noteCents_;
    float heldRefNoteCents_;
    int onsetWindowSamples_;
    int onsetSamplesRemaining_;
    float keyCv_;
    float randTarget_;
    float randSmooth_;
    float accentSmooth_;
    float accentAmpSmooth_;
    bool prevGate_;
    bool isSliding_;

    // Envelope state
    EnvStage envStage_;
    float envVal_;
    int attackSamplesRemaining_;

    // Filter & saturator
    TptSvf filter_;
    Saturator2x sat_;
    int filterUpdateCounter_;
    Xorshift32 rng_;
};

} // namespace three
