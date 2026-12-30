#include "voice_controller.h"

#include "dsp_common.h"

#include <string.h>

namespace three {

static const float kGateRiseVolts = 1.5f;
static const float kGateFallVolts = 1.0f;
static const uint8_t kMidiAccentVelocityThreshold = 100;

VoiceController::VoiceController()
    : sampleRate_(48000.0f),
      midiChannel_(0),
      zeroVoltMidiNote_(48.0f),
      bendRangeSemitones_(2.0f),
      accentThresholdVolts_(2.5f),
      orderCounter_(0),
      activeMidiNote_(-1),
      sustainPedal_(false),
      midiVelocity_(0.78f),
      midiAccentFlag_(false),
      pitchBendTarget_(0.0f),
      pitchBendSmoothed_(0.0f),
      pitchBendCoeff_(0.01f),
      cc1ModWheel_(0.0f),
      pendingMidiTrigger_(false),
      pendingMidiLegato_(false),
      midiGate_(false),
      pendingTriggerNote_(-1),
      midiPulseSamplesRemaining_(0),
      prevHasGateCv_(false),
      cvGateHigh_(false),
      cvGateLatchedOff_(false),
      hardSilencePending_(false),
      lastMidiPitch_(48.0f) {
    memset(noteOrder_, 0, sizeof(noteOrder_));
    memset(noteVelocity_, 0, sizeof(noteVelocity_));
    memset(notePressCount_, 0, sizeof(notePressCount_));
    setSampleRate(48000.0f);
}

void VoiceController::reset(float sampleRate) {
    setSampleRate(sampleRate);
    memset(noteOrder_, 0, sizeof(noteOrder_));
    memset(noteVelocity_, 0, sizeof(noteVelocity_));
    memset(notePressCount_, 0, sizeof(notePressCount_));
    orderCounter_ = 0;
    activeMidiNote_ = -1;
    sustainPedal_ = false;
    midiVelocity_ = 0.78f;
    midiAccentFlag_ = false;
    pitchBendTarget_ = 0.0f;
    pitchBendSmoothed_ = 0.0f;
    cc1ModWheel_ = 0.0f;
    pendingMidiTrigger_ = false;
    pendingMidiLegato_ = false;
    midiGate_ = false;
    pendingTriggerNote_ = -1;
    midiPulseSamplesRemaining_ = 0;
    prevHasGateCv_ = false;
    cvGateHigh_ = false;
    cvGateLatchedOff_ = false;
    hardSilencePending_ = false;
    lastMidiPitch_ = zeroVoltMidiNote_;
}

void VoiceController::setSampleRate(float sampleRate) {
    sampleRate_ = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    pitchBendCoeff_ = tauToCoeff(0.004f, sampleRate_);
}

void VoiceController::setMidiChannel(int channel) {
    const int clamped = (channel < 0) ? 0 : (channel > 16 ? 16 : channel);
    if (clamped != midiChannel_) {
        midiChannel_ = clamped;
        panic(false);
    }
}

void VoiceController::setZeroVoltMidiNote(int midiNote) {
    zeroVoltMidiNote_ = clampf(static_cast<float>(midiNote), 0.0f, 127.0f);
}

void VoiceController::setBendRangeSemitones(float semitones) {
    bendRangeSemitones_ = clampf(semitones, 1.0f, 48.0f);
}

void VoiceController::setAccentThresholdVolts(float volts) {
    accentThresholdVolts_ = clampf(volts, 0.1f, 10.0f);
}

void VoiceController::panic(bool hardSilence) {
    memset(noteOrder_, 0, sizeof(noteOrder_));
    memset(noteVelocity_, 0, sizeof(noteVelocity_));
    memset(notePressCount_, 0, sizeof(notePressCount_));
    orderCounter_ = 0;
    activeMidiNote_ = -1;
    sustainPedal_ = false;
    midiAccentFlag_ = false;
    pitchBendTarget_ = 0.0f;
    pitchBendSmoothed_ = 0.0f;
    cc1ModWheel_ = 0.0f;
    pendingMidiTrigger_ = false;
    pendingMidiLegato_ = false;
    midiGate_ = false;
    pendingTriggerNote_ = -1;
    midiPulseSamplesRemaining_ = 0;
    if (cvGateHigh_) {
        cvGateLatchedOff_ = true;
    }
    if (hardSilence) {
        hardSilencePending_ = true;
    }
}

bool VoiceController::consumeHardSilenceFlag() {
    const bool flag = hardSilencePending_;
    hardSilencePending_ = false;
    return flag;
}

void VoiceController::midiRealtime(uint8_t byte) {
    if (byte == 0xFC) {
        // MIDI Stop: release notes and clear held state
        panic(false);
    } else if (byte == 0xFF) {
        // MIDI System Reset: hard silence
        panic(true);
    }
}

void VoiceController::midiMessage(uint8_t byte0, uint8_t byte1, uint8_t byte2) {
    const int channel = byte0 & 0x0f;
    if (midiChannel_ != 0 && channel != (midiChannel_ - 1))
        return;

    const int status = byte0 & 0xf0;
    switch (status) {
    case 0x90:
        if (byte2 > 0)
            handleNoteOn(byte1 & 0x7f, byte2 & 0x7f);
        else
            handleNoteOff(byte1 & 0x7f);
        break;
    case 0x80:
        handleNoteOff(byte1 & 0x7f);
        break;
    case 0xB0: {
        const uint8_t cc = byte1 & 0x7f;
        const uint8_t val = byte2 & 0x7f;
        if (cc == 1) {
            cc1ModWheel_ = static_cast<float>(val) * (1.0f / 127.0f);
        } else if (cc == 64) {
            const bool down = (val >= 64);
            if (sustainPedal_ && !down) {
                sustainPedal_ = false;
                for (int n = 0; n < 128; ++n) {
                    if (noteOrder_[n] != 0 && notePressCount_[n] == 0)
                        releaseMidiNote(static_cast<uint8_t>(n));
                }
            } else {
                sustainPedal_ = down;
            }
        } else if (cc == 120) {
            panic(true);
        } else if (cc == 123) {
            panic(false);
        }
        break;
    }
    case 0xE0: {
        const int bend = static_cast<int>(byte1 & 0x7f)
            | (static_cast<int>(byte2 & 0x7f) << 7);
        const float norm = (bend >= 8192)
            ? static_cast<float>(bend - 8192) * (1.0f / 8191.0f)
            : static_cast<float>(bend - 8192) * (1.0f / 8192.0f);
        pitchBendTarget_ = clampf(norm, -1.0f, 1.0f);
        break;
    }
    default:
        break;
    }
}

void VoiceController::handleNoteOn(uint8_t note, uint8_t velocity) {
    const bool wasGateHigh = midiGate_;
    if (orderCounter_ == 0xFFFFFFFFu) {
        // Renormalize order counters cleanly if ever saturated
        for (int i = 0; i < 128; ++i) {
            if (noteOrder_[i] != 0)
                noteOrder_[i] = 1;
        }
        orderCounter_ = 1;
    }
    ++orderCounter_;
    noteOrder_[note] = orderCounter_;
    noteVelocity_[note] = velocity;
    if (notePressCount_[note] < 255)
        ++notePressCount_[note];

    activeMidiNote_ = static_cast<int>(note);
    midiVelocity_ = static_cast<float>(velocity) * (1.0f / 127.0f);
    midiAccentFlag_ = (velocity >= kMidiAccentVelocityThreshold);
    midiGate_ = true;
    midiPulseSamplesRemaining_ = 0;

    if (!wasGateHigh) {
        pendingMidiTrigger_ = true;
        pendingMidiLegato_ = false;
        pendingTriggerNote_ = static_cast<int>(note);
    } else {
        if (pendingMidiTrigger_)
            pendingTriggerNote_ = static_cast<int>(note);
        pendingMidiLegato_ = true;
    }
}

void VoiceController::handleNoteOff(uint8_t note) {
    if (notePressCount_[note] == 0)
        return;
    --notePressCount_[note];
    if (notePressCount_[note] == 0 && !sustainPedal_) {
        releaseMidiNote(note);
    }
}

void VoiceController::releaseMidiNote(uint8_t note) {
    noteOrder_[note] = 0;
    noteVelocity_[note] = 0;
    if (activeMidiNote_ != static_cast<int>(note))
        return;

    const int resumed = newestHeldNote();
    if (resumed >= 0) {
        activeMidiNote_ = resumed;
        midiVelocity_ = static_cast<float>(noteVelocity_[resumed]) * (1.0f / 127.0f);
        midiAccentFlag_ = (noteVelocity_[resumed] >= kMidiAccentVelocityThreshold);
        midiGate_ = true;
        pendingMidiLegato_ = true;
    } else {
        activeMidiNote_ = -1;
        midiGate_ = false;
    }
}

int VoiceController::newestHeldNote() const {
    uint32_t bestOrder = 0;
    int bestNote = -1;
    for (int n = 0; n < 128; ++n) {
        if (noteOrder_[n] > bestOrder) {
            bestOrder = noteOrder_[n];
            bestNote = n;
        }
    }
    return bestNote;
}

int VoiceController::heldNoteCount() const {
    int count = 0;
    for (int n = 0; n < 128; ++n) {
        if (noteOrder_[n] != 0)
            ++count;
    }
    return count;
}

void VoiceController::processSample(const CvSample& cv, bool allowMidiLegato, NoteControl& out) {
    pitchBendSmoothed_ += pitchBendCoeff_ * (pitchBendTarget_ - pitchBendSmoothed_);
    const float bendSemis = pitchBendSmoothed_ * bendRangeSemitones_;

    bool gateOut = false;
    bool retriggerOut = false;
    bool legatoOut = false;

    if (cv.hasGateCv) {
        const float v = cv.gateCvVolts;
        const bool nextHigh = cvGateHigh_ ? (v >= kGateFallVolts) : (v > kGateRiseVolts);

        if (!nextHigh) {
            cvGateLatchedOff_ = false;
        }

        const bool effectivePrev = cvGateHigh_ && !cvGateLatchedOff_;
        const bool effectiveNext = nextHigh && !cvGateLatchedOff_;

        if (effectiveNext && !effectivePrev) {
            retriggerOut = true;
        }

        cvGateHigh_ = nextHigh;
        gateOut = effectiveNext;

        // Clear any MIDI trigger flags while CV Gate owns gating
        pendingMidiTrigger_ = false;
        pendingMidiLegato_ = false;
        pendingTriggerNote_ = -1;
        midiPulseSamplesRemaining_ = 0;

        if (cv.hasPitchCv) {
            lastMidiPitch_ = clampf(
                zeroVoltMidiNote_ + cv.pitchCvVolts * 12.0f + bendSemis,
                -24.0f, 144.0f);
        } else {
            const float base = (activeMidiNote_ >= 0)
                ? static_cast<float>(activeMidiNote_)
                : zeroVoltMidiNote_;
            lastMidiPitch_ = clampf(base + bendSemis, -24.0f, 144.0f);
        }
    } else {
        if (prevHasGateCv_) {
            cvGateHigh_ = false;
            cvGateLatchedOff_ = false;
        }

        if (pendingMidiTrigger_) {
            retriggerOut = true;
            gateOut = true;
            pendingMidiTrigger_ = false;
            pendingMidiLegato_ = false;
            if (!midiGate_) {
                // Note On and Note Off both arrived before this step(): emit a brief ~5 ms
                // gate pulse so short triggers get an audible attack, then release cleanly.
                int pulse = static_cast<int>(0.005f * sampleRate_ + 0.5f) - 1;
                if (pulse < 1)
                    pulse = 1;
                midiPulseSamplesRemaining_ = pulse;
            } else {
                midiPulseSamplesRemaining_ = 0;
            }
            if (activeMidiNote_ < 0 && pendingTriggerNote_ >= 0) {
                const float transposeSemis = cv.hasPitchCv ? (cv.pitchCvVolts * 12.0f) : 0.0f;
                lastMidiPitch_ = clampf(
                    static_cast<float>(pendingTriggerNote_) + transposeSemis + bendSemis,
                    -24.0f, 144.0f);
            }
            pendingTriggerNote_ = -1;
        } else if (midiPulseSamplesRemaining_ > 0) {
            gateOut = true;
            --midiPulseSamplesRemaining_;
            pendingMidiLegato_ = false;
        } else {
            gateOut = midiGate_;
            if (pendingMidiLegato_) {
                if (gateOut) {
                    if (allowMidiLegato)
                        legatoOut = true;
                    else
                        retriggerOut = true;
                }
                pendingMidiLegato_ = false;
            }
        }

        if (activeMidiNote_ >= 0) {
            const float transposeSemis = cv.hasPitchCv ? (cv.pitchCvVolts * 12.0f) : 0.0f;
            lastMidiPitch_ = clampf(
                static_cast<float>(activeMidiNote_) + transposeSemis + bendSemis,
                -24.0f, 144.0f);
        } else if (cv.hasPitchCv) {
            lastMidiPitch_ = clampf(
                zeroVoltMidiNote_ + cv.pitchCvVolts * 12.0f + bendSemis,
                -24.0f, 144.0f);
        }
    }
    prevHasGateCv_ = cv.hasGateCv;

    // Accent / Velocity
    float velocityOut = midiVelocity_;
    float accentOut = midiAccentFlag_ ? 1.0f : 0.0f;
    bool accentFlagOut = midiAccentFlag_;
    if (cv.hasAccentCv) {
        const float norm = clampf(cv.accentCvVolts * 0.2f, 0.0f, 1.0f);
        velocityOut = norm;
        accentOut = norm;
        accentFlagOut = (cv.accentCvVolts >= accentThresholdVolts_);
    }

    // Vel/Mod CV lane: external 0..5V (clamped [-1, +1] for bipolar CV) or MIDI fallback
    float modOut = 0.0f;
    if (cv.hasVelModCv) {
        modOut = clampf(cv.velModCvVolts * 0.2f, -1.0f, 1.0f);
    } else {
        modOut = (cc1ModWheel_ > 0.0f) ? cc1ModWheel_ : midiVelocity_;
    }

    out.midiPitch = lastMidiPitch_;
    out.gate = gateOut;
    out.retrigger = retriggerOut;
    out.legatoChange = legatoOut;
    out.velocity = velocityOut;
    out.accent = accentOut;
    out.accentFlag = accentFlagOut;
    out.modCv = modOut;
}

} // namespace three
