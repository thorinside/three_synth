#pragma once

#include "dsp_common.h"
#include "voice_controller.h"

#include <stdint.h>

namespace three {

struct HalyardRoute {
    // 0=Off, 1..15 match Halyard OUTS:
    // 1=vco1, 2=vco2, 3=sub, 4=noise, 5=ring, 6=lfo1, 7=lfo2, 8=rnd,
    // 9=env1, 10=env2, 11=pitch, 12=gate, 13=acc, 14=mod, 15=vcf
    uint8_t src;
    // 0..14 match Halyard INS:
    // 0=p1, 1=fm1, 2=w1, 3=p2, 4=w2, 5=ra, 6=rb, 7=mix,
    // 8=cut, 9=res, 10=amp, 11=pan, 12=r1, 13=r2, 14=dly
    uint8_t dst;
    int8_t depth; // -100..+100 (squared taper applied: sign(d)*d^2*scale)
};

struct HalyardParams {
    int o1Wave;        // 0=Tri, 1=Saw, 2=Pulse, 3=Sine
    int o1Oct;         // 0=32', 1=16', 2=8', 3=4', 4=2'
    float pw1;         // 0..1
    int o2Wave;        // 0=Tri, 1=Saw, 2=Pulse, 3=Sine
    int o2Oct;         // 0=32', 1=16', 2=8', 3=4', 4=2'
    int o2Semi;        // -12..+12 st
    float o2Fine;      // -50..+50 ct
    float pw2;         // 0..1

    float mixVco1;     // 0..1 (squared gain)
    float mixVco2;     // 0..1
    float mixSub;      // 0..1
    float mixNoise;    // 0..1
    float mixRing;     // 0..1
    float drive;       // 0..1

    int filterMode;    // 0=Low 24, 1=Low 12, 2=Band, 3=High
    float cutoffHz;    // 20..18000 Hz
    float resonance;   // 0..1
    float filterEnv;   // -1..+1
    float keyTrack;    // 0..1

    float e1AttackSec;  // 0.001..5.0 s
    float e1DecaySec;   // 0.01..8.0 s
    float e1Sustain;    // 0..1
    float e1ReleaseSec; // 0.01..8.0 s

    float e2AttackSec;  // 0.001..5.0 s
    float e2DecaySec;   // 0.01..8.0 s
    float e2Sustain;    // 0..1
    float e2ReleaseSec; // 0.01..8.0 s

    int lfo1Wave;       // 0=Sine, 1=Tri, 2=Saw, 3=Square
    float lfo1RateHz;   // 0.03..40 Hz
    int lfo2Wave;       // 0=Sine, 1=Tri, 2=Saw, 3=Square
    float lfo2RateHz;   // 0.03..40 Hz

    float glideSec;     // 0..1.0 s
    bool legato;        // true=legato, false=retrigger on overlap
    float accentAmt;    // 0..1

    float delayTimeMs;  // 10..1500 ms
    float delayFb;      // 0..0.92
    float delayMix;     // 0..1
    float reverbDecay;  // 0.3..9.0 s
    float reverbMix;    // 0..1
    float trim;         // 0.05..4.0

    HalyardRoute routes[8];

    HalyardParams();
};

struct HalyardVoiceOutput {
    float dryL;        // Post-trim stereo left feeding master + reverb
    float dryR;        // Post-trim stereo right feeding master + reverb
    float delaySend;   // Pre-scaled mono delay send signal (monoDry * delayMix)
    float delayModSec; // Delay time modulation in seconds (from 'dly' input)
};

// Exact state-machine port of halyard-synth.html Env class (linear attack, exp decay/release, pin on retrigger).
struct HalyardEnv {
    enum Stage {
        kIdle = 0,
        kAttack,
        kDecay,
        kRelease,
        kFastRelease,
    };

    Stage stage;
    float value;
    float peak;
    float sustainTarget;
    float attackStep;
    int attackSamplesRemaining;
    float decayCoeff;
    float releaseCoeff;

    HalyardEnv();

    void reset();
    void noteOn(float peakVal, float attSec, float decSec, float susNorm, float sr);
    void applyLateAccent(float newPeakVal, float susNorm, float sr);
    void syncHeld(float peakVal, float decSec, float susNorm, float floorVal, float sr);
    void noteOff(float relSec, float sr);
    void fastRelease(float sr);
    float process();
};

class HalyardVoice {
public:
    static const int kMaxRoutes = 8;
    static const int kNumOutputs = 15;
    static const int kNumInputs = 15;

    HalyardVoice();

    void reset(float sampleRate);
    void setSampleRate(float sampleRate);
    void setParams(const HalyardParams& params);
    void hardSilence();
    void syncOnActivate(const NoteControl& nc);

    void processSample(const NoteControl& nc, HalyardVoiceOutput& out);

    // Soft-knee limiter matching halyard-synth.html output waveshaper.
    static float applyOutputLimiter(float x);

    float env1Value() const { return env1_.value; }
    float env2Value() const { return env2_.value; }
    float pitchCents() const { return pitchCents_; }
    float lastRingOut() const { return prevOut_[4]; }
    bool hasRingARoute() const { return hasRaRoute_; }
    bool hasRingBRoute() const { return hasRbRoute_; }

private:
    struct CachedRoute {
        uint8_t src;
        uint8_t dst;
        float scaledGain;
    };

    void rebuildRouteCache();
    static WaveShape mapVcoWave(int w);
    static WaveShape mapLfoWave(int w);

    float sampleRate_;
    HalyardParams params_;

    CachedRoute activeRoutes_[kMaxRoutes];
    int activeRouteCount_;
    bool hasRaRoute_;
    bool hasRbRoute_;
    bool hasAudioRateFilterMod_;

    float phaseVco1_;
    float phaseVco2_;
    float phaseSub_;
    float phaseLfo1_;
    float phaseLfo2_;

    // Smoothed pitch state (cents around C4 = MIDI 60 = 261.6256 Hz)
    float pitchCents_;
    float pitchTargetCents_;
    bool pitchGlideActive_;
    int onsetWindowSamples_;
    int onsetSamplesRemaining_;
    bool noteAccented_;

    float rndValue_;
    float accValue_;
    float gateValue_;
    float modSmooth_;
    bool prevGate_;

    // Smoothed voice parameters
    float smoothPw1_;
    float smoothPw2_;
    float smoothM1_;
    float smoothM2_;
    float smoothMs_;
    float smoothMn_;
    float smoothMr_;
    float smoothDrive_;
    float smoothCutoff_;
    float smoothRes_;
    float smoothFenv_;
    float smoothFkey_;
    float smoothTrim_;
    float smoothDelayMix_;
    float paramSmoothCoeff_;

    HalyardEnv env1_;
    HalyardEnv env2_;

    BiquadFilter noiseShelf_;
    DcBlocker dcBlock14Hz_;
    Saturator2x satPre_;
    TptSvf filter1_;
    TptSvf filter2_;
    Saturator2x satPost_;
    int filterUpdateCounter_;

    float prevOut_[kNumOutputs];
    Xorshift32 rng_;
};

} // namespace three
