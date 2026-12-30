#include "dsp_common.h"
#include "fx_rack.h"
#include "voice_controller.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

using namespace three;

static void testMathAndOscillators() {
    // fastSine01 accuracy across a full cycle
    for (int i = 0; i < 1000; ++i) {
        const float p = static_cast<float>(i) / 1000.0f;
        const float approx = fastSine01(p);
        const float exact = sinf(p * kTwoPi);
        assert(fabsf(approx - exact) < 1.0e-4f);
    }

    // fastTanh monotonicity and saturation
    assert(fabsf(fastTanh(0.0f)) < 1.0e-6f);
    assert(fastTanh(10.0f) == 1.0f);
    assert(fastTanh(-10.0f) == -1.0f);
    float prev = -2.0f;
    for (int i = -400; i <= 400; ++i) {
        const float x = static_cast<float>(i) * 0.01f;
        const float y = fastTanh(x);
        assert(y >= prev - 1.0e-6f);
        assert(fabsf(y - tanhf(x)) < 0.01f);
        prev = y;
    }

    // Log parameter round-trip
    const float fMin = 20.0f;
    const float fMax = 18000.0f;
    const int raw2400 = valueToLogParam(2400.0f, 1000, fMin, fMax);
    const float back2400 = logParamToValue(raw2400, 1000, fMin, fMax);
    assert(fabsf(back2400 - 2400.0f) < 15.0f);
    assert(fabsf(logParamToValue(0, 1000, fMin, fMax) - fMin) < 1.0e-3f);
    assert(fabsf(logParamToValue(1000, 1000, fMin, fMax) - fMax) < 1.0f);

    // Band-limited waves produce finite, bounded output
    const float dt = 440.0f / 48000.0f;
    for (int w = 0; w < 4; ++w) {
        float phase = 0.0f;
        float peak = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            const float y = renderWave(static_cast<WaveShape>(w), phase, dt, 0.25f);
            assert(isfinite(y));
            if (fabsf(y) > peak)
                peak = fabsf(y);
            phase += dt;
            if (phase >= 1.0f)
                phase -= 1.0f;
        }
        assert(peak > 0.8f && peak <= 1.5f);
    }

    // Negative phase increments (through-zero FM): polyBlep symmetry, boundedness, and alias suppression
    {
        for (int i = 0; i < 1000; ++i) {
            const float p = static_cast<float>(i) / 1000.0f;
            const float bPos = polyBlep(p, 0.08f);
            const float bNeg = polyBlep(p, -0.08f);
            assert(fabsf(bPos - bNeg) < 1.0e-6f);
        }

        const float negDts[] = { -440.0f / 48000.0f, -3700.0f / 48000.0f, -0.49f, -1.0e-10f };
        for (size_t d = 0; d < sizeof(negDts) / sizeof(negDts[0]); ++d) {
            for (int w = 0; w < 4; ++w) {
                float phase = 0.123f;
                for (int i = 0; i < 2000; ++i) {
                    const float y = renderWave(static_cast<WaveShape>(w), phase, negDts[d], 0.25f);
                    assert(isfinite(y) && fabsf(y) <= 3.1f);
                    phase += negDts[d];
                    if (phase >= 1.0f) {
                        phase -= 1.0f;
                    } else if (phase < 0.0f) {
                        phase += 1.0f;
                        if (phase >= 1.0f)
                            phase = 0.0f;
                    }
                    assert(phase >= 0.0f && phase < 1.0f);
                }
            }
        }

        // Exact-bin DFT check at f = 3700 Hz, fs = 48000 Hz, N = 480:
        // Fundamental is bin 37 (3700 Hz); harmonic 13 (48100 Hz) aliases directly onto bin 1 (100 Hz).
        const int N = 480;
        const float fDt = 3700.0f / 48000.0f;
        auto measureBinMag = [&](WaveShape shape, float stepDt, int bin) -> float {
            double re = 0.0, im = 0.0;
            float phase = 0.0f;
            for (int n = 0; n < N; ++n) {
                const float y = renderWave(shape, phase, stepDt, 0.30f);
                const double ang = 2.0 * 3.14159265358979323846 * static_cast<double>(bin * n)
                    / static_cast<double>(N);
                re += static_cast<double>(y) * cos(ang);
                im -= static_cast<double>(y) * sin(ang);
                phase += stepDt;
                if (phase >= 1.0f) {
                    phase -= 1.0f;
                } else if (phase < 0.0f) {
                    phase += 1.0f;
                    if (phase >= 1.0f)
                        phase = 0.0f;
                }
            }
            return static_cast<float>(sqrt(re * re + im * im));
        };

        const WaveShape blepShapes[2] = { kWaveSaw, kWavePulse };
        for (int s = 0; s < 2; ++s) {
            const float fundPos = measureBinMag(blepShapes[s], fDt, 37);
            const float aliasPos = measureBinMag(blepShapes[s], fDt, 1);
            const float fundNeg = measureBinMag(blepShapes[s], -fDt, 37);
            const float aliasNeg = measureBinMag(blepShapes[s], -fDt, 1);
            assert(fundPos > 100.0f && fundNeg > 100.0f);
            assert(fabsf(fundNeg - fundPos) / fundPos < 0.005f);
            // Without PolyBLEP, bin 1 alias ratio is ~0.077 (saw) / ~0.05-0.09 (pulse);
            // with signed PolyBLEP, both directions match and suppress alias below 0.003.
            assert(aliasPos / fundPos < 0.003f);
            assert(aliasNeg / fundNeg < 0.003f);
            assert(fabsf(aliasNeg - aliasPos) / fundPos < 0.001f);
        }
    }

    // TPT SVF and BiquadFilter remain finite at extreme cutoff/Q across sample rates
    const float rates[] = { 32000.0f, 44100.0f, 48000.0f, 88200.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        TptSvf svf;
        BiquadFilter bq;
        svf.setParams(18000.0f, 24.0f, rates[r]);
        bq.setLowpass(15000.0f, 20.0f, rates[r]);
        Xorshift32 rng(42u + static_cast<uint32_t>(r));
        for (int i = 0; i < 2000; ++i) {
            const float in = rng.nextBipolar() * 0.25f;
            float lp, bp, hp;
            svf.process(in, lp, bp, hp);
            const float bqy = bq.process(in);
            assert(isfinite(lp) && isfinite(bp) && isfinite(hp) && isfinite(bqy));
        }
    }
}

