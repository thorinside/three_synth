#include "fx_rack.h"

#include <math.h>
#include <string.h>

namespace three {

// Mutually prime-ish room FDN base delay times in seconds (scaled by sampleRate).
static const float kFdnBaseSeconds[FxRackDram::kFdnLines] = {
    0.0297f,
    0.0371f,
    0.0433f,
    0.0539f,
};

static const float kPreDelaySeconds = 0.0085f;
static const float kAp1Seconds = 0.0047f;
static const float kAp2Seconds = 0.0091f;
static const float kAllpassGain = 0.618f;
static const float kFdnDcBleed = 0.999f;

static inline void hadamard4(float v[4]) {
    const float a = v[0] + v[1];
    const float b = v[0] - v[1];
    const float c = v[2] + v[3];
    const float d = v[2] - v[3];
    v[0] = (a + c) * 0.5f;
    v[1] = (b + d) * 0.5f;
    v[2] = (a - c) * 0.5f;
    v[3] = (b - d) * 0.5f;
}

FxRack::FxRack()
    : dram_(nullptr),
      sampleRate_(48000.0f),
      delayWritePos_(0),
      delayTimeTargetSamples_(14400.0f),
      delayTimeSmoothSamples_(14400.0f),
      delayTimeSmoothCoeff_(0.0005f),
      delayFbTarget_(0.3f),
      delayFbSmooth_(0.3f),
      delaySendTarget_(0.0f),
      delaySendSmooth_(0.0f),
      delayReturnTarget_(0.0f),
      delayReturnSmooth_(0.0f),
      delayToReverbTarget_(0.0f),
      delayToReverbSmooth_(0.0f),
      delayLpHz_(3600.0f),
      reverbSendTarget_(0.0f),
      reverbSendSmooth_(0.0f),
      reverbWetTarget_(0.0f),
      reverbWetSmooth_(0.0f),
      reverbDecaySec_(1.8f),
      preDelayPos_(0),
      preDelayLen_(400),
      ap1Pos_(0),
      ap1Len_(225),
      ap2Pos_(0),
      ap2Len_(437),
      fdnLpCoeff_(0.4f),
      reverbActive_(false),
      reverbEnergy_(0.0f),
      paramSmoothCoeff_(0.002f) {
    for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
        reverbFbGain_[i] = 0.7f;
        fdnPos_[i] = 0;
        fdnLen_[i] = 1400 + i * 350;
        fdnLpState_[i] = 0.0f;
        fdnDcEst_[i] = 0.0f;
    }
}

void FxRack::init(FxRackDram* dram, float sampleRate) {
    dram_ = dram;
    setSampleRate(sampleRate);
    clear();
}

void FxRack::setSampleRate(float sampleRate) {
    sampleRate_ = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    delayTimeSmoothCoeff_ = tauToCoeff(0.045f, sampleRate_);
    paramSmoothCoeff_ = tauToCoeff(0.012f, sampleRate_);
    delayToneLp_.setCutoff(delayLpHz_, sampleRate_);
    delayLoopDc_.setCutoff(14.0f, sampleRate_);
    revInDc_.setCutoff(20.0f, sampleRate_);
    revOutDcL_.setCutoff(18.0f, sampleRate_);
    revOutDcR_.setCutoff(18.0f, sampleRate_);
    fdnLpCoeff_ = 1.0f - expf(-kTwoPi * 4200.0f / sampleRate_);
    recomputeReverbLengths();
    recomputeReverbGains();
}

void FxRack::clear() {
    if (dram_ != nullptr) {
        dram_->clear();
    }
    delayWritePos_ = 0;
    delayToneLp_.reset();
    delayLoopDc_.reset();
    preDelayPos_ = 0;
    ap1Pos_ = 0;
    ap2Pos_ = 0;
    for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
        fdnPos_[i] = 0;
        fdnLpState_[i] = 0.0f;
        fdnDcEst_[i] = 0.0f;
    }
    revInDc_.reset();
    revOutDcL_.reset();
    revOutDcR_.reset();
    reverbEnergy_ = 0.0f;
    reverbActive_ = (reverbSendTarget_ > 1.0e-5f && reverbWetTarget_ > 1.0e-5f);
}

void FxRack::recomputeReverbLengths() {
    preDelayLen_ = static_cast<int>(kPreDelaySeconds * sampleRate_);
    if (preDelayLen_ < 4)
        preDelayLen_ = 4;
    if (preDelayLen_ >= FxRackDram::kPreDelayBufLen - 2)
        preDelayLen_ = FxRackDram::kPreDelayBufLen - 2;

    ap1Len_ = static_cast<int>(kAp1Seconds * sampleRate_);
    if (ap1Len_ < 4)
        ap1Len_ = 4;
    if (ap1Len_ >= FxRackDram::kAp1BufLen - 2)
        ap1Len_ = FxRackDram::kAp1BufLen - 2;

    ap2Len_ = static_cast<int>(kAp2Seconds * sampleRate_);
    if (ap2Len_ < 4)
        ap2Len_ = 4;
    if (ap2Len_ >= FxRackDram::kAp2BufLen - 2)
        ap2Len_ = FxRackDram::kAp2BufLen - 2;

    for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
        int len = static_cast<int>(kFdnBaseSeconds[i] * sampleRate_);
        if (len < 32)
            len = 32;
        if (len >= FxRackDram::kFdnBufLen - 8)
            len = FxRackDram::kFdnBufLen - 8;
        fdnLen_[i] = len;
    }
}

