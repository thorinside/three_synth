#include "vector_voice.h"

#include <math.h>

namespace three {

// Vector-16.html destination full-scale ranges:
// Pitch (125 ct), Osc B (300 ct), Cutoff (5400 ct), VCA (0.74), Echo (0.66)
static const float kVectorDestRanges[VectorVoice::kNumDestinations] = {
    125.0f,
    300.0f,
    5400.0f,
    0.74f,
    0.66f,
};

// Brief onset window after a gate rise so late or analog-settling Pitch CV tracks
// at the non-sliding rate, plus a held-pitch deadband so CV noise does not trip slide.
static const float kVectorOnsetWindowSec = 0.003f;
static const float kVectorGlideDeadbandCents = 12.0f;

VectorParams::VectorParams()
    : waveA(0),
      octA(2),
      levelA(77.0f),
      waveB(1),
      octB(1),
      levelB(42.0f),
      fineB(-5.0f),
      cutoffHz(335.0f),
      resonance(38.0f),
      drive(42.0f),
      attackMs(4.0f),
      decayMs(206.0f),
      sustainPct(37.0f),
      releaseMs(104.0f),
      glideMs(78.0f),
      lfoRateHz(4.8f),
      lfoDepthPct(46.0f),
      echoTimeMs(285.0f),
      echoFbPct(30.0f),
      echoMixPct(12.0f) {
    for (int i = 0; i < 8; ++i) {
        routes[i].src = 0;
        routes[i].dst = 0;
        routes[i].depth = 0;
    }
    // Copper Bass defaults from Vector-16.html
    routes[0] = { 1, 1, 13 }; // LFO -> Osc B +13%
    routes[1] = { 2, 2, 63 }; // Env -> Cutoff +63%
    routes[2] = { 3, 3, 58 }; // Accent -> VCA +58%
    routes[3] = { 4, 4, 17 }; // Random -> Echo +17%
}

VectorVoice::VectorVoice()
    : sampleRate_(48000.0f),
      activeRoutes_(),
      activeRouteCount_(0),
      phaseA_(0.0f),
      phaseB_(0.0f),
      lfoPhase_(0.0f),
      smoothLevelA_(0.5f),
      smoothLevelB_(0.27f),
      smoothCutoff_(335.0f),
      smoothRes_(38.0f),
      smoothDrivePush_(1.16f),
      smoothDrivePost_(0.8f),
      smoothLfoDepth_(0.46f),
      smoothEchoMix_(0.12f),
      paramSmoothCoeff_(0.002f),
      noteCents_(-2100.0f),
      heldRefNoteCents_(-2100.0f),
      onsetWindowSamples_(144),
      onsetSamplesRemaining_(0),
      keyCv_(0.0f),
      randTarget_(0.0f),
      randSmooth_(0.0f),
      accentSmooth_(0.0f),
      accentAmpSmooth_(0.79f),
      prevGate_(false),
      isSliding_(false),
      envStage_(kEnvIdle),
      envVal_(0.0f),
      attackSamplesRemaining_(0),
      filterUpdateCounter_(0),
      rng_(0x56454354u) {
    reset(48000.0f);
}

void VectorVoice::reset(float sampleRate) {
    setSampleRate(sampleRate);
    phaseA_ = 0.0f;
    phaseB_ = 0.0f;
    lfoPhase_ = 0.0f;
    noteCents_ = -2100.0f;
    heldRefNoteCents_ = -2100.0f;
    onsetSamplesRemaining_ = 0;
    keyCv_ = 0.0f;
    randTarget_ = 0.0f;
    randSmooth_ = 0.0f;
    accentSmooth_ = 0.0f;
    accentAmpSmooth_ = 0.79f;
    prevGate_ = false;
    isSliding_ = false;
    envStage_ = kEnvIdle;
    envVal_ = 0.0f;
    attackSamplesRemaining_ = 0;
    filter_.reset();
    sat_.reset();
    filterUpdateCounter_ = 0;
    rng_.seed(0x56454354u);
    rebuildRouteCache();

    smoothLevelA_ = params_.levelA * 0.0065f;
    smoothLevelB_ = params_.levelB * 0.0065f;
    smoothCutoff_ = params_.cutoffHz;
    smoothRes_ = params_.resonance;
    smoothDrivePush_ = 0.55f * powf(6.0f, params_.drive * 0.01f);
    smoothDrivePost_ = 1.0f / (1.0f + params_.drive * 0.006f);
    smoothLfoDepth_ = params_.lfoDepthPct * 0.01f;
    smoothEchoMix_ = params_.echoMixPct * 0.01f;
}

void VectorVoice::setSampleRate(float sampleRate) {
    sampleRate_ = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    paramSmoothCoeff_ = tauToCoeff(0.012f, sampleRate_);
    onsetWindowSamples_ = static_cast<int>(kVectorOnsetWindowSec * sampleRate_ + 0.5f);
    if (onsetWindowSamples_ < 1)
        onsetWindowSamples_ = 1;
    if (onsetSamplesRemaining_ > onsetWindowSamples_)
        onsetSamplesRemaining_ = onsetWindowSamples_;
    filterUpdateCounter_ = 0;
}

void VectorVoice::setParams(const VectorParams& params) {
    params_ = params;
    rebuildRouteCache();
}

void VectorVoice::hardSilence() {
    envStage_ = kEnvFastRelease;
    prevGate_ = false;
    onsetSamplesRemaining_ = 0;
}

void VectorVoice::syncOnActivate(const NoteControl& nc) {
    filter_.reset();
    sat_.reset();
    smoothLevelA_ = clampf(params_.levelA, 0.0f, 100.0f) * 0.0065f;
    smoothLevelB_ = clampf(params_.levelB, 0.0f, 100.0f) * 0.0065f;
    smoothCutoff_ = clampf(params_.cutoffHz, 42.0f, 15000.0f);
    smoothRes_ = clampf(params_.resonance, 0.0f, 100.0f);
    const float driveNorm = clampf(params_.drive, 0.0f, 100.0f);
    smoothDrivePush_ = 0.55f * powf(6.0f, driveNorm * 0.01f);
    smoothDrivePost_ = 1.0f / (1.0f + driveNorm * 0.006f);
    smoothLfoDepth_ = clampf(params_.lfoDepthPct, 0.0f, 100.0f) * 0.01f;
    smoothEchoMix_ = clampf(params_.echoMixPct, 0.0f, 85.0f) * 0.01f;
    noteCents_ = (nc.midiPitch - 69.0f) * 100.0f;
    heldRefNoteCents_ = noteCents_;
    onsetSamplesRemaining_ = 0;
    keyCv_ = clampf((nc.midiPitch - 48.0f) * (1.0f / 24.0f), -1.0f, 1.0f);
    accentSmooth_ = clampf(nc.accent, 0.0f, 1.0f);
    accentAmpSmooth_ = nc.accentFlag ? 1.0f : 0.79f;
    filterUpdateCounter_ = 0;
    prevGate_ = nc.gate;
    isSliding_ = false;
    if (nc.gate) {
        envStage_ = kEnvDecay;
        envVal_ = clampf(params_.sustainPct * 0.01f, 0.2f, 1.0f);
    } else {
        envStage_ = kEnvIdle;
        envVal_ = 0.0f;
    }
}

void VectorVoice::rebuildRouteCache() {
    activeRouteCount_ = 0;
    for (int i = 0; i < kMaxRoutes; ++i) {
        const uint8_t src = params_.routes[i].src;
        const uint8_t dst = params_.routes[i].dst;
        const int depth = params_.routes[i].depth;
        if (src >= 1 && src <= kNumSources && dst < kNumDestinations && depth != 0) {
            CachedRoute& r = activeRoutes_[activeRouteCount_++];
            r.src = static_cast<uint8_t>(src - 1);
            r.dst = dst;
            r.scaledGain = (static_cast<float>(depth) * 0.01f) * kVectorDestRanges[dst];
        }
    }
}

void VectorVoice::processSample(const NoteControl& nc, VectorVoiceOutput& out) {
    // 1. Parameter smoothing (~12 ms tau matching Vector-16.html glideTo)
    const float targetLevelA = clampf(params_.levelA, 0.0f, 100.0f) * 0.0065f;
    const float targetLevelB = clampf(params_.levelB, 0.0f, 100.0f) * 0.0065f;
    const float targetCutoff = clampf(params_.cutoffHz, 42.0f, 15000.0f);
    const float targetRes = clampf(params_.resonance, 0.0f, 100.0f);
    const float driveNorm = clampf(params_.drive, 0.0f, 100.0f);
    const float targetPush = 0.55f * powf(6.0f, driveNorm * 0.01f);
    const float targetPost = 1.0f / (1.0f + driveNorm * 0.006f);
    const float targetLfoDepth = clampf(params_.lfoDepthPct, 0.0f, 100.0f) * 0.01f;
    const float targetEchoMix = clampf(params_.echoMixPct, 0.0f, 85.0f) * 0.01f;

    smoothLevelA_ += paramSmoothCoeff_ * (targetLevelA - smoothLevelA_);
    smoothLevelB_ += paramSmoothCoeff_ * (targetLevelB - smoothLevelB_);
    smoothCutoff_ += paramSmoothCoeff_ * (targetCutoff - smoothCutoff_);
    smoothRes_ += paramSmoothCoeff_ * (targetRes - smoothRes_);
    smoothDrivePush_ += paramSmoothCoeff_ * (targetPush - smoothDrivePush_);
    smoothDrivePost_ += paramSmoothCoeff_ * (targetPost - smoothDrivePost_);
    smoothLfoDepth_ += paramSmoothCoeff_ * (targetLfoDepth - smoothLfoDepth_);
    smoothEchoMix_ += paramSmoothCoeff_ * (targetEchoMix - smoothEchoMix_);

    // 2. Trigger / Legato / Release transitions
    const float targetNoteCents = (nc.midiPitch - 69.0f) * 100.0f;
    const float targetKeyCv = clampf((nc.midiPitch - 48.0f) * (1.0f / 24.0f), -1.0f, 1.0f);

    if (nc.retrigger) {
        randTarget_ = rng_.nextBipolar();
        isSliding_ = false;
        onsetSamplesRemaining_ = onsetWindowSamples_;
        heldRefNoteCents_ = targetNoteCents;
        envStage_ = kEnvAttack;
        const float attMs = clampf(params_.attackMs, 2.0f, 1200.0f);
        attackSamplesRemaining_ = static_cast<int>(attMs * 0.001f * sampleRate_ + 0.5f);
        if (attackSamplesRemaining_ < 1)
            attackSamplesRemaining_ = 1;
    } else if (nc.gate) {
        if (nc.legatoChange) {
            onsetSamplesRemaining_ = 0;
            isSliding_ = true;
        } else if (onsetSamplesRemaining_ > 0) {
            --onsetSamplesRemaining_;
            heldRefNoteCents_ = targetNoteCents;
        } else if (prevGate_ && !isSliding_
                   && fabsf(targetNoteCents - heldRefNoteCents_) > kVectorGlideDeadbandCents) {
            isSliding_ = true;
        }
    } else if (prevGate_) {
        onsetSamplesRemaining_ = 0;
        if (envStage_ != kEnvFastRelease)
            envStage_ = kEnvRelease;
    }
    prevGate_ = nc.gate || nc.retrigger;

    // Pitch & key slew
    const float slewTau = isSliding_
        ? (params_.glideMs > 0.5f ? (params_.glideMs / 3400.0f) : 0.002f)
        : 0.001f;
    const float pitchCoeff = tauToCoeff(slewTau, sampleRate_);
    noteCents_ += pitchCoeff * (targetNoteCents - noteCents_);
    keyCv_ += pitchCoeff * (targetKeyCv - keyCv_);

    // Random S&H (6 ms slew) and Accent (3 ms slew)
    const float randCoeff = tauToCoeff(0.006f, sampleRate_);
    randSmooth_ += randCoeff * (randTarget_ - randSmooth_);

    const float accCoeff = tauToCoeff(0.003f, sampleRate_);
    const float targetAcc = clampf(nc.accent, 0.0f, 1.0f);
    accentSmooth_ += accCoeff * (targetAcc - accentSmooth_);
    const float targetAccAmp = nc.accentFlag ? 1.0f : 0.79f;
    accentAmpSmooth_ += accCoeff * (targetAccAmp - accentAmpSmooth_);

    // 3. Exponential ADSR matching Vector-16.html taus: a/3300, d/3100, r/3100
    switch (envStage_) {
    case kEnvAttack: {
        const float attTau = clampf(params_.attackMs, 2.0f, 1200.0f) / 3300.0f;
        envVal_ += tauToCoeff(attTau, sampleRate_) * (1.0f - envVal_);
        if (--attackSamplesRemaining_ <= 0)
            envStage_ = kEnvDecay;
        break;
    }
    case kEnvDecay: {
        const float decTau = clampf(params_.decayMs, 15.0f, 1800.0f) / 3100.0f;
        const float sus = clampf(params_.sustainPct, 0.0f, 100.0f) * 0.01f;
        envVal_ += tauToCoeff(decTau, sampleRate_) * (sus - envVal_);
        break;
    }
    case kEnvRelease: {
        const float relTau = clampf(params_.releaseMs, 12.0f, 3000.0f) / 3100.0f;
        envVal_ += tauToCoeff(relTau, sampleRate_) * (0.0f - envVal_);
        if (envVal_ < 1.0e-5f) {
            envVal_ = 0.0f;
            envStage_ = kEnvIdle;
        }
        break;
    }
    case kEnvFastRelease: {
        envVal_ += tauToCoeff(0.009f, sampleRate_) * (0.0f - envVal_);
        if (envVal_ < 1.0e-5f) {
            envVal_ = 0.0f;
            envStage_ = kEnvIdle;
        }
        break;
    }
    case kEnvIdle:
    default:
        envVal_ = 0.0f;
        break;
    }
    envVal_ = flushDenormal(envVal_);

    // 4. Fixed sine LFO (pre-matrix depth scaling)
    const float lfoInc = clampf(params_.lfoRateHz, 0.05f, 18.0f) / sampleRate_;
    const float lfoOut = fastSine01(lfoPhase_) * smoothLfoDepth_;
    lfoPhase_ += lfoInc;
    if (lfoPhase_ >= 1.0f)
        lfoPhase_ -= 1.0f;

    // 5. Evaluate 5x5 modulation matrix
    const float src[kNumSources] = {
        lfoOut,
        envVal_,
        accentSmooth_,
        randSmooth_,
        keyCv_,
    };
    float dst[kNumDestinations] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < activeRouteCount_; ++i) {
        const CachedRoute& r = activeRoutes_[i];
        dst[r.dst] += src[r.src] * r.scaledGain;
    }

