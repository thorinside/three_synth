#pragma once

#include <stdint.h>

namespace three {

struct CvSample {
    bool hasPitchCv;
    float pitchCvVolts;
    bool hasGateCv;
    float gateCvVolts;
    bool hasAccentCv;
    float accentCvVolts;
    bool hasVelModCv;
    float velModCvVolts;
};

struct NoteControl {
    float midiPitch;
    float pitchBendSemis;
    bool gate;
    bool retrigger;
    bool legatoChange;
    float velocity;
    float accent;
    bool accentFlag;
    float modCv;
};

class VoiceController {
public:
    VoiceController();

    void reset(float sampleRate);
    void setSampleRate(float sampleRate);

    void setMidiChannel(int channel); // 0 = Omni, 1..16
    void setZeroVoltMidiNote(int midiNote);
    void setBendRangeSemitones(float semitones);
    void setAccentThresholdVolts(float volts);

    void midiMessage(uint8_t byte0, uint8_t byte1, uint8_t byte2);
    void midiRealtime(uint8_t byte);

    // Clears held MIDI state, sustain, pitch bend, and CC1. Soft panics release MIDI-gated
    // notes while leaving CV-held notes sounding; hard panics (CC 120 / System Reset 0xFF)
    // also request immediate silence and latch off an active CV gate until a fresh rise.
    void panic(bool hardSilence);
    bool consumeHardSilenceFlag();

    void processSample(const CvSample& cv, bool allowMidiLegato, NoteControl& out);

    int heldNoteCount() const;
    int activeMidiNote() const { return activeMidiNote_; }
    bool cvGateHigh() const { return cvGateHigh_; }
    bool sustainDown() const { return sustainPedal_; }

private:
    void handleNoteOn(uint8_t note, uint8_t velocity);
    void handleNoteOff(uint8_t note);
    void releaseMidiNote(uint8_t note);
    void releaseSustainedNotes();
    void resumeAfterActiveRelease();
    int newestHeldNote() const;

    float sampleRate_;
    int midiChannel_;
    float zeroVoltMidiNote_;
    float bendRangeSemitones_;
    float accentThresholdVolts_;

    uint32_t noteOrder_[128];
    uint8_t noteVelocity_[128];
    uint8_t notePressCount_[128];
    uint32_t orderCounter_;
    int activeMidiNote_;
    bool sustainPedal_;

    float midiVelocity_;
    bool midiAccentFlag_;
    float pitchBendTarget_;
    float pitchBendSmoothed_;
    float pitchBendCoeff_;
    float cc1ModWheel_;

    // Pending MIDI event flags consumed on next processSample()
    bool pendingMidiTrigger_;
    bool pendingMidiLegato_;
    bool midiGate_;
    int lastMidiNote_;
    int midiPulseSamplesRemaining_;

    // CV Gate state (Schmitt hysteresis > 1.5 V high, < 1.0 V low)
    bool prevHasGateCv_;
    bool cvGateHigh_;
    bool cvGateLatchedOff_; // Set on hard panic while CV gate is held high; clears on gate low

    bool hardSilencePending_;
    float lastMidiPitch_;
};

} // namespace three