void FxRack::recomputeReverbGains() {
    const float decay = clampf(reverbDecaySec_, 0.3f, 9.0f);
    for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
        const float lineSec = static_cast<float>(fdnLen_[i]) / sampleRate_;
        // RT60 = decay -> g = 10^(-3 * T / RT60)
        const float g = powf(10.0f, -3.0f * lineSec / decay);
        reverbFbGain_[i] = clampf(g, 0.25f, 0.985f);
    }
}

void FxRack::setSettings(const FxSettings& settings) {
    const float maxDelayMs = (static_cast<float>(FxRackDram::kDelayBufLen - 16) * 1000.0f)
        / sampleRate_;
    const float clampedMs = clampf(settings.delayTimeMs, 10.0f, maxDelayMs);
    delayTimeTargetSamples_ = clampedMs * 0.001f * sampleRate_;
    delayFbTarget_ = clampf(settings.delayFeedback, 0.0f, 0.92f);
    delaySendTarget_ = clampf(settings.delaySendGain, 0.0f, 2.0f);
    delayReturnTarget_ = clampf(settings.delayReturnGain, 0.0f, 2.0f);
    delayToReverbTarget_ = clampf(settings.delayToReverbGain, 0.0f, 2.0f);

    const float lp = clampf(settings.delayLpHz, 500.0f, 12000.0f);
    if (fabsf(lp - delayLpHz_) > 1.0f) {
        delayLpHz_ = lp;
        delayToneLp_.setCutoff(delayLpHz_, sampleRate_);
    }

    reverbSendTarget_ = clampf(settings.reverbSendGain, 0.0f, 2.0f);
    if (settings.updateReverbDecay) {
        const float newDecay = clampf(settings.reverbDecaySec, 0.3f, 9.0f);
        if (fabsf(newDecay - reverbDecaySec_) > 0.001f) {
            reverbDecaySec_ = newDecay;
            recomputeReverbGains();
        }
        reverbWetTarget_ = clampf(settings.reverbWetGain, 0.0f, 2.0f);
    }

    if (reverbSendTarget_ > 1.0e-5f && reverbWetTarget_ > 1.0e-5f) {
        reverbActive_ = true;
    }
}

void FxRack::processSample(float dryL, float dryR, float delayModSec,
                           float& outL, float& outR) {
    const float monoDry = 0.5f * (dryL + dryR);
    delaySendSmooth_ += paramSmoothCoeff_ * (delaySendTarget_ - delaySendSmooth_);
    processSampleWithSend(dryL, dryR, monoDry * delaySendSmooth_, delayModSec, outL, outR);
}