    // 6. Dual band-limited oscillators (detune in cents around 440 Hz)
    const float octACents = static_cast<float>(params_.octA - 2) * 1200.0f;
    const float octBCents = static_cast<float>(params_.octB - 2) * 1200.0f;
    const float freqA = 440.0f * centsToRatio(noteCents_ + octACents + dst[0]);
    const float freqB = 440.0f * centsToRatio(
        noteCents_ + octBCents + params_.fineB + dst[0] + dst[1]);

    const float dtA = clampf(freqA / sampleRate_, 0.0f, 0.49f);
    const float dtB = clampf(freqB / sampleRate_, 0.0f, 0.49f);

    const float oscA = renderWave(static_cast<WaveShape>(params_.waveA & 3), phaseA_, dtA, 0.5f);
    const float oscB = renderWave(static_cast<WaveShape>(params_.waveB & 3), phaseB_, dtB, 0.5f);

    phaseA_ += dtA;
    if (phaseA_ >= 1.0f)
        phaseA_ -= 1.0f;
    phaseB_ += dtB;
    if (phaseB_ >= 1.0f)
        phaseB_ -= 1.0f;

    const float oscMix = oscA * smoothLevelA_ + oscB * smoothLevelB_;

    // 7. Lowpass filter (update coeffs every 4 samples; Web Audio Q in dB -> linear Q)
    if (filterUpdateCounter_ <= 0) {
        const float modCutoff = clampf(
            smoothCutoff_ * centsToRatio(dst[2]), 20.0f, 0.45f * sampleRate_);
        const float qDb = smoothRes_ * 0.205f - 0.6f;
        const float qLin = clampf(powf(10.0f, qDb * 0.05f), 0.5f, 18.0f);
        filter_.setParams(modCutoff, qLin, sampleRate_);
        filterUpdateCounter_ = 4;
    }
    --filterUpdateCounter_;

    const float filtered = filter_.processLowpass(oscMix);

    // 8. Post-filter drive -> 2x tanh(1.6x) -> post-gain -> modAmp -> Env VCA -> Accent gain
    const float driven = sat_.process(filtered * smoothDrivePush_, 1.6f);
    const float post = driven * smoothDrivePost_;
    const float modAmp = clampf(0.87f + dst[3], 0.0f, 2.5f);
    const float vca = post * modAmp * envVal_ * accentAmpSmooth_;

    // Fold Vector-16.html's fixed 0.83 wet return gain onto the send so all three engines
    // share a unity delay-buffer scale across switches.
    const float echoSendGain = clampf(smoothEchoMix_ + dst[4], 0.0f, 2.0f) * 0.83f;

    out.dry = vca;
    out.delaySend = vca * echoSendGain;
}

float VectorVoice::applyOutputLimiter(float sumSignal) {
    return 0.9f * fastTanh(1.28f * (0.79f * sumSignal));
}

} // namespace three
