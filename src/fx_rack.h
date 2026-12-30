#pragma once

#include "dsp_common.h"

#include <stdint.h>

namespace three {

// Large delay & FDN reverb buffers placed in req.dram (~748 KiB total).
struct FxRackDram {
    static const int kDelayBufLen = 153600; // 1.6 s @ 96 kHz (600 KiB)
    static const int kPreDelayBufLen = 2048;
    static const int kAp1BufLen = 1024;
    static const int kAp2BufLen = 2048;
    static const int kFdnLines = 4;
    static const int kFdnBufLen = 8192;     // 4 x 8192 floats (128 KiB)

    float delayBuf[kDelayBufLen];
    float preDelayBuf[kPreDelayBufLen];
    float ap1Buf[kAp1BufLen];
    float ap2Buf[kAp2BufLen];
    float fdnBuf[kFdnLines][kFdnBufLen];

    FxRackDram() { clear(); }

    void clear() {
        for (int i = 0; i < kDelayBufLen; ++i)
            delayBuf[i] = 0.0f;
        for (int i = 0; i < kPreDelayBufLen; ++i)
            preDelayBuf[i] = 0.0f;
        for (int i = 0; i < kAp1BufLen; ++i)
            ap1Buf[i] = 0.0f;
        for (int i = 0; i < kAp2BufLen; ++i)
            ap2Buf[i] = 0.0f;
        for (int l = 0; l < kFdnLines; ++l) {
            for (int i = 0; i < kFdnBufLen; ++i)
                fdnBuf[l][i] = 0.0f;
        }
    }
};

struct FxSettings {
    float delayTimeMs;        // 10..1500 ms
    float delayFeedback;      // 0..0.92
    float delayLpHz;          // ~3400-3600 Hz
    float delaySendGain;      // Scales input into delay line
    float delayReturnGain;    // Scales delay output into stereo sum
    float delayToReverbGain;  // Scales delay output into reverb input (Halyard)

    bool updateReverbDecay;   // True when Halyard is active; false preserves tail decay
    float reverbSendGain;     // 1.0 for Halyard, 0.0 for Vector/Strata
    float reverbDecaySec;     // 0.3..9.0 s
    float reverbWetGain;      // Scales reverb stereo return into sum
};

class FxRack {
public:
    FxRack();

    void init(FxRackDram* dram, float sampleRate);
    void setSampleRate(float sampleRate);
    void clear();

    void setSettings(const FxSettings& settings);

    // Process dry stereo sample through shared delay + FDN reverb, returning wet+dry stereo.
    // delayModSec allows Halyard's audio/CV delay-time modulation (+-0.05 s).
    void processSample(float dryL, float dryR, float delayModSec,
                       float& outL, float& outR);

    // Same as processSample(), but accepts an explicit pre-scaled delay send signal
    // (supporting audio-rate/matrix-modulated Echo sends in Vector and Strata).
    void processSampleWithSend(float dryL, float dryR, float delaySendSignal,
                               float delayModSec, float& outL, float& outR);

    bool reverbActive() const { return reverbActive_; }

private:
    void recomputeReverbLengths();
    void recomputeReverbGains();

    FxRackDram* dram_;
    float sampleRate_;

    // Delay state
    int delayWritePos_;
    float delayTimeTargetSamples_;
    float delayTimeSmoothSamples_;
    float delayTimeSmoothCoeff_;
    float delayFbTarget_;
    float delayFbSmooth_;
    float delaySendTarget_;
    float delaySendSmooth_;
    float delayReturnTarget_;
    float delayReturnSmooth_;
    float delayToReverbTarget_;
    float delayToReverbSmooth_;
    float delayLpHz_;
    OnePoleLP delayToneLp_;
    DcBlocker delayLoopDc_;

    // Reverb state
    float reverbSendTarget_;
    float reverbSendSmooth_;
    float reverbWetTarget_;
    float reverbWetSmooth_;
    float reverbDecaySec_;
    float reverbFbGain_[FxRackDram::kFdnLines];
    int preDelayPos_;
    int preDelayLen_;
    int ap1Pos_;
    int ap1Len_;
    int ap2Pos_;
    int ap2Len_;
    int fdnPos_[FxRackDram::kFdnLines];
    int fdnLen_[FxRackDram::kFdnLines];
    float fdnLpState_[FxRackDram::kFdnLines];
    float fdnDcEst_[FxRackDram::kFdnLines];
    float fdnLpCoeff_;
    DcBlocker revInDc_;
    DcBlocker revOutDcL_;
    DcBlocker revOutDcR_;
    bool reverbActive_;
    float reverbEnergy_;

    float paramSmoothCoeff_;
};

} // namespace three