void FxRack::processSampleWithSend(float dryL, float dryR, float delaySendSignal,
                                   float delayModSec, float& outL, float& outR) {
    if (dram_ == nullptr) {
        outL = dryL;
        outR = dryR;
        return;
    }

    // Smooth FX parameters
    delayTimeSmoothSamples_ += delayTimeSmoothCoeff_
        * (delayTimeTargetSamples_ - delayTimeSmoothSamples_);
    delayFbSmooth_ += paramSmoothCoeff_ * (delayFbTarget_ - delayFbSmooth_);
    delayReturnSmooth_ += paramSmoothCoeff_ * (delayReturnTarget_ - delayReturnSmooth_);
    delayToReverbSmooth_ += paramSmoothCoeff_ * (delayToReverbTarget_ - delayToReverbSmooth_);
    reverbSendSmooth_ += paramSmoothCoeff_ * (reverbSendTarget_ - reverbSendSmooth_);
    reverbWetSmooth_ += paramSmoothCoeff_ * (reverbWetTarget_ - reverbWetSmooth_);

    // ---- Shared Delay Line (mono with linear interpolation, LP feedback, DC block) ----
    const float maxReadSamples = static_cast<float>(FxRackDram::kDelayBufLen - 4);
    const float modSamples = clampf(delayModSec, -0.05f, 0.05f) * sampleRate_;
    const float readDelay = clampf(delayTimeSmoothSamples_ + modSamples, 4.0f, maxReadSamples);

    const int di = static_cast<int>(readDelay);
    const float frac = readDelay - static_cast<float>(di);
    int r0 = delayWritePos_ - di;
    if (r0 < 0)
        r0 += FxRackDram::kDelayBufLen;
    int r1 = r0 - 1;
    if (r1 < 0)
        r1 += FxRackDram::kDelayBufLen;

    const float delayedRaw = dram_->delayBuf[r0]
        + frac * (dram_->delayBuf[r1] - dram_->delayBuf[r0]);
    const float delayedTone = delayToneLp_.process(delayedRaw);
    const float delayedClean = delayLoopDc_.process(delayedTone);

    const float monoDry = 0.5f * (dryL + dryR);
    const float delayIn = delaySendSignal + delayedClean * delayFbSmooth_;
    // Soft limit inside feedback loop to guarantee bounded output at high feedback
    const float delayWriteVal = 1.6f * fastTanh(delayIn * (1.0f / 1.6f));
    dram_->delayBuf[delayWritePos_] = flushDenormal(delayWriteVal);
    if (++delayWritePos_ >= FxRackDram::kDelayBufLen)
        delayWritePos_ = 0;

    const float delayWet = delayedClean * delayReturnSmooth_;

    // ---- Shared Compact 4-Line Hadamard FDN Reverb (auto-idles when tail silent) ----
    float revL = 0.0f;
    float revR = 0.0f;

    if (reverbActive_) {
        const float revInRaw = monoDry * reverbSendSmooth_
            + delayedClean * delayToReverbSmooth_;
        const float revIn = revInDc_.process(revInRaw);

        // Pre-delay
        int pdRead = preDelayPos_ - preDelayLen_;
        if (pdRead < 0)
            pdRead += FxRackDram::kPreDelayBufLen;
        const float preDelayed = dram_->preDelayBuf[pdRead];
        dram_->preDelayBuf[preDelayPos_] = flushDenormal(revIn);
        if (++preDelayPos_ >= FxRackDram::kPreDelayBufLen)
            preDelayPos_ = 0;

        // Allpass diffuser 1
        int ap1Read = ap1Pos_ - ap1Len_;
        if (ap1Read < 0)
            ap1Read += FxRackDram::kAp1BufLen;
        const float ap1Del = dram_->ap1Buf[ap1Read];
        const float ap1Write = preDelayed + kAllpassGain * ap1Del;
        const float ap1Out = ap1Del - kAllpassGain * ap1Write;
        dram_->ap1Buf[ap1Pos_] = flushDenormal(ap1Write);
        if (++ap1Pos_ >= FxRackDram::kAp1BufLen)
            ap1Pos_ = 0;

        // Allpass diffuser 2
        int ap2Read = ap2Pos_ - ap2Len_;
        if (ap2Read < 0)
            ap2Read += FxRackDram::kAp2BufLen;
        const float ap2Del = dram_->ap2Buf[ap2Read];
        const float ap2Write = ap1Out + kAllpassGain * ap2Del;
        const float diffused = ap2Del - kAllpassGain * ap2Write;
        dram_->ap2Buf[ap2Pos_] = flushDenormal(ap2Write);
        if (++ap2Pos_ >= FxRackDram::kAp2BufLen)
            ap2Pos_ = 0;

        // 4-line FDN read + damping + per-line DC estimator removal
        float taps[FxRackDram::kFdnLines];
        float energySum = 0.0f;
        for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
            int pos = fdnPos_[i] - fdnLen_[i];
            if (pos < 0)
                pos += FxRackDram::kFdnBufLen;
            const float raw = dram_->fdnBuf[i][pos];
            fdnLpState_[i] += fdnLpCoeff_ * (raw - fdnLpState_[i]);
            fdnLpState_[i] = flushDenormal(fdnLpState_[i]);
            fdnDcEst_[i] += 0.0005f * (fdnLpState_[i] - fdnDcEst_[i]);
            fdnDcEst_[i] = flushDenormal(fdnDcEst_[i]);
            taps[i] = fdnLpState_[i] - fdnDcEst_[i];
            energySum += fabsf(taps[i]);
        }

        // Stereo decorrelated output taps
        revL = revOutDcL_.process((taps[0] + taps[2] - taps[1] - taps[3]) * 0.35f);
        revR = revOutDcR_.process((taps[0] - taps[2] + taps[1] - taps[3]) * 0.35f);

        // Hadamard orthogonal mix + write-back with DC bleed
        hadamard4(taps);
        const float inject = diffused * 0.5f;
        for (int i = 0; i < FxRackDram::kFdnLines; ++i) {
            const float fb = (taps[i] * reverbFbGain_[i] + inject) * kFdnDcBleed;
            dram_->fdnBuf[i][fdnPos_[i]] = flushDenormal(clampf(fb, -4.0f, 4.0f));
            if (++fdnPos_[i] >= FxRackDram::kFdnBufLen)
                fdnPos_[i] = 0;
        }

        // Track tail energy so reverb auto-idles cleanly after Halyard->Vector/Strata tail ends
        reverbEnergy_ = reverbEnergy_ * 0.999f + (energySum + fabsf(revInRaw)) * 0.001f;
        if (reverbSendTarget_ <= 1.0e-5f && reverbSendSmooth_ <= 1.0e-5f
            && delayToReverbTarget_ <= 1.0e-5f && delayToReverbSmooth_ <= 1.0e-5f
            && reverbEnergy_ < 1.0e-6f) {
            reverbActive_ = false;
        }
    }

    outL = dryL + delayWet + revL * reverbWetSmooth_;
    outR = dryR + delayWet + revR * reverbWetSmooth_;
}

} // namespace three