static void testVoiceControllerAutoCvMidiAndPanic() {
    VoiceController vc;
    vc.reset(48000.0f);
    vc.setMidiChannel(0);
    vc.setZeroVoltMidiNote(48);
    vc.setBendRangeSemitones(2.0f);
    vc.setAccentThresholdVolts(2.5f);

    CvSample emptyCv = { false, 0.0f, false, 0.0f, false, 0.0f, false, 0.0f };
    NoteControl nc = {};

    // MIDI Note On -> retrigger + pitch
    vc.midiMessage(0x90, 60, 110);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate);
    assert(nc.retrigger);
    assert(!nc.legatoChange);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f);
    assert(nc.accentFlag); // vel 110 >= 100

    // Overlapping MIDI Note On with allowMidiLegato=true -> legato, no retrigger
    vc.midiMessage(0x90, 64, 80);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate);
    assert(!nc.retrigger);
    assert(nc.legatoChange);
    assert(fabsf(nc.midiPitch - 64.0f) < 0.001f);
    assert(!nc.accentFlag);

    // Overlapping MIDI Note On with allowMidiLegato=false -> retrigger
    vc.midiMessage(0x90, 67, 80);
    vc.processSample(emptyCv, false, nc);
    assert(nc.gate);
    assert(nc.retrigger);
    assert(fabsf(nc.midiPitch - 67.0f) < 0.001f);

    // Last-note priority on Note Off
    vc.midiMessage(0x80, 67, 0);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate);
    assert(nc.legatoChange);
    assert(fabsf(nc.midiPitch - 64.0f) < 0.001f);

    // CC 64 Sustain holds released notes
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x80, 64, 0);
    vc.midiMessage(0x80, 60, 0);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate);
    assert(vc.heldNoteCount() == 2);

    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, true, nc);
    assert(!nc.gate);
    assert(vc.heldNoteCount() == 0);

    // Pitch CV acts as transpose when Gate CV is None
    vc.midiMessage(0x90, 60, 90);
    CvSample transposeCv = { true, 1.0f, false, 0.0f, false, 0.0f, false, 0.0f };
    vc.processSample(transposeCv, true, nc);
    assert(nc.gate);
    assert(fabsf(nc.midiPitch - 72.0f) < 0.001f);

    // MIDI channel filtering
    vc.setMidiChannel(2); // Channel 2 only (0-based 1)
    vc.midiMessage(0x90, 50, 100); // ch 1 ignored
    vc.processSample(emptyCv, true, nc);
    assert(!nc.gate);
    vc.midiMessage(0x91, 50, 100); // ch 2 accepted
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate && fabsf(nc.midiPitch - 50.0f) < 0.001f);

    // CV Gate Schmitt trigger hysteresis (>1.5V rise, <1.0V fall)
    vc.setMidiChannel(0);
    CvSample cv = { true, 1.0f, true, 1.4f, true, 3.0f, true, 2.5f };
    vc.processSample(cv, true, nc);
    assert(!nc.gate); // 1.4V does not trigger rise

    cv.gateCvVolts = 1.6f;
    vc.processSample(cv, true, nc);
    assert(nc.gate && nc.retrigger);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f); // 48 + 1V*12
    assert(nc.accentFlag); // 3.0V >= 2.5V
    assert(fabsf(nc.modCv - 0.5f) < 0.001f);

    // Dead band (1.2V) stays high without retriggering
    cv.gateCvVolts = 1.2f;
    cv.pitchCvVolts = 2.0f;
    vc.processSample(cv, true, nc);
    assert(nc.gate && !nc.retrigger);
    assert(fabsf(nc.midiPitch - 72.0f) < 0.001f);

    // MIDI Note Off cannot release CV-owned gate
    vc.midiMessage(0x90, 40, 100);
    vc.midiMessage(0x80, 40, 0);
    vc.processSample(cv, true, nc);
    assert(nc.gate);

    // Soft panics (CC 123, MIDI Stop 0xFC, MIDI channel change) clear MIDI state
    // (held notes, sustain, pitch bend, CC1) while leaving a CV-held note sounding with no retrigger
    CvSample cvNoVelMod = { true, 2.0f, true, 5.0f, false, 0.0f, false, 0.0f };
    for (int ev = 0; ev < 3; ++ev) {
        vc.setMidiChannel(0);
        // Ensure CV gate is already high at 2V (MIDI 72)
        vc.processSample(cvNoVelMod, true, nc);
        assert(nc.gate && fabsf(nc.midiPitch - 72.0f) < 0.001f);

        // Set held MIDI note, sustain pedal, pitch bend (+2 st), and CC 1 = 127
        vc.midiMessage(0xB0, 64, 127);
        vc.midiMessage(0x90, 55, 64); // vel ~= 0.504
        vc.midiMessage(0xB0, 1, 127); // modCv = 1.0
        vc.midiMessage(0xE0, 0x7F, 0x7F);
        for (int i = 0; i < 2000; ++i)
            vc.processSample(cvNoVelMod, true, nc);
        assert(vc.heldNoteCount() == 1 && vc.sustainDown());
        assert(fabsf(nc.midiPitch - 74.0f) < 0.05f);
        assert(fabsf(nc.modCv - 1.0f) < 0.001f);

        if (ev == 0)
            vc.midiMessage(0xB0, 123, 0);
        else if (ev == 1)
            vc.midiRealtime(0xFC);
        else
            vc.setMidiChannel(2);

        assert(!vc.consumeHardSilenceFlag());
        vc.processSample(cvNoVelMod, true, nc);
        assert(nc.gate && !nc.retrigger);
        assert(vc.heldNoteCount() == 0 && !vc.sustainDown());
        assert(fabsf(nc.midiPitch - 72.0f) < 0.001f); // bend cleared, CV pitch intact
        assert(nc.modCv < 0.6f); // CC 1 cleared back to midiVelocity_ fallback
    }
    vc.setMidiChannel(0);

    // Hard panics (CC 120 and System Reset 0xFF) silence immediately and latch CV gate off until fresh edge
    for (int hp = 0; hp < 2; ++hp) {
        cv.gateCvVolts = 5.0f;
        vc.processSample(cv, true, nc);
        assert(nc.gate);

        if (hp == 0)
            vc.midiMessage(0xB0, 120, 0);
        else
            vc.midiRealtime(0xFF);
        assert(vc.consumeHardSilenceFlag());
        assert(!vc.consumeHardSilenceFlag());

        vc.processSample(cv, true, nc);
        assert(!nc.gate);

        // Still latched off while gate stays high
        cv.gateCvVolts = 5.0f;
        vc.processSample(cv, true, nc);
        assert(!nc.gate);

        // Drops below 1.0V then rises >1.5V -> fresh edge triggers again
        cv.gateCvVolts = 0.5f;
        vc.processSample(cv, true, nc);
        assert(!nc.gate);
        cv.gateCvVolts = 2.0f;
        vc.processSample(cv, true, nc);
        assert(nc.gate && nc.retrigger);
    }

    // With Gate CV = None, CC 123, MIDI Stop 0xFC, and MIDI channel change all release MIDI notes
    for (int ev = 0; ev < 3; ++ev) {
        vc.reset(48000.0f);
        vc.midiMessage(0xB0, 64, 127);
        vc.midiMessage(0x90, 60, 64);
        vc.midiMessage(0xB0, 1, 127);
        vc.midiMessage(0xE0, 0x7F, 0x7F);
        for (int i = 0; i < 2000; ++i)
            vc.processSample(emptyCv, true, nc);
        assert(nc.gate && vc.heldNoteCount() == 1 && vc.sustainDown());
        assert(fabsf(nc.midiPitch - 62.0f) < 0.05f);
        assert(fabsf(nc.modCv - 1.0f) < 0.001f);

        if (ev == 0)
            vc.midiMessage(0xB0, 123, 0);
        else if (ev == 1)
            vc.midiRealtime(0xFC);
        else
            vc.setMidiChannel(3);

        assert(!vc.consumeHardSilenceFlag());
        vc.processSample(emptyCv, true, nc);
        assert(!nc.gate && !nc.retrigger);
        assert(vc.heldNoteCount() == 0 && !vc.sustainDown());
        assert(fabsf(nc.midiPitch - 60.0f) < 0.001f);
        assert(nc.modCv < 0.6f);
    }
    vc.setMidiChannel(0);

    // Pitch bend tracking in NoteControl::pitchBendSemis (both CV and MIDI modes, including clamps)
    {
        vc.reset(48000.0f);
        vc.setZeroVoltMidiNote(48);
        vc.setBendRangeSemitones(12.0f);
        vc.midiMessage(0x90, 60, 90);
        vc.midiMessage(0xE0, 0x7F, 0x7F); // +12 st
        for (int i = 0; i < 2000; ++i)
            vc.processSample(emptyCv, true, nc);
        assert(fabsf(nc.midiPitch - 72.0f) < 0.05f);
        assert(fabsf((nc.midiPitch - nc.pitchBendSemis) - 60.0f) < 1.0e-4f);

        // CV mode with Pitch Bend
        CvSample bendCv = { true, 0.0f, true, 5.0f, false, 0.0f, false, 0.0f };
        vc.processSample(bendCv, true, nc);
        assert(fabsf(nc.midiPitch - 60.0f) < 0.05f);
        assert(fabsf((nc.midiPitch - nc.pitchBendSemis) - 48.0f) < 1.0e-4f);

        // Extreme high Pitch CV at upper clamp (+144): unbent pitch stays independent of bend
        bendCv.pitchCvVolts = 8.0f; // 48 + 96 = 144
        vc.processSample(bendCv, true, nc);
        assert(fabsf(nc.midiPitch - 144.0f) < 1.0e-4f);
        assert(fabsf((nc.midiPitch - nc.pitchBendSemis) - 144.0f) < 1.0e-4f);

        // Soft panic clears pitchBendSemis cleanly while CV gate stays high
        bendCv.pitchCvVolts = 0.0f;
        vc.midiMessage(0xB0, 123, 0);
        vc.processSample(bendCv, true, nc);
        assert(nc.gate && fabsf(nc.pitchBendSemis) < 1.0e-5f);
        assert(fabsf(nc.midiPitch - 48.0f) < 1.0e-4f);
    }

    // Same-block MIDI Note On + Note Off emits a short gate pulse (at the note's pitch) and releases
    vc.reset(48000.0f);
    vc.midiMessage(0x90, 62, 110);
    vc.midiMessage(0x80, 62, 0);
    vc.processSample(emptyCv, true, nc);
    assert(nc.retrigger && nc.gate);
    assert(fabsf(nc.midiPitch - 62.0f) < 0.001f);
    int highSamples = 1;
    for (int i = 0; i < 400; ++i) {
        vc.processSample(emptyCv, true, nc);
        assert(!nc.retrigger);
        if (nc.gate)
            ++highSamples;
    }
    assert(highSamples >= 200 && highSamples <= 260); // ~5 ms at 48 kHz
    assert(!nc.gate);

    // Same-block Note Off then Note On retriggers cleanly and stays gated
    vc.midiMessage(0x90, 60, 100);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate && nc.retrigger);
    vc.midiMessage(0x80, 60, 0);
    vc.midiMessage(0x90, 65, 100);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate && nc.retrigger);
    assert(fabsf(nc.midiPitch - 65.0f) < 0.001f);

    // Overlapping Note On + releasing all notes before step() with allowMidiLegato=false never sticks
    vc.midiMessage(0x90, 69, 100);
    vc.midiMessage(0x80, 69, 0);
    vc.midiMessage(0x80, 65, 0);
    vc.processSample(emptyCv, false, nc);
    assert(!nc.gate && !nc.retrigger);

    // Pitch CV transpose + release tail & CV Gate with Pitch CV = None pitch latching
    vc.reset(48000.0f);
    vc.setZeroVoltMidiNote(48);
    // Before any MIDI note: falls back to 0V Note (+ Pitch CV when assigned)
    CvSample pitchOnly = { true, 1.0f, false, 0.0f, false, 0.0f, false, 0.0f };
    vc.processSample(pitchOnly, true, nc);
    assert(!nc.gate);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f); // 48 + 12

    CvSample gateOnly = { false, 0.0f, true, 5.0f, false, 0.0f, false, 0.0f };
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate);
    assert(fabsf(nc.midiPitch - 48.0f) < 0.001f); // 0V Note before any MIDI note

    // MIDI note 72 played then released while CV Gate stays high and Pitch CV is None -> latches 72
    vc.midiMessage(0x90, 72, 100);
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate && fabsf(nc.midiPitch - 72.0f) < 0.001f);
    vc.midiMessage(0x80, 72, 0);
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate && fabsf(nc.midiPitch - 72.0f) < 0.001f);

    // Gate CV = None, Pitch CV assigned (0 V and +0.5 V): releasing last MIDI note keeps note + transpose
    vc.reset(48000.0f);
    vc.setZeroVoltMidiNote(48);
    vc.midiMessage(0x90, 72, 100);
    pitchOnly.pitchCvVolts = 0.0f;
    vc.processSample(pitchOnly, true, nc);
    assert(nc.gate && fabsf(nc.midiPitch - 72.0f) < 0.001f);
    vc.midiMessage(0x80, 72, 0);
    vc.processSample(pitchOnly, true, nc);
    assert(!nc.gate && fabsf(nc.midiPitch - 72.0f) < 0.001f);
    pitchOnly.pitchCvVolts = 0.5f; // +6 semitones transpose during release
    vc.processSample(pitchOnly, true, nc);
    assert(!nc.gate && fabsf(nc.midiPitch - 78.0f) < 0.001f);
}

