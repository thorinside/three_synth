#include "halyard_voice.h"

#include <math.h>

namespace three {

// Exact INS scales from halyard-synth.html:
// p1, fm1, w1, p2, w2, ra, rb, mix, cut, res, amp, pan, r1, r2, dly
static const float kHalyardInScales[HalyardVoice::kNumInputs] = {
    4800.0f, // 0: p1 (VCO1 + Sub pitch cents)
    2093.0f, // 1: fm1 (VCO1 linear FM in Hz)
    0.9f,    // 2: w1 (VCO1 pulse width)
    4800.0f, // 3: p2 (VCO2 pitch cents)
    0.9f,    // 4: w2 (VCO2 pulse width)
    1.0f,    // 5: ra (Ring A)
    1.0f,    // 6: rb (Ring B)
    0.7f,    // 7: mix (Mixer injection)
    4800.0f, // 8: cut (Filter cutoff cents)
    20.0f,   // 9: res (Filter resonance Q/dB)
    1.0f,    // 10: amp (Post-VCA amp mod)
    1.0f,    // 11: pan (Stereo pan mod)
    4800.0f, // 12: r1 (LFO 1 rate cents)
    4800.0f, // 13: r2 (LFO 2 rate cents)
    0.05f,   // 14: dly (Delay time seconds)
};

static const float kHalyardRefC4Hz = 261.625565f;
static const float kHalyardOnsetWindowSec = 0.003f;

HalyardParams::HalyardParams()
    : o1Wave(1),
      o1Oct(2),
      pw1(0.5f),
      o2Wave(1),
      o2Oct(2),
      o2Semi(0),
      o2Fine(6.0f),
      pw2(0.5f),
      mixVco1(0.8f),
      mixVco2(0.0f),
      mixSub(0.0f),
      mixNoise(0.0f),
      mixRing(0.0f),
      drive(0.2f),
      filterMode(0),
      cutoffHz(2400.0f),
      resonance(0.15f),
      filterEnv(0.25f),
      keyTrack(0.3f),
      e1AttackSec(0.003f),
      e1DecaySec(0.35f),
      e1Sustain(0.2f),
      e1ReleaseSec(0.25f),
      e2AttackSec(0.003f),
      e2DecaySec(0.4f),
      e2Sustain(0.7f),
      e2ReleaseSec(0.2f),
      lfo1Wave(0),
      lfo1RateHz(5.0f),
      lfo2Wave(1),
      lfo2RateHz(0.2f),
      glideSec(0.0f),
      legato(true),
      accentAmt(0.5f),
      delayTimeMs(375.0f),
      delayFb(0.35f),
      delayMix(0.0f),
      reverbDecay(1.8f),
      reverbMix(0.08f),
      trim(1.0f) {
    for (int i = 0; i < 8; ++i) {
        routes[i].src = 0;
        routes[i].dst = 0;
        routes[i].depth = 0;
    }
}

HalyardEnv::HalyardEnv()
    : stage(kIdle),
      value(0.0f),
      peak(1.0f),
      sustainTarget(0.0f),
      attackStep(0.01f),
      attackSamplesRemaining(0),
      decayCoeff(0.001f),
      releaseCoeff(0.001f) {}

void HalyardEnv::reset() {
    stage = kIdle;
    value = 0.0f;
    peak = 1.0f;
    sustainTarget = 0.0f;
    attackStep = 0.01f;
    attackSamplesRemaining = 0;
    decayCoeff = 0.001f;
    releaseCoeff = 0.001f;
}

void HalyardEnv::noteOn(float peakVal, float attSec, float decSec, float susNorm, float sr) {
    // Pin at current continuous value for click-free retriggering
    peak = clampf(peakVal, 0.0f, 1.0f);
    sustainTarget = clampf(susNorm, 0.0f, 1.0f) * peak;
    const float attSamples = clampf(attSec, 0.001f, 5.0f) * sr;
    const float safeSamples = (attSamples > 1.0f) ? attSamples : 1.0f;
    attackStep = (peak - value) / safeSamples;
    attackSamplesRemaining = static_cast<int>(safeSamples + 0.5f);
    decayCoeff = tauToCoeff(clampf(decSec, 0.01f, 8.0f) / 3.0f, sr);
    stage = kAttack;
}

void HalyardEnv::applyLateAccent(float newPeakVal, float susNorm, float sr) {
    if (stage != kAttack && stage != kDecay)
        return;
    const float clampedPeak = clampf(newPeakVal, 0.0f, 1.0f);
    if (clampedPeak <= peak + 1.0e-6f)
        return;
    peak = clampedPeak;
    sustainTarget = clampf(susNorm, 0.0f, 1.0f) * peak;
    if (value >= peak - 1.0e-6f) {
        value = peak;
        attackSamplesRemaining = 0;
        stage = kDecay;
        return;
    }
    // Ramp smoothly to the full accented peak over the remaining attack duration,
    // floored at 1 ms so late accents arriving near attack end or in decay never click.
    const float minRampSamples = (0.001f * sr > 1.0f) ? (0.001f * sr) : 1.0f;
    const float remaining = (stage == kAttack && attackSamplesRemaining > 0)
        ? static_cast<float>(attackSamplesRemaining)
        : 0.0f;
    const float rampSamples = (remaining > minRampSamples) ? remaining : minRampSamples;
    attackStep = (peak - value) / rampSamples;
    attackSamplesRemaining = static_cast<int>(rampSamples + 0.5f);
    stage = kAttack;
}

void HalyardEnv::syncHeld(float peakVal, float decSec, float susNorm, float floorVal, float sr) {
    peak = clampf(peakVal, 0.0f, 1.0f);
    sustainTarget = clampf(susNorm, 0.0f, 1.0f) * peak;
    value = clampf(sustainTarget, floorVal, 1.0f);
    attackSamplesRemaining = 0;
    decayCoeff = tauToCoeff(clampf(decSec, 0.01f, 8.0f) / 3.0f, sr);
    stage = kDecay;
}

void HalyardEnv::noteOff(float relSec, float sr) {
    if (stage == kIdle || stage == kRelease || stage == kFastRelease)
        return;
    attackSamplesRemaining = 0;
    releaseCoeff = tauToCoeff(clampf(relSec, 0.01f, 8.0f) / 3.0f, sr);
    stage = kRelease;
}

void HalyardEnv::fastRelease(float sr) {
    attackSamplesRemaining = 0;
    releaseCoeff = tauToCoeff(0.005f, sr);
    stage = kFastRelease;
}

float HalyardEnv::process() {
    switch (stage) {
    case kAttack:
        value += attackStep;
        if (attackSamplesRemaining > 0)
            --attackSamplesRemaining;
        if ((attackStep >= 0.0f && value >= peak)
            || (attackStep < 0.0f && value <= peak)) {
            value = peak;
            attackSamplesRemaining = 0;
            stage = kDecay;
        }
        break;
    case kDecay:
        value += decayCoeff * (sustainTarget - value);
        break;
    case kRelease:
    case kFastRelease:
        value += releaseCoeff * (0.0f - value);
        if (value < 1.0e-5f) {
            value = 0.0f;
            stage = kIdle;
        }
        break;
    case kIdle:
    default:
        value = 0.0f;
        break;
    }
    value = flushDenormal(value);
    return value;
}

HalyardVoice::HalyardVoice()
    : sampleRate_(48000.0f),
      activeRoutes_(),
      activeRouteCount_(0),
      hasRaRoute_(false),
      hasRbRoute_(false),
      hasAudioRateFilterMod_(false),
      phaseVco1_(0.0f),
      phaseVco2_(0.0f),
      phaseSub_(0.0f),
      phaseLfo1_(0.0f),
      phaseLfo2_(0.0f),
      pitchCents_(-1200.0f),
      pitchTargetCents_(-1200.0f),
      pitchGlideActive_(false),
      onsetWindowSamples_(144),
      onsetSamplesRemaining_(0),
      noteAccented_(false),
      rndValue_(0.0f),
      accValue_(0.0f),
      gateValue_(0.0f),
      modSmooth_(0.0f),
      prevGate_(false),
      smoothPw1_(0.5f),
      smoothPw2_(0.5f),
      smoothM1_(0.64f),
      smoothM2_(0.0f),
      smoothMs_(0.0f),
      smoothMn_(0.0f),
      smoothMr_(0.0f),
      smoothDrive_(0.2f),
      smoothCutoff_(2400.0f),
      smoothRes_(0.15f),
      smoothFenv_(0.25f),
      smoothFkey_(0.3f),
      smoothTrim_(1.0f),
      smoothDelayMix_(0.0f),
      paramSmoothCoeff_(0.002f),
      filterUpdateCounter_(0),
      rng_(0x48414C59u) {
    for (int i = 0; i < kNumOutputs; ++i)
        prevOut_[i] = 0.0f;
    reset(48000.0f);
}

void HalyardVoice::reset(float sampleRate) {
    setSampleRate(sampleRate);
    phaseVco1_ = 0.0f;
    phaseVco2_ = 0.0f;
    phaseSub_ = 0.0f;
    phaseLfo1_ = 0.0f;
    phaseLfo2_ = 0.0f;
    pitchCents_ = -1200.0f;
    pitchTargetCents_ = -1200.0f;
    pitchGlideActive_ = false;
    onsetSamplesRemaining_ = 0;
    noteAccented_ = false;
    rndValue_ = 0.0f;
    accValue_ = 0.0f;
    gateValue_ = 0.0f;
    modSmooth_ = 0.0f;
    prevGate_ = false;
    env1_.reset();
    env2_.reset();
    noiseShelf_.reset();
    dcBlock14Hz_.reset();
    satPre_.reset();
    filter1_.reset();
    filter2_.reset();
    satPost_.reset();
    filterUpdateCounter_ = 0;
    for (int i = 0; i < kNumOutputs; ++i)
        prevOut_[i] = 0.0f;
    rng_.seed(0x48414C59u);
    rebuildRouteCache();

    smoothPw1_ = params_.pw1;
    smoothPw2_ = params_.pw2;
    smoothM1_ = params_.mixVco1 * params_.mixVco1;
    smoothM2_ = params_.mixVco2 * params_.mixVco2;
    smoothMs_ = params_.mixSub * params_.mixSub;
    smoothMn_ = params_.mixNoise * params_.mixNoise;
    smoothMr_ = params_.mixRing * params_.mixRing;
    smoothDrive_ = params_.drive;
    smoothCutoff_ = params_.cutoffHz;
    smoothRes_ = params_.resonance;
    smoothFenv_ = params_.filterEnv;
    smoothFkey_ = params_.keyTrack;
    smoothTrim_ = params_.trim;
    smoothDelayMix_ = clampf(params_.delayMix, 0.0f, 1.0f);
}

void HalyardVoice::setSampleRate(float sampleRate) {
    sampleRate_ = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    paramSmoothCoeff_ = tauToCoeff(0.012f, sampleRate_);
    onsetWindowSamples_ = static_cast<int>(kHalyardOnsetWindowSec * sampleRate_ + 0.5f);
    if (onsetWindowSamples_ < 1)
        onsetWindowSamples_ = 1;
    if (onsetSamplesRemaining_ > onsetWindowSamples_)
        onsetSamplesRemaining_ = onsetWindowSamples_;
    noiseShelf_.setHighShelf(1800.0f, -7.0f, sampleRate_);
    dcBlock14Hz_.setCutoff(14.0f, sampleRate_);
    filterUpdateCounter_ = 0;
}

void HalyardVoice::setParams(const HalyardParams& params) {
    params_ = params;
    rebuildRouteCache();
}

void HalyardVoice::hardSilence() {
    env1_.fastRelease(sampleRate_);
    env2_.fastRelease(sampleRate_);
    gateValue_ = 0.0f;
    prevGate_ = false;
    onsetSamplesRemaining_ = 0;
    noteAccented_ = false;
}

void HalyardVoice::syncOnActivate(const NoteControl& nc) {
    dcBlock14Hz_.reset();
    satPre_.reset();
    filter1_.reset();
    filter2_.reset();
    satPost_.reset();
    for (int i = 0; i < kNumOutputs; ++i)
        prevOut_[i] = 0.0f;
    smoothPw1_ = clampf(params_.pw1, 0.0f, 1.0f);
    smoothPw2_ = clampf(params_.pw2, 0.0f, 1.0f);
    const float m1 = clampf(params_.mixVco1, 0.0f, 1.0f);
    const float m2 = clampf(params_.mixVco2, 0.0f, 1.0f);
    const float ms = clampf(params_.mixSub, 0.0f, 1.0f);
    const float mn = clampf(params_.mixNoise, 0.0f, 1.0f);
    const float mr = clampf(params_.mixRing, 0.0f, 1.0f);
    smoothM1_ = m1 * m1;
    smoothM2_ = m2 * m2;
    smoothMs_ = ms * ms;
    smoothMn_ = mn * mn;
    smoothMr_ = mr * mr;
    smoothDrive_ = clampf(params_.drive, 0.0f, 1.0f);
    smoothCutoff_ = clampf(params_.cutoffHz, 20.0f, 18000.0f);
    smoothRes_ = clampf(params_.resonance, 0.0f, 1.0f);
    smoothFenv_ = clampf(params_.filterEnv, -1.0f, 1.0f);
    smoothFkey_ = clampf(params_.keyTrack, 0.0f, 1.0f);
    smoothTrim_ = clampf(params_.trim, 0.05f, 4.0f);
    smoothDelayMix_ = clampf(params_.delayMix, 0.0f, 1.0f);
    pitchCents_ = (nc.midiPitch - 60.0f) * 100.0f;
    pitchTargetCents_ = pitchCents_;
    pitchGlideActive_ = false;
    onsetSamplesRemaining_ = 0;
    noteAccented_ = nc.accentFlag;
    accValue_ = clampf(nc.accent, 0.0f, 1.0f);
    modSmooth_ = nc.modCv;
    gateValue_ = nc.gate ? 1.0f : 0.0f;
    prevGate_ = nc.gate;
    filterUpdateCounter_ = 0;
    if (nc.gate) {
        const float accHit = nc.accentFlag ? 1.0f : 0.0f;
        const float accAmt = clampf(params_.accentAmt, 0.0f, 1.0f);
        const float e1Peak = 1.0f - 0.40f * accAmt * (1.0f - accHit);
        const float e2Peak = 1.0f - 0.45f * accAmt * (1.0f - accHit);
        env1_.syncHeld(e1Peak, params_.e1DecaySec, params_.e1Sustain, 0.0f, sampleRate_);
        env2_.syncHeld(e2Peak, params_.e2DecaySec, params_.e2Sustain, 0.2f, sampleRate_);
    } else {
        env1_.reset();
        env2_.reset();
    }
}

WaveShape HalyardVoice::mapVcoWave(int w) {
    switch (w & 3) {
    case 0: return kWaveTri;
    case 1: return kWaveSaw;
    case 2: return kWavePulse;
    case 3:
    default: return kWaveSine;
    }
}

WaveShape HalyardVoice::mapLfoWave(int w) {
    switch (w & 3) {
    case 0: return kWaveSine;
    case 1: return kWaveTri;
    case 2: return kWaveSaw;
    case 3:
    default: return kWavePulse;
    }
}

void HalyardVoice::rebuildRouteCache() {
    activeRouteCount_ = 0;
    hasRaRoute_ = false;
    hasRbRoute_ = false;
    hasAudioRateFilterMod_ = false;

    for (int i = 0; i < kMaxRoutes; ++i) {
        const uint8_t src = params_.routes[i].src;
        const uint8_t dst = params_.routes[i].dst;
        const int depth = params_.routes[i].depth;
        if (src >= 1 && src <= kNumOutputs && dst < kNumInputs) {
            if (dst == 5)
                hasRaRoute_ = true;
            if (dst == 6)
                hasRbRoute_ = true;
            if (depth != 0) {
                CachedRoute& r = activeRoutes_[activeRouteCount_++];
                r.src = static_cast<uint8_t>(src - 1);
                r.dst = dst;
                const float d = clampf(static_cast<float>(depth) * 0.01f, -1.0f, 1.0f);
                // Exact halyard-synth.html squared taper: sign(d) * d^2 * INS[dst].scale
                r.scaledGain = copysignf(d * d, d) * kHalyardInScales[dst];
                // Audio sources: 0..4 (vco1, vco2, sub, noise, ring) and 14 (vcf)
                const bool isAudio = (r.src <= 4 || r.src == 14);
                if (isAudio && (dst == 8 || dst == 9))
                    hasAudioRateFilterMod_ = true;
            }
        }
    }
}

void HalyardVoice::processSample(const NoteControl& nc, HalyardVoiceOutput& out) {
    // 1. Parameter smoothing (~12 ms tau matching halyard-synth.html)
    const float tPw1 = clampf(params_.pw1, 0.0f, 1.0f);
    const float tPw2 = clampf(params_.pw2, 0.0f, 1.0f);
    const float m1 = clampf(params_.mixVco1, 0.0f, 1.0f);
    const float m2 = clampf(params_.mixVco2, 0.0f, 1.0f);
    const float ms = clampf(params_.mixSub, 0.0f, 1.0f);
    const float mn = clampf(params_.mixNoise, 0.0f, 1.0f);
    const float mr = clampf(params_.mixRing, 0.0f, 1.0f);
    const float tDrive = clampf(params_.drive, 0.0f, 1.0f);
    const float tCut = clampf(params_.cutoffHz, 20.0f, 18000.0f);
    const float tRes = clampf(params_.resonance, 0.0f, 1.0f);
    const float tFenv = clampf(params_.filterEnv, -1.0f, 1.0f);
    const float tFkey = clampf(params_.keyTrack, 0.0f, 1.0f);
    const float tTrim = clampf(params_.trim, 0.05f, 4.0f);
    const float tDelayMix = clampf(params_.delayMix, 0.0f, 1.0f);

    smoothPw1_ += paramSmoothCoeff_ * (tPw1 - smoothPw1_);
    smoothPw2_ += paramSmoothCoeff_ * (tPw2 - smoothPw2_);
    smoothM1_ += paramSmoothCoeff_ * (m1 * m1 - smoothM1_);
    smoothM2_ += paramSmoothCoeff_ * (m2 * m2 - smoothM2_);
    smoothMs_ += paramSmoothCoeff_ * (ms * ms - smoothMs_);
    smoothMn_ += paramSmoothCoeff_ * (mn * mn - smoothMn_);
    smoothMr_ += paramSmoothCoeff_ * (mr * mr - smoothMr_);
    smoothDrive_ += paramSmoothCoeff_ * (tDrive - smoothDrive_);
    smoothCutoff_ += paramSmoothCoeff_ * (tCut - smoothCutoff_);
    smoothRes_ += paramSmoothCoeff_ * (tRes - smoothRes_);
    smoothFenv_ += paramSmoothCoeff_ * (tFenv - smoothFenv_);
    smoothFkey_ += paramSmoothCoeff_ * (tFkey - smoothFkey_);
    smoothTrim_ += paramSmoothCoeff_ * (tTrim - smoothTrim_);
    smoothDelayMix_ += paramSmoothCoeff_ * (tDelayMix - smoothDelayMix_);

    // 2. Pitch glide & note triggers
    const float newTargetCents = (nc.midiPitch - 60.0f) * 100.0f;
    const float glideSec = clampf(params_.glideSec, 0.0f, 1.0f);

    if (nc.retrigger) {
        rndValue_ = rng_.nextBipolar();
        accValue_ = clampf(nc.accent, 0.0f, 1.0f);
        gateValue_ = 1.0f;
        noteAccented_ = nc.accentFlag;
        onsetSamplesRemaining_ = onsetWindowSamples_;

        const float accHit = nc.accentFlag ? 1.0f : 0.0f;
        const float accAmt = clampf(params_.accentAmt, 0.0f, 1.0f);
        const float e1Peak = 1.0f - 0.40f * accAmt * (1.0f - accHit);
        const float e2Peak = 1.0f - 0.45f * accAmt * (1.0f - accHit);
        env1_.noteOn(e1Peak, params_.e1AttackSec, params_.e1DecaySec, params_.e1Sustain, sampleRate_);
        env2_.noteOn(e2Peak, params_.e2AttackSec, params_.e2DecaySec, params_.e2Sustain, sampleRate_);

        // In Halyard: if legato mode is ON, non-overlapping notes snap pitch (and track
        // late/settling Pitch CV directly through the brief onset window);
        // if legato mode is OFF, every note glides.
        pitchTargetCents_ = newTargetCents;
        if (params_.legato || glideSec <= 0.0005f) {
            pitchCents_ = pitchTargetCents_;
            pitchGlideActive_ = false;
        } else {
            pitchGlideActive_ = true;
        }
    } else if (nc.gate) {
        gateValue_ = 1.0f;
        pitchTargetCents_ = newTargetCents;
        bool inOnsetWindow = false;
        if (nc.legatoChange) {
            onsetSamplesRemaining_ = 0;
        } else if (onsetSamplesRemaining_ > 0) {
            --onsetSamplesRemaining_;
            inOnsetWindow = true;
        }

        if (inOnsetWindow && !noteAccented_ && nc.accentFlag) {
            noteAccented_ = true;
            env1_.applyLateAccent(1.0f, params_.e1Sustain, sampleRate_);
            env2_.applyLateAccent(1.0f, params_.e2Sustain, sampleRate_);
        }

        if (glideSec <= 0.0005f) {
            pitchCents_ = pitchTargetCents_;
            pitchGlideActive_ = false;
        } else if (nc.legatoChange) {
            pitchGlideActive_ = true;
        } else if (inOnsetWindow && params_.legato) {
            pitchCents_ = pitchTargetCents_;
            pitchGlideActive_ = false;
        } else if (fabsf(pitchTargetCents_ - pitchCents_) > 1.0e-3f) {
            pitchGlideActive_ = true;
        }
    } else if (prevGate_) {
        onsetSamplesRemaining_ = 0;
        noteAccented_ = false;
        gateValue_ = 0.0f;
        env1_.noteOff(params_.e1ReleaseSec, sampleRate_);
        env2_.noteOff(params_.e2ReleaseSec, sampleRate_);
    }
    prevGate_ = nc.gate || nc.retrigger;

    if (pitchGlideActive_) {
        if (glideSec <= 0.0005f) {
            pitchCents_ = pitchTargetCents_;
            pitchGlideActive_ = false;
        } else {
            pitchCents_ += tauToCoeff(glideSec / 3.0f, sampleRate_)
                * (pitchTargetCents_ - pitchCents_);
            if (fabsf(pitchTargetCents_ - pitchCents_) < 1.0e-3f) {
                pitchCents_ = pitchTargetCents_;
                pitchGlideActive_ = false;
            }
        }
    }

    // Smooth continuous Accent and Vel/Mod lanes
    accValue_ += tauToCoeff(0.003f, sampleRate_) * (clampf(nc.accent, 0.0f, 1.0f) - accValue_);
    modSmooth_ += tauToCoeff(0.002f, sampleRate_) * (nc.modCv - modSmooth_);

    // 3. Evaluate envelopes, noise, and control sources
    const float env1Val = env1_.process();
    const float env2Val = env2_.process();
    const float noiseOut = noiseShelf_.process(rng_.nextBipolar());

    // Build current-sample source array starting from prevOut_ for audio feedback edges
    float src[kNumOutputs];
    for (int i = 0; i < kNumOutputs; ++i)
        src[i] = prevOut_[i];

    src[3] = noiseOut;
    src[7] = rndValue_;
    src[8] = env1Val;
    src[9] = env2Val;
    src[10] = pitchCents_ * (1.0f / 4800.0f);
    src[11] = gateValue_;
    src[12] = accValue_;
    src[13] = modSmooth_;

    // 4. LFO 1 & LFO 2 with modulatable rates (r1=12, r2=13)
    float r1Mod = 0.0f;
    for (int i = 0; i < activeRouteCount_; ++i) {
        if (activeRoutes_[i].dst == 12)
            r1Mod += src[activeRoutes_[i].src] * activeRoutes_[i].scaledGain;
    }
    const float lfo1Hz = clampf(params_.lfo1RateHz, 0.03f, 40.0f) * centsToRatio(r1Mod);
    const float lfo1Inc = clampf(lfo1Hz / sampleRate_, 0.0f, 0.49f);
    const float lfo1Out = renderWave(mapLfoWave(params_.lfo1Wave), phaseLfo1_, lfo1Inc, 0.5f);
    phaseLfo1_ += lfo1Inc;
    if (phaseLfo1_ >= 1.0f)
        phaseLfo1_ -= 1.0f;
    src[5] = lfo1Out;

    float r2Mod = 0.0f;
    for (int i = 0; i < activeRouteCount_; ++i) {
        if (activeRoutes_[i].dst == 13)
            r2Mod += src[activeRoutes_[i].src] * activeRoutes_[i].scaledGain;
    }
    const float lfo2Hz = clampf(params_.lfo2RateHz, 0.03f, 40.0f) * centsToRatio(r2Mod);
    const float lfo2Inc = clampf(lfo2Hz / sampleRate_, 0.0f, 0.49f);
    const float lfo2Out = renderWave(mapLfoWave(params_.lfo2Wave), phaseLfo2_, lfo2Inc, 0.5f);
    phaseLfo2_ += lfo2Inc;
    if (phaseLfo2_ >= 1.0f)
        phaseLfo2_ -= 1.0f;
    src[6] = lfo2Out;

    // 5. Evaluate oscillator modulation inputs (p1=0, fm1=1, w1=2, p2=3, w2=4)
    float p1Mod = 0.0f;
    float fm1Mod = 0.0f;
    float w1Mod = 0.0f;
    float p2Mod = 0.0f;
    float w2Mod = 0.0f;
    for (int i = 0; i < activeRouteCount_; ++i) {
        const CachedRoute& r = activeRoutes_[i];
        const float v = src[r.src] * r.scaledGain;
        switch (r.dst) {
        case 0: p1Mod += v; break;
        case 1: fm1Mod += v; break;
        case 2: w1Mod += v; break;
        case 3: p2Mod += v; break;
        case 4: w2Mod += v; break;
        default: break;
        }
    }

    // 6. Render VCO 1, VCO 2, and Sub (keeping exponential cents and linear Hz FM separate!)
    const float maxHz = 0.49f * sampleRate_;
    const float o1Detune = static_cast<float>(params_.o1Oct - 2) * 1200.0f;
    const float vco1BaseHz = clampf(
        kHalyardRefC4Hz * centsToRatio(pitchCents_ + o1Detune + p1Mod),
        0.0f, maxHz);
    // Linear FM adds directly in Hz (through-zero: negative frequencies run phase backwards
    // to preserve average V/Oct pitch), with a safety limit at +-0.49 * sampleRate.
    const float vco1Hz = clampf(vco1BaseHz + fm1Mod, -maxHz, maxHz);
    const float dt1 = vco1Hz / sampleRate_;
    const float duty1 = clampf(0.5f + 0.9f * (smoothPw1_ - 0.5f) + 0.5f * w1Mod, 0.05f, 0.95f);
    const WaveShape w1Shape = mapVcoWave(params_.o1Wave);
    float vco1Out = renderWave(w1Shape, phaseVco1_, dt1, duty1);
    if (w1Shape == kWavePulse)
        vco1Out *= 0.8f; // matches halyard-synth.html pulse.gain = 0.8
    phaseVco1_ += dt1;
    if (phaseVco1_ >= 1.0f) {
        phaseVco1_ -= 1.0f;
    } else if (phaseVco1_ < 0.0f) {
        phaseVco1_ += 1.0f;
        if (phaseVco1_ >= 1.0f)
            phaseVco1_ = 0.0f;
    }

    const float o2Detune = static_cast<float>(params_.o2Oct - 2) * 1200.0f
        + static_cast<float>(params_.o2Semi) * 100.0f
        + params_.o2Fine;
    const float vco2Hz = clampf(
        kHalyardRefC4Hz * centsToRatio(pitchCents_ + o2Detune + p2Mod),
        0.0f, 0.49f * sampleRate_);
    const float dt2 = vco2Hz / sampleRate_;
    const float duty2 = clampf(0.5f + 0.9f * (smoothPw2_ - 0.5f) + 0.5f * w2Mod, 0.05f, 0.95f);
    const WaveShape w2Shape = mapVcoWave(params_.o2Wave);
    float vco2Out = renderWave(w2Shape, phaseVco2_, dt2, duty2);
    if (w2Shape == kWavePulse)
        vco2Out *= 0.8f;
    phaseVco2_ += dt2;
    if (phaseVco2_ >= 1.0f)
        phaseVco2_ -= 1.0f;

    // Square sub follows VCO1 octave - 1 and VCO1 pitch input p1 (not linear fm1)
    const float subDetune = static_cast<float>(params_.o1Oct - 3) * 1200.0f;
    const float subHz = clampf(
        kHalyardRefC4Hz * centsToRatio(pitchCents_ + subDetune + p1Mod),
        0.0f, 0.49f * sampleRate_);
    const float dtSub = subHz / sampleRate_;
    const float subOut = renderWave(kWavePulse, phaseSub_, dtSub, 0.5f) * 0.8f;
    phaseSub_ += dtSub;
    if (phaseSub_ >= 1.0f)
        phaseSub_ -= 1.0f;

    src[0] = vco1Out;
    src[1] = vco2Out;
    src[2] = subOut;

    // 7. Ring modulator with exact ra/rb normalization quirk
    float raMod = 0.0f;
    float rbMod = 0.0f;
    for (int i = 0; i < activeRouteCount_; ++i) {
        const CachedRoute& r = activeRoutes_[i];
        if (r.dst == 5)
            raMod += src[r.src] * r.scaledGain;
        else if (r.dst == 6)
            rbMod += src[r.src] * r.scaledGain;
    }
    const float ringA = hasRaRoute_ ? raMod : vco1Out;
    const float ringB = hasRbRoute_ ? rbMod : vco2Out;
    const float ringOut = clampf(ringA * ringB, -4.0f, 4.0f);
    src[4] = ringOut;

    // 8. Remaining destinations: mix(7), cut(8), res(9), amp(10), pan(11), dly(14)
    float mixMod = 0.0f;
    float cutMod = 0.0f;
    float resMod = 0.0f;
    float ampMod = 0.0f;
    float panMod = 0.0f;
    float dlyMod = 0.0f;
    for (int i = 0; i < activeRouteCount_; ++i) {
        const CachedRoute& r = activeRoutes_[i];
        const float v = src[r.src] * r.scaledGain;
        switch (r.dst) {
        case 7: mixMod += v; break;
        case 8: cutMod += v; break;
        case 9: resMod += v; break;
        case 10: ampMod += v; break;
        case 11: panMod += v; break;
        case 14: dlyMod += v; break;
        default: break;
        }
    }

    // 9. Mixer bus -> 14 Hz DC block -> pre-filter drive + 2x tanh(3x) -> comp
    const float mixerSum = 0.5f * (vco1Out * smoothM1_
                                   + vco2Out * smoothM2_
                                   + subOut * smoothMs_
                                   + noiseOut * smoothMn_
                                   + ringOut * smoothMr_
                                   + mixMod);
    const float dcClean = dcBlock14Hz_.process(mixerSum);
    const float preDriveGain = (1.0f + smoothDrive_ * smoothDrive_ * 14.0f) * (1.0f / 3.0f);
    const float compGain = (1.0f / (1.0f + smoothDrive_ * 1.1f)) * (1.0f - 0.4f * smoothRes_);
    const float preFiltered = satPre_.process(dcClean * preDriveGain, 3.0f) * compGain;

    // 10. Stable 4-mode TPT SVF pair (Low 24, Low 12, Band, High)
    const int mode = params_.filterMode & 3;
    if (hasAudioRateFilterMod_ || filterUpdateCounter_ <= 0) {
        const float totalCutCents = env1Val * (smoothFenv_ * 7200.0f)
            + pitchCents_ * smoothFkey_
            + cutMod;
        const float modCutoff = clampf(
            smoothCutoff_ * centsToRatio(totalCutCents), 18.0f, 0.45f * sampleRate_);

        if (mode == 0) {
            const float q1Db = -5.0f + smoothRes_ * 6.0f;
            const float q1Lin = clampf(powf(10.0f, q1Db * 0.05f), 0.5f, 4.0f);
            const float q2Db = 2.0f + smoothRes_ * 24.0f + resMod;
            const float q2Lin = clampf(powf(10.0f, q2Db * 0.05f), 0.5f, 20.0f);
            filter1_.setParams(modCutoff, q1Lin, sampleRate_);
            filter2_.setParams(modCutoff, q2Lin, sampleRate_);
        } else if (mode == 2) {
            const float qBp = clampf(0.6f + smoothRes_ * 14.0f + resMod, 0.5f, 22.0f);
            filter2_.setParams(modCutoff, qBp, sampleRate_);
        } else {
            const float qDb = -3.0f + smoothRes_ * 24.0f + resMod;
            const float qLin = clampf(powf(10.0f, qDb * 0.05f), 0.5f, 20.0f);
            filter2_.setParams(modCutoff, qLin, sampleRate_);
        }
        filterUpdateCounter_ = 4;
    }
    --filterUpdateCounter_;

    float filtered = 0.0f;
    if (mode == 0) {
        const float stage1 = filter1_.processLowpass(preFiltered);
        filtered = filter2_.processLowpass(stage1);
    } else {
        float lp, bp, hp;
        filter2_.process(preFiltered, lp, bp, hp);
        if (mode == 1)
            filtered = lp;
        else if (mode == 2)
            filtered = bp;
        else
            filtered = hp;
    }

    // Post-filter saturation: pre(.4) -> 2x tanh(2.5x) -> vcf
    const float vcfOut = satPost_.process(filtered * 0.4f, 2.5f);
    src[14] = vcfOut;

    // 11. VCA (env2) -> Amp mod -> Equal-power Stereo Pan -> Trim
    const float vcaOut = vcfOut * env2Val;
    const float ampOut = vcaOut * clampf(1.0f + ampMod, 0.0f, 3.0f);

    const float panClamped = clampf(panMod, -1.0f, 1.0f);
    // Equal-power pan law: 0..0.25 cycle (0..pi/2)
    const float panPhase = (panClamped + 1.0f) * 0.125f;
    const float gainL = fastCos01(panPhase);
    const float gainR = fastSine01(panPhase);

    out.dryL = ampOut * gainL * smoothTrim_;
    out.dryR = ampOut * gainR * smoothTrim_;
    out.delaySend = 0.5f * (out.dryL + out.dryR) * smoothDelayMix_;
    out.delayModSec = clampf(dlyMod, -0.05f, 0.05f);

    // Save outputs for next sample's feedback edges
    for (int i = 0; i < kNumOutputs; ++i)
        prevOut_[i] = src[i];
}

float HalyardVoice::applyOutputLimiter(float x) {
    const float ax = fabsf(x);
    if (ax < 0.8f)
        return x;
    return copysignf(0.8f + 0.19f * fastTanh((ax - 0.8f) * (1.0f / 0.19f)), x);
}

} // namespace three
