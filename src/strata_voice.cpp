#include "strata_voice.h"

#include <math.h>

namespace three {

// Strata-16.html destination scales:
// Pitch (100 ct), B tune (1200 ct), Cutoff (3600 ct), Res (10 dB), Level (0.8), Echo (0.72)
static const float kStrataDestScales[StrataVoice::kNumDestinations] = {
    100.0f,
    1200.0f,
    3600.0f,
    10.0f,
    0.8f,
    0.72f,
};

// Brief onset window after a gate rise so late or analog-settling Pitch CV does not
// prematurely freeze the envelope during attack, plus a held-pitch deadband (quarter-semitone,
// covering up to +-12 ct peak noise around the settled reference) so CV noise does not trip hold.
static const float kStrataOnsetWindowSec = 0.003f;
static const float kStrataTieDeadbandCents = 25.0f;

StrataParams::StrataParams()
    : waveA(0),
      waveB(1),
      tuneBSemis(0.07f),
      mixAB(0.29f),
      subLevel(0.38f),
      cutoffHz(360.0f),
      resDb(10.5f),
      envOct(3.45f),
      noiseLevel(0.02f),
      drive(0.38f),
      attackSec(0.005f),
      decaySec(0.18f),
      sustain(0.28f),
      releaseSec(0.092f),
      glideSec(0.012f),
      lfoWave(3),
      lfoRateHz(0.24f),
      echoTimeMs(388.0f),
      echoMix(0.19f),
      echoRegen(0.32f) {
    for (int i = 0; i < 8; ++i) {
        routes[i].src = 0;
        routes[i].dst = 0;
        routes[i].depth = 0;
    }
    // Copper Current defaults from Strata-16.html
    routes[0] = { 1, 2, 14 }; // LFO -> Cutoff +14%
    routes[1] = { 3, 3, 18 }; // Rand -> Res +18%
    routes[2] = { 4, 5, 32 }; // Accent -> Echo +32%
}

StrataVoice::StrataVoice()
    : sampleRate_(48000.0f),
      activeRoutes_(),
      activeRouteCount_(0),
      hasAudioRateFilterMod_(false),
      phaseA_(0.0f),
      phaseB_(0.0f),
      phaseSub_(0.0f),
      lfoPhase_(0.0f),
      bTapWritePos_(0),
      bTapDelaySamples_(128),
      smoothTuneBCents_(7.0f),
      smoothMix_(0.29f),
      smoothSub_(0.38f),
      smoothNoise_(0.012f),
      smoothCutoff_(360.0f),
      smoothResDb_(10.5f),
      smoothEnvCents_(4140.0f),
      smoothPreDrive_(2.588f),
      smoothEchoSend_(0.1596f),
      paramSmoothCoeff_(0.002f),
      currentFreqHz_(110.0f),
      heldRefNoteCents_(-2400.0f),
      onsetWindowSamples_(144),
      onsetSamplesRemaining_(0),
      keyCv_(0.0f),
      randTarget_(0.0f),
      randSmooth_(0.0f),
      accentSmooth_(0.0f),
      accentHardSmooth_(0.0f),
      prevGate_(false),
      isLegato_(false),
      envStage_(kEnvIdle),
      envVal_(0.0f),
      attackSamplesRemaining_(0),
      filterUpdateCounter_(0),
      rng_(0x53545241u) {
    for (int i = 0; i < kBTapBufLen; ++i)
        bTapBuf_[i] = 0.0f;
    reset(48000.0f);
}

void StrataVoice::reset(float sampleRate) {
    setSampleRate(sampleRate);
    phaseA_ = 0.0f;
    phaseB_ = 0.0f;
    phaseSub_ = 0.0f;
    lfoPhase_ = 0.0f;
    bTapWritePos_ = 0;
    for (int i = 0; i < kBTapBufLen; ++i)
        bTapBuf_[i] = 0.0f;

    currentFreqHz_ = 110.0f;
    heldRefNoteCents_ = -2400.0f;
    onsetSamplesRemaining_ = 0;
    keyCv_ = 0.0f;
    randTarget_ = 0.0f;
    randSmooth_ = 0.0f;
    accentSmooth_ = 0.0f;
    accentHardSmooth_ = 0.0f;
    prevGate_ = false;
    isLegato_ = false;
    envStage_ = kEnvIdle;
    envVal_ = 0.0f;
    attackSamplesRemaining_ = 0;
    filter_.reset();
    sat_.reset();
    filterUpdateCounter_ = 0;
    rng_.seed(0x53545241u);
    rebuildRouteCache();

    smoothTuneBCents_ = params_.tuneBSemis * 100.0f;
    smoothMix_ = params_.mixAB;
    smoothSub_ = params_.subLevel;
    smoothNoise_ = params_.noiseLevel * 0.6f;
    smoothCutoff_ = params_.cutoffHz;
    smoothResDb_ = params_.resDb;
    smoothEnvCents_ = params_.envOct * 1200.0f;
    smoothPreDrive_ = 0.84f + params_.drive * 4.6f;
    smoothEchoSend_ = params_.echoMix * 0.84f;
}

void StrataVoice::setSampleRate(float sampleRate) {
    sampleRate_ = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    paramSmoothCoeff_ = tauToCoeff(0.012f, sampleRate_);
    onsetWindowSamples_ = static_cast<int>(kStrataOnsetWindowSec * sampleRate_ + 0.5f);
    if (onsetWindowSamples_ < 1)
        onsetWindowSamples_ = 1;
    if (onsetSamplesRemaining_ > onsetWindowSamples_)
        onsetSamplesRemaining_ = onsetWindowSamples_;
    int tap = static_cast<int>(128.0f * (sampleRate_ / 48000.0f) + 0.5f);
    if (tap < 1)
        tap = 1;
    if (tap >= kBTapBufLen - 1)
        tap = kBTapBufLen - 1;
    bTapDelaySamples_ = tap;
    filterUpdateCounter_ = 0;
}

void StrataVoice::setParams(const StrataParams& params) {
    params_ = params;
    rebuildRouteCache();
}

void StrataVoice::hardSilence() {
    envStage_ = kEnvFastRelease;
    prevGate_ = false;
    onsetSamplesRemaining_ = 0;
}

void StrataVoice::syncOnActivate(const NoteControl& nc) {
    filter_.reset();
    sat_.reset();
    for (int i = 0; i < kBTapBufLen; ++i)
        bTapBuf_[i] = 0.0f;
    smoothTuneBCents_ = clampf(params_.tuneBSemis, -24.0f, 24.0f) * 100.0f;
    smoothMix_ = clampf(params_.mixAB, 0.0f, 1.0f);
    smoothSub_ = clampf(params_.subLevel, 0.0f, 1.0f);
    smoothNoise_ = clampf(params_.noiseLevel, 0.0f, 1.0f) * 0.6f;
    smoothCutoff_ = clampf(params_.cutoffHz, 45.0f, 15000.0f);
    smoothResDb_ = clampf(params_.resDb, 0.0f, 19.0f);
    smoothEnvCents_ = clampf(params_.envOct, -4.0f, 6.0f) * 1200.0f;
    smoothPreDrive_ = 0.84f + clampf(params_.drive, 0.0f, 1.0f) * 4.6f;
    smoothEchoSend_ = clampf(params_.echoMix, 0.0f, 1.0f) * 0.84f;
    const float unbentMidiPitch = nc.midiPitch - nc.pitchBendSemis;
    currentFreqHz_ = midiToHz(nc.midiPitch);
    heldRefNoteCents_ = (unbentMidiPitch - 69.0f) * 100.0f;
    onsetSamplesRemaining_ = 0;
    keyCv_ = (nc.midiPitch - 48.0f) * (1.0f / 36.0f);
    accentSmooth_ = clampf(nc.accent, 0.0f, 1.0f);
    accentHardSmooth_ = nc.accentFlag ? 1.0f : 0.0f;
    filterUpdateCounter_ = 0;
    prevGate_ = nc.gate;
    isLegato_ = false;
    if (nc.gate) {
        envStage_ = kEnvDecay;
        envVal_ = clampf(params_.sustain, 0.2f, 1.0f);
    } else {
        envStage_ = kEnvIdle;
        envVal_ = 0.0f;
    }
}

void StrataVoice::rebuildRouteCache() {
    activeRouteCount_ = 0;
    hasAudioRateFilterMod_ = false;
    for (int i = 0; i < kMaxRoutes; ++i) {
        const uint8_t src = params_.routes[i].src;
        const uint8_t dst = params_.routes[i].dst;
        const int depth = params_.routes[i].depth;
        if (src >= 1 && src <= kNumSources && dst < kNumDestinations && depth != 0) {
            CachedRoute& r = activeRoutes_[activeRouteCount_++];
            r.src = static_cast<uint8_t>(src - 1);
            r.dst = dst;
            r.scaledGain = (static_cast<float>(depth) * 0.01f) * kStrataDestScales[dst];
            if (r.src == 5 && (r.dst == 2 || r.dst == 3))
                hasAudioRateFilterMod_ = true;
        }
    }
}

void StrataVoice::processSample(const NoteControl& nc, StrataVoiceOutput& out) {
    // 1. Parameter smoothing (~12 ms tau matching Strata-16.html)
    const float targetTuneBCents = clampf(params_.tuneBSemis, -24.0f, 24.0f) * 100.0f;
    const float targetMix = clampf(params_.mixAB, 0.0f, 1.0f);
    const float targetSub = clampf(params_.subLevel, 0.0f, 1.0f);
    const float targetNoise = clampf(params_.noiseLevel, 0.0f, 1.0f) * 0.6f;
    const float targetCutoff = clampf(params_.cutoffHz, 45.0f, 15000.0f);
    const float targetResDb = clampf(params_.resDb, 0.0f, 19.0f);
    const float targetEnvCents = clampf(params_.envOct, -4.0f, 6.0f) * 1200.0f;
    const float targetPreDrive = 0.84f + clampf(params_.drive, 0.0f, 1.0f) * 4.6f;
    const float targetEchoSend = clampf(params_.echoMix, 0.0f, 1.0f) * 0.84f;

    smoothTuneBCents_ += paramSmoothCoeff_ * (targetTuneBCents - smoothTuneBCents_);
    smoothMix_ += paramSmoothCoeff_ * (targetMix - smoothMix_);
    smoothSub_ += paramSmoothCoeff_ * (targetSub - smoothSub_);
    smoothNoise_ += paramSmoothCoeff_ * (targetNoise - smoothNoise_);
    smoothCutoff_ += paramSmoothCoeff_ * (targetCutoff - smoothCutoff_);
    smoothResDb_ += paramSmoothCoeff_ * (targetResDb - smoothResDb_);
    smoothEnvCents_ += paramSmoothCoeff_ * (targetEnvCents - smoothEnvCents_);
    smoothPreDrive_ += paramSmoothCoeff_ * (targetPreDrive - smoothPreDrive_);
    smoothEchoSend_ += paramSmoothCoeff_ * (targetEchoSend - smoothEchoSend_);

    // 2. Trigger / Legato / Release transitions
    const float targetFreqHz = midiToHz(nc.midiPitch);
    const float targetKeyCv = (nc.midiPitch - 48.0f) * (1.0f / 36.0f);
    const float unbentNoteCents = ((nc.midiPitch - nc.pitchBendSemis) - 69.0f) * 100.0f;

    if (nc.retrigger) {
        randTarget_ = rng_.nextBipolar();
        isLegato_ = false;
        onsetSamplesRemaining_ = onsetWindowSamples_;
        heldRefNoteCents_ = unbentNoteCents;
        envStage_ = kEnvAttack;
        const float attSec = clampf(params_.attackSec, 0.003f, 2.5f);
        attackSamplesRemaining_ = static_cast<int>(attSec * sampleRate_ + 0.5f);
        if (attackSamplesRemaining_ < 1)
            attackSamplesRemaining_ = 1;
    } else if (nc.gate) {
        if (nc.legatoChange) {
            // Strata-16.html: tied/legato cancels future envelope automation and holds current level
            onsetSamplesRemaining_ = 0;
            isLegato_ = true;
            heldRefNoteCents_ = unbentNoteCents;
            if (envStage_ == kEnvAttack || envStage_ == kEnvDecay)
                envStage_ = kEnvHold;
        } else if (onsetSamplesRemaining_ > 0) {
            --onsetSamplesRemaining_;
            heldRefNoteCents_ = unbentNoteCents;
        } else if (prevGate_
                   && fabsf(unbentNoteCents - heldRefNoteCents_) > kStrataTieDeadbandCents) {
            isLegato_ = true;
            heldRefNoteCents_ = unbentNoteCents;
            if (envStage_ == kEnvAttack || envStage_ == kEnvDecay)
                envStage_ = kEnvHold;
        }
    } else if (prevGate_) {
        onsetSamplesRemaining_ = 0;
        if (envStage_ != kEnvFastRelease)
            envStage_ = kEnvRelease;
    }
    prevGate_ = nc.gate || nc.retrigger;

    // Glide in Hz: crisp at Glide=0 (no 28 ms lag on legato when Glide=0), glide/3 otherwise
    const float glideSec = clampf(params_.glideSec, 0.0f, 0.6f);
    const float glideTau = (glideSec > 0.0005f)
        ? (glideSec / 3.0f)
        : (isLegato_ ? 0.004f : 0.001f);
    currentFreqHz_ += tauToCoeff(glideTau, sampleRate_) * (targetFreqHz - currentFreqHz_);

    const float cvCoeff = tauToCoeff(0.004f, sampleRate_);
    keyCv_ += cvCoeff * (targetKeyCv - keyCv_);
    accentSmooth_ += cvCoeff * (clampf(nc.accent, 0.0f, 1.0f) - accentSmooth_);
    accentHardSmooth_ += cvCoeff * ((nc.accentFlag ? 1.0f : 0.0f) - accentHardSmooth_);
    randSmooth_ += tauToCoeff(0.002f, sampleRate_) * (randTarget_ - randSmooth_);

    // 3. Envelope matching Strata-16.html taus: att/3, dec/3, rel/4
    switch (envStage_) {
    case kEnvAttack: {
        const float attTau = clampf(params_.attackSec, 0.003f, 2.5f) / 3.0f;
        envVal_ += tauToCoeff(attTau, sampleRate_) * (1.0f - envVal_);
        if (--attackSamplesRemaining_ <= 0)
            envStage_ = kEnvDecay;
        break;
    }
    case kEnvDecay: {
        const float decTau = clampf(params_.decaySec, 0.02f, 3.0f) / 3.0f;
        const float sus = clampf(params_.sustain, 0.0f, 1.0f);
        envVal_ += tauToCoeff(decTau, sampleRate_) * (sus - envVal_);
        break;
    }
    case kEnvHold:
        break;
    case kEnvRelease: {
        const float relTau = clampf(params_.releaseSec, 0.012f, 4.0f) / 4.0f;
        envVal_ += tauToCoeff(relTau, sampleRate_) * (0.0f - envVal_);
        if (envVal_ < 1.0e-5f) {
            envVal_ = 0.0f;
            envStage_ = kEnvIdle;
        }
        break;
    }
    case kEnvFastRelease: {
        envVal_ += tauToCoeff(0.008f, sampleRate_) * (0.0f - envVal_);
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

    // 4. LFO + B-audio delayed tap read (~2.67 ms)
    const float lfoInc = clampf(params_.lfoRateHz, 0.05f, 20.0f) / sampleRate_;
    const float lfoOut = renderWave(
        static_cast<WaveShape>(params_.lfoWave & 3), lfoPhase_, lfoInc, 0.5f);
    lfoPhase_ += lfoInc;
    if (lfoPhase_ >= 1.0f)
        lfoPhase_ -= 1.0f;

    int bRead = bTapWritePos_ - bTapDelaySamples_;
    if (bRead < 0)
        bRead += kBTapBufLen;
    const float bAudioTap = bTapBuf_[bRead];

    // 5. Evaluate 6x6 modulation matrix
    const float src[kNumSources] = {
        lfoOut,
        envVal_,
        randSmooth_,
        accentSmooth_,
        keyCv_,
        bAudioTap,
    };
    float dst[kNumDestinations] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < activeRouteCount_; ++i) {
        const CachedRoute& r = activeRoutes_[i];
        dst[r.dst] += src[r.src] * r.scaledGain;
    }

    // 6. Oscillators: A, B (crossfaded), sine Sub (0.5x), white noise
    const float pitchRatio = centsToRatio(dst[0]);
    const float freqA = currentFreqHz_ * pitchRatio;
    const float freqB = freqA * centsToRatio(smoothTuneBCents_ + dst[1]);
    const float freqSub = 0.5f * freqA;

    const float dtA = clampf(freqA / sampleRate_, 0.0f, 0.49f);
    const float dtB = clampf(freqB / sampleRate_, 0.0f, 0.49f);
    const float dtSub = clampf(freqSub / sampleRate_, 0.0f, 0.49f);

    const float oscA = renderWave(static_cast<WaveShape>(params_.waveA & 3), phaseA_, dtA, 0.5f);
    const float oscB = renderWave(static_cast<WaveShape>(params_.waveB & 3), phaseB_, dtB, 0.5f);
    const float oscSub = fastSine01(phaseSub_);
    const float noiseSample = rng_.nextBipolar();

    phaseA_ += dtA;
    if (phaseA_ >= 1.0f)
        phaseA_ -= 1.0f;
    phaseB_ += dtB;
    if (phaseB_ >= 1.0f)
        phaseB_ -= 1.0f;
    phaseSub_ += dtSub;
    if (phaseSub_ >= 1.0f)
        phaseSub_ -= 1.0f;

    // Write current Osc B sample into B-audio delay tap ring buffer
    bTapBuf_[bTapWritePos_] = oscB;
    if (++bTapWritePos_ >= kBTapBufLen)
        bTapWritePos_ = 0;

    // Mixer sum with A/B crossfade and 0.36 sum scale
    const float oscSum = (oscA * (1.0f - smoothMix_)
                          + oscB * smoothMix_
                          + oscSub * smoothSub_
                          + noiseSample * smoothNoise_) * 0.36f;

    // 7. Lowpass filter with hard-wired Env contour + Accent +760 ct brightness + matrix
    if (hasAudioRateFilterMod_ || filterUpdateCounter_ <= 0) {
        const float cutoffCents = envVal_ * smoothEnvCents_
            + accentHardSmooth_ * 760.0f
            + dst[2];
        const float modCutoff = clampf(
            smoothCutoff_ * centsToRatio(cutoffCents), 20.0f, 0.45f * sampleRate_);
        const float qDb = clampf(smoothResDb_ + dst[3], -3.0f, 25.0f);
        const float qLin = clampf(powf(10.0f, qDb * 0.05f), 0.5f, 18.0f);
        filter_.setParams(modCutoff, qLin, sampleRate_);
        filterUpdateCounter_ = 4;
    }
    --filterUpdateCounter_;

    const float filtered = filter_.processLowpass(oscSum);

    // 8. Post-filter drive -> 2x tanh(2.3x) -> Env VCA -> post mod/accent gain (.82 + .36*acc + Level)
    const float driven = sat_.process(filtered * smoothPreDrive_, 2.3f);
    const float vca = driven * envVal_;
    const float postGain = clampf(0.82f + accentHardSmooth_ * 0.36f + dst[4], 0.0f, 2.5f);
    const float voiceOut = vca * postGain;

    const float echoSendGain = clampf(smoothEchoSend_ + dst[5], 0.0f, 2.0f);

    out.dry = voiceOut;
    out.delaySend = voiceOut * echoSendGain;
}

float StrataVoice::applyOutputLimiter(float sumSignal) {
    const float bus = 0.68f * sumSignal;
    // Soft compressor/limiter emulation matching Strata-16.html DynamicsCompressor (-12dB)
    return 0.85f * fastTanh(bus * 1.25f);
}

} // namespace three