static void testSustainPedalBatchRelease() {
    VoiceController vc;
    CvSample emptyCv = { false, 0.0f, false, 0.0f, false, 0.0f, false, 0.0f };
    NoteControl nc = {};

    // 1. Descending notes while sustain held, all keys released -> pedal-up keeps sounding note
    //    pitch, velocity, accent, and MIDI fallback modCv (accented -> unaccented).
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 64, 120);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 64, 0);
    vc.midiMessage(0x90, 60, 50);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 60, 0);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate);
    assert(vc.heldNoteCount() == 2);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);

    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, true, nc);
    assert(!nc.gate && !nc.retrigger && !nc.legatoChange);
    assert(vc.heldNoteCount() == 0);
    assert(vc.activeMidiNote() == -1);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (50.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.modCv - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);

    // 2. Descending wide interval (72 vel=40 -> 48 vel=115, unaccented -> accented)
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 72, 40);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 72, 0);
    vc.midiMessage(0x90, 48, 115);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 48, 0);
    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, true, nc);
    assert(!nc.gate && !nc.retrigger && !nc.legatoChange);
    assert(vc.heldNoteCount() == 0);
    assert(fabsf(nc.midiPitch - 48.0f) < 0.001f);
    assert(fabsf(nc.velocity - (115.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (115.0f / 127.0f)) < 1.0e-5f);
    assert(nc.accentFlag);

    // 3. Ascending notes (60 vel=120 -> 64 vel=50) -> pedal-up keeps 64, vel=50, unaccented
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 60, 120);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 60, 0);
    vc.midiMessage(0x90, 64, 50);
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 64, 0);
    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, true, nc);
    assert(!nc.gate && !nc.retrigger && !nc.legatoChange);
    assert(vc.heldNoteCount() == 0);
    assert(fabsf(nc.midiPitch - 64.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);

    // 4. Multiple keys still physically held alongside pedal-held notes -> resumes newest
    //    physically held key directly without passing through released pedal-held notes.
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 72, 120); // pedal-held
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 72, 0);
    vc.midiMessage(0x90, 60, 40);  // physically held (older)
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x90, 67, 110); // physically held (newest)
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x90, 64, 115); // pedal-held (newer than 67, higher than 48)
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 64, 0);
    vc.midiMessage(0x90, 48, 50);  // pedal-held (sounding)
    vc.processSample(emptyCv, true, nc);
    vc.midiMessage(0x80, 48, 0);
    assert(vc.heldNoteCount() == 5);
    assert(vc.activeMidiNote() == 48);

    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, true, nc);
    assert(nc.gate && !nc.retrigger && nc.legatoChange);
    assert(vc.heldNoteCount() == 2);
    assert(vc.activeMidiNote() == 67);
    assert(fabsf(nc.midiPitch - 67.0f) < 0.001f);
    assert(fabsf(nc.velocity - (110.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (110.0f / 127.0f)) < 1.0e-5f);
    assert(nc.accentFlag);

    // 5. Same held-key resume with allowMidiLegato=false (Halyard Legato Off) retriggers
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 65, 105); // physically held
    vc.processSample(emptyCv, false, nc);
    vc.midiMessage(0x90, 60, 50);  // pedal-held sounding note
    vc.processSample(emptyCv, false, nc);
    vc.midiMessage(0x80, 60, 0);
    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, false, nc);
    assert(nc.gate && nc.retrigger && !nc.legatoChange);
    assert(vc.activeMidiNote() == 65);
    assert(fabsf(nc.midiPitch - 65.0f) < 0.001f);
    assert(nc.accentFlag);

    // 6. Sounding key itself is still physically held while older note is pedal-held ->
    //    lifting sustain does not retrigger or disturb sounding note.
    vc.reset(48000.0f);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 72, 120);
    vc.processSample(emptyCv, false, nc);
    vc.midiMessage(0x80, 72, 0);
    vc.midiMessage(0x90, 60, 50);
    vc.processSample(emptyCv, false, nc);
    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(emptyCv, false, nc);
    assert(nc.gate && !nc.retrigger && !nc.legatoChange);
    assert(vc.heldNoteCount() == 1);
    assert(vc.activeMidiNote() == 60);
    assert(fabsf(nc.midiPitch - 60.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);

    // 7. Gate CV assigned + Pitch CV = None: latched pitch & vel/accent after pedal-up
    //    belong to the last sounding MIDI note, including across subsequent CV Gate retriggers.
    vc.reset(48000.0f);
    CvSample gateOnly = { false, 0.0f, true, 5.0f, false, 0.0f, false, 0.0f };
    vc.processSample(gateOnly, true, nc);
    vc.midiMessage(0xB0, 64, 127);
    vc.midiMessage(0x90, 72, 120);
    vc.midiMessage(0x80, 72, 0);
    vc.midiMessage(0x90, 48, 50);
    vc.midiMessage(0x80, 48, 0);
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate && fabsf(nc.midiPitch - 48.0f) < 0.001f);

    vc.midiMessage(0xB0, 64, 0);
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate);
    assert(vc.heldNoteCount() == 0);
    assert(fabsf(nc.midiPitch - 48.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(fabsf(nc.accent - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);

    gateOnly.gateCvVolts = 0.0f;
    vc.processSample(gateOnly, true, nc);
    assert(!nc.gate && fabsf(nc.midiPitch - 48.0f) < 0.001f);
    gateOnly.gateCvVolts = 5.0f;
    vc.processSample(gateOnly, true, nc);
    assert(nc.gate && nc.retrigger && fabsf(nc.midiPitch - 48.0f) < 0.001f);
    assert(fabsf(nc.velocity - (50.0f / 127.0f)) < 1.0e-5f);
    assert(!nc.accentFlag);
}

static void testFxRackDelayAndReverbStability() {
    FxRackDram* dram = static_cast<FxRackDram*>(calloc(1, sizeof(FxRackDram)));
    assert(dram != nullptr);
    FxRack fx;

    const float rates[] = { 32000.0f, 48000.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        const float sr = rates[r];
        fx.init(dram, sr);

        FxSettings s = {};
        s.delayTimeMs = 150.0f;
        s.delayFeedback = 0.92f; // max feedback
        s.delayLpHz = 3600.0f;
        s.delaySendGain = 1.0f;
        s.delayReturnGain = 0.85f;
        s.delayToReverbGain = 0.5f;
        s.updateReverbDecay = true;
        s.reverbSendGain = 1.0f;
        s.reverbDecaySec = 4.0f;
        s.reverbWetGain = 0.8f;
        fx.setSettings(s);

        // Feed an impulse + DC bias into FX and verify bounded output and DC rejection
        float maxAbs = 0.0f;
        float tailDcSum = 0.0f;
        const int totalSamples = static_cast<int>(sr * 2.0f);
        for (int i = 0; i < totalSamples; ++i) {
            const float in = (i < 64) ? 0.8f : 0.0f;
            float oL = 0.0f, oR = 0.0f;
            fx.processSample(in, in, 0.0f, oL, oR);
            assert(isfinite(oL) && isfinite(oR));
            if (fabsf(oL) > maxAbs)
                maxAbs = fabsf(oL);
            if (fabsf(oR) > maxAbs)
                maxAbs = fabsf(oR);
            if (i >= totalSamples - 4096)
                tailDcSum += oL;
        }
        assert(maxAbs > 0.2f && maxAbs < 10.0f);
        assert(fabsf(tailDcSum / 4096.0f) < 0.05f);
        assert(fx.reverbActive());
    }

    // Verify reverb tail bridging and auto-idle when switching to Vector/Strata (reverbSend=0)
    fx.init(dram, 48000.0f);
    FxSettings halyard = {};
    halyard.delayTimeMs = 120.0f;
    halyard.delayFeedback = 0.2f;
    halyard.delayLpHz = 3600.0f;
    halyard.delaySendGain = 0.2f;
    halyard.delayReturnGain = 0.2f;
    halyard.delayToReverbGain = 0.2f;
    halyard.updateReverbDecay = true;
    halyard.reverbSendGain = 1.0f;
    halyard.reverbDecaySec = 0.4f;
    halyard.reverbWetGain = 1.0f;
    fx.setSettings(halyard);

    for (int i = 0; i < 480; ++i) {
        float oL, oR;
        fx.processSample((i < 32) ? 0.9f : 0.0f, (i < 32) ? 0.9f : 0.0f, 0.0f, oL, oR);
    }
    assert(fx.reverbActive());

    // Switch to Vector: reverb send becomes 0, updateReverbDecay=false
    FxSettings vec = halyard;
    vec.delayToReverbGain = 0.0f;
    vec.updateReverbDecay = false;
    vec.reverbSendGain = 0.0f;
    fx.setSettings(vec);

    // Tail should still be audible immediately after switch
    float bridgePeak = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        float oL, oR;
        fx.processSample(0.0f, 0.0f, 0.0f, oL, oR);
        if (fabsf(oL) > bridgePeak)
            bridgePeak = fabsf(oL);
    }
    assert(bridgePeak > 0.01f);

    // After sufficient silence (~3 seconds for 0.4s RT60), reverb auto-idles
    for (int i = 0; i < 160000; ++i) {
        float oL, oR;
        fx.processSample(0.0f, 0.0f, 0.0f, oL, oR);
    }
    assert(!fx.reverbActive());

    free(dram);
}

int main() {
    testMathAndOscillators();
    testVoiceControllerAutoCvMidiAndPanic();
    testSustainPedalBatchRelease();
    testFxRackDelayAndReverbStability();
    puts("core_dsp_test: all tests passed");
    return 0;
}
