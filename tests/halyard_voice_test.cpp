#include "halyard_voice.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

using namespace three;

static void testRingNormalizationAndBellFoundry() {
    HalyardVoice voice;
    const float sr = 48000.0f;
    voice.reset(sr);

    // Default unpatched: Ring A = VCO1, Ring B = VCO2
    HalyardParams p;
    p.o1Wave = 3; // Sine
    p.o2Wave = 3; // Sine
    p.o2Semi = 7;
    p.mixVco1 = 0.0f;
    p.mixVco2 = 0.0f;
    p.mixRing = 1.0f;
    p.cutoffHz = 12000.0f;
    p.resonance = 0.0f;
    p.drive = 0.0f;
    p.e2Sustain = 1.0f;
    voice.setParams(p);
    assert(!voice.hasRingARoute() && !voice.hasRingBRoute());

    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    float unpatchedRingPeak = 0.0f;
    for (int i = 0; i < 2400; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
        if (fabsf(voice.lastRingOut()) > unpatchedRingPeak)
            unpatchedRingPeak = fabsf(voice.lastRingOut());
    }
    assert(unpatchedRingPeak > 0.5f);

    // Patching ra with depth 0 mutes VCO1 default feed -> ring output becomes 0
    p.routes[0] = { 9, 5, 0 }; // Env1 -> ra at 0% (still claims ra normalization)
    voice.setParams(p);
    assert(voice.hasRingARoute());
    voice.reset(sr);
    voice.setParams(p);
    nc.retrigger = true;
    float mutedRingPeak = 0.0f;
    for (int i = 0; i < 1200; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
        if (fabsf(voice.lastRingOut()) > mutedRingPeak)
            mutedRingPeak = fabsf(voice.lastRingOut());
    }
    assert(mutedRingPeak < 1.0e-5f);

    // Bell Foundry patch: vco2->ra, env1->rb, ring->fm1 (linear FM!), rnd->pan
    HalyardParams bell;
    bell.o1Wave = 3;
    bell.o2Wave = 3;
    bell.o2Oct = 3;
    bell.o2Semi = 7;
    bell.o2Fine = 11.0f;
    bell.mixVco1 = 0.8f;
    bell.drive = 0.0f;
    bell.cutoffHz = 9500.0f;
    bell.resonance = 0.0f;
    bell.filterEnv = 0.0f;
    bell.keyTrack = 0.0f;
    bell.e1DecaySec = 1.1f;
    bell.e1Sustain = 0.0f;
    bell.e2AttackSec = 0.002f;
    bell.e2DecaySec = 2.4f;
    bell.e2Sustain = 0.0f;
    bell.trim = 1.2f;
    bell.routes[0] = { 2, 5, 100 };  // vco2 -> ra
    bell.routes[1] = { 9, 6, 100 };  // env1 -> rb
    bell.routes[2] = { 5, 1, 72 };   // ring -> fm1 (linear FM!)
    bell.routes[3] = { 8, 11, 65 };  // rnd -> pan
    voice.reset(sr);
    voice.setParams(bell);

    nc = {};
    nc.midiPitch = 74.0f; // D5
    nc.gate = true;
    nc.retrigger = true;
    float peakL = 0.0f, peakR = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
        assert(isfinite(o.dryL) && isfinite(o.dryR) && isfinite(o.delayModSec));
        if (fabsf(o.dryL) > peakL)
            peakL = fabsf(o.dryL);
        if (fabsf(o.dryR) > peakR)
            peakR = fabsf(o.dryR);
    }
    assert(peakL > 0.05f && peakR > 0.05f);
    // Random pan != 0 -> stereo L and R levels differ
    assert(fabsf(peakL - peakR) > 0.01f);
}

static void testFourFilterModesAndMaxQStability() {
    HalyardVoice voice;
    const float rates[] = { 32000.0f, 44100.0f, 48000.0f, 88200.0f, 96000.0f };

    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        for (int mode = 0; mode < 4; ++mode) {
            HalyardParams p;
            p.o1Wave = 1; // Saw
            p.o2Wave = 2; // Pulse
            p.mixVco1 = 0.8f;
            p.mixVco2 = 0.5f;
            p.mixNoise = 0.2f;
            p.drive = 1.0f;
            p.filterMode = mode;
            p.cutoffHz = 900.0f;
            p.resonance = 1.0f; // Max resonance
            p.filterEnv = 1.0f;
            p.e2Sustain = 0.8f;
            // Cyclic vcf -> mix & vcf -> cut feedback stress test
            p.routes[0] = { 15, 7, 100 }; // vcf -> mix
            p.routes[1] = { 15, 8, 50 };  // vcf -> cut
            p.routes[2] = { 15, 9, 100 }; // vcf -> res

            voice.reset(rates[r]);
            voice.setParams(p);

            NoteControl nc = {};
            nc.midiPitch = 48.0f;
            nc.gate = true;
            nc.retrigger = true;
            float peak = 0.0f;
            for (int i = 0; i < 3000; ++i) {
                HalyardVoiceOutput o;
                voice.processSample(nc, o);
                nc.retrigger = false;
                assert(isfinite(o.dryL) && isfinite(o.dryR));
                const float m = fabsf(o.dryL) > fabsf(o.dryR) ? fabsf(o.dryL) : fabsf(o.dryR);
                if (m > peak)
                    peak = m;
            }
            assert(peak > 0.01f && peak < 10.0f);
        }
    }
}

static void testEnvelopesPinContinuityAndAccentScaling() {
    HalyardEnv env;
    const float sr = 48000.0f;

    // Trigger with peak 0.6, attack 20 ms -> after 10 ms should be ~0.3
    env.noteOn(0.6f, 0.02f, 0.2f, 0.5f, sr);
    float v = 0.0f;
    for (int i = 0; i < 480; ++i)
        v = env.process();
    assert(fabsf(v - 0.3f) < 0.02f);

    // Retrigger mid-attack: must pin continuously at ~0.3 (no jump to 0!)
    const float beforeRetrig = v;
    env.noteOn(1.0f, 0.02f, 0.2f, 0.5f, sr);
    const float firstAfterRetrig = env.process();
    assert(fabsf(firstAfterRetrig - beforeRetrig) < 0.01f);

    // Accent scaling on HalyardVoice: non-accented E2 peaks at 1 - 0.45*acc, accented peaks at 1.0
    HalyardVoice voice;
    HalyardParams p;
    p.accentAmt = 1.0f;
    p.e2AttackSec = 0.002f;
    p.e2DecaySec = 2.0f;
    p.e2Sustain = 1.0f;
    voice.reset(sr);
    voice.setParams(p);

    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    nc.accent = 0.4f;
    nc.accentFlag = false;
    for (int i = 0; i < 300; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
    }
    assert(fabsf(voice.env2Value() - 0.55f) < 0.03f);

    nc.retrigger = true;
    nc.accent = 0.4f;
    nc.accentFlag = true;
    for (int i = 0; i < 300; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
    }
    assert(fabsf(voice.env2Value() - 1.0f) < 0.03f);
}

static void testSquaredTaperAndDelayMod() {
    HalyardVoice voice;
    const float sr = 48000.0f;
    HalyardParams p;
    // Patch Gate (12) -> Delay time (14) at +50% -> squared taper = 0.25 * 0.05 = 0.0125 s
    p.routes[0] = { 12, 14, 50 };
    voice.reset(sr);
    voice.setParams(p);

    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    HalyardVoiceOutput o = {};
    voice.processSample(nc, o);
    assert(fabsf(o.delayModSec - 0.0125f) < 1.0e-5f);

    // Negative depth -50% -> -0.0125 s
    p.routes[0] = { 12, 14, -50 };
    voice.setParams(p);
    voice.processSample(nc, o);
    assert(fabsf(o.delayModSec - (-0.0125f)) < 1.0e-5f);

    // Soft-knee output limiter bounds extreme input cleanly
    assert(fabsf(HalyardVoice::applyOutputLimiter(0.5f) - 0.5f) < 1.0e-6f);
    assert(fabsf(HalyardVoice::applyOutputLimiter(10.0f)) <= 0.991f);
}

static void testHeldGateGlideAndPitchBend() {
    HalyardVoice voice;
    const float sr = 48000.0f;
    HalyardParams p;
    p.o1Wave = 3; // Sine
    p.mixVco1 = 1.0f;
    p.cutoffHz = 12000.0f;
    p.resonance = 0.0f;
    p.drive = 0.0f;
    p.glideSec = 0.100f; // 100 ms glide
    p.legato = true;
    p.e2AttackSec = 0.002f;
    p.e2DecaySec = 0.040f;
    p.e2Sustain = 0.4f;
    voice.reset(sr);
    voice.setParams(p);

    // Trigger MIDI 48 (-1200 ct around C4) and let E2 settle at sustain (0.4)
    NoteControl nc = {};
    nc.midiPitch = 48.0f;
    nc.gate = true;
    nc.retrigger = true;
    nc.accent = 1.0f;
    nc.accentFlag = true;
    for (int i = 0; i < 9600; ++i) { // 200 ms
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
    }
    assert(fabsf(voice.pitchCents() - (-1200.0f)) < 0.1f);
    assert(fabsf(voice.env2Value() - 0.4f) < 0.02f);

    // Step pitch to MIDI 60 (0 ct) while gate stays high (no retrigger, no legatoChange)
    nc.midiPitch = 60.0f;
    float maxEnvDuringStep = 0.0f;
    for (int i = 0; i < 1200; ++i) { // 25 ms mid-glide
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        if (voice.env2Value() > maxEnvDuringStep)
            maxEnvDuringStep = voice.env2Value();
    }
    // Must be smoothly mid-glide (not snapped, not stuck at -1200) and no envelope retrigger
    assert(voice.pitchCents() > -1000.0f && voice.pitchCents() < -100.0f);
    assert(maxEnvDuringStep < 0.45f);

    // After another 475 ms (500 ms total), must converge within 0.5 cent of target
    for (int i = 0; i < 22800; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        if (voice.env2Value() > maxEnvDuringStep)
            maxEnvDuringStep = voice.env2Value();
    }
    assert(fabsf(voice.pitchCents() - 0.0f) < 0.5f);
    assert(maxEnvDuringStep < 0.45f);

    // Legato change to MIDI 67 (+700 ct), then pitch bend +200 ct arrives 30 ms into the glide
    nc.midiPitch = 67.0f;
    nc.legatoChange = true;
    for (int i = 0; i < 1440; ++i) { // 30 ms
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.legatoChange = false;
    }
    assert(voice.pitchCents() > 100.0f && voice.pitchCents() < 650.0f);

    nc.midiPitch = 69.0f; // +2 st bend arriving mid-legato-glide
    for (int i = 0; i < 24000; ++i) { // 500 ms
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(fabsf(voice.pitchCents() - 900.0f) < 0.5f);
}

static void testDetachedLateAndSettlingPitchCv() {
    const float rates[] = { 48000.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        const float sr = rates[r];
        const int srScale = static_cast<int>(sr / 48000.0f + 0.5f);

        HalyardVoice voice;
        HalyardParams p;
        p.glideSec = 0.090f; // 90 ms (Long Solo)
        p.legato = true;

        // 1. Late Pitch CV (0.5 ms after gate rise) snaps within onset window
        voice.reset(sr);
        voice.setParams(p);
        NoteControl nc = {};
        nc.midiPitch = 60.0f; // 0 ct
        nc.gate = true;
        nc.retrigger = true;
        HalyardVoiceOutput o;
        for (int i = 0; i < 2400 * srScale; ++i) {
            voice.processSample(nc, o);
            nc.retrigger = false;
        }
        nc.gate = false;
        for (int i = 0; i < 2400 * srScale; ++i)
            voice.processSample(nc, o);

        const int delaySamples = 24 * srScale;
        nc.gate = true;
        nc.retrigger = true;
        for (int i = 0; i < 480 * srScale; ++i) { // 10 ms
            nc.midiPitch = (i >= delaySamples) ? 72.0f : 60.0f;
            voice.processSample(nc, o);
            nc.retrigger = false;
        }
        assert(fabsf(voice.pitchCents() - 1200.0f) < 1.0f);

        // Held-gate step after onset window still glides at 90 ms
        nc.midiPitch = 84.0f; // +2400 ct
        for (int i = 0; i < 960 * srScale; ++i) // 20 ms
            voice.processSample(nc, o);
        assert(voice.pitchCents() > 1400.0f && voice.pitchCents() < 2100.0f);

        // 2. Shared 50 us one-pole settle on both Pitch CV and Gate CV
        voice.reset(sr);
        voice.setParams(p);
        const float rcCoeff = 1.0f - expf(-1.0f / (50.0e-6f * sr));
        float filtPitchV = 1.0f;
        float filtGateV = 5.0f;
        bool gateHigh = false;
        for (int i = 0; i < 2400 * srScale; ++i) {
            filtPitchV += rcCoeff * (1.0f - filtPitchV);
            filtGateV += rcCoeff * (5.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, o);
        }
        for (int i = 0; i < 2400 * srScale; ++i) {
            filtPitchV += rcCoeff * (1.0f - filtPitchV);
            filtGateV += rcCoeff * (0.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, o);
        }
        for (int i = 0; i < 480 * srScale; ++i) { // 10 ms
            filtPitchV += rcCoeff * (2.0f - filtPitchV);
            filtGateV += rcCoeff * (5.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, o);
        }
        assert(fabsf(voice.pitchCents() - 1200.0f) < 1.0f);

        // 3. H: Legato Off still glides every detached note by design
        p.legato = false;
        voice.reset(sr);
        voice.setParams(p);
        nc = {};
        nc.midiPitch = 60.0f;
        nc.gate = true;
        nc.retrigger = true;
        for (int i = 0; i < 24000 * srScale; ++i) {
            voice.processSample(nc, o);
            nc.retrigger = false;
        }
        nc.gate = false;
        for (int i = 0; i < 2400 * srScale; ++i)
            voice.processSample(nc, o);
        nc.midiPitch = 72.0f;
        nc.gate = true;
        nc.retrigger = true;
        for (int i = 0; i < 960 * srScale; ++i) { // 20 ms into 90 ms glide
            voice.processSample(nc, o);
            nc.retrigger = false;
        }
        assert(voice.pitchCents() > 200.0f && voice.pitchCents() < 900.0f);
    }
}

static void testSyncOnActivateSustainAndDecay() {
    HalyardVoice voice;
    const float sr = 48000.0f;

    NoteControl nc = {};
    nc.midiPitch = 48.0f;
    nc.gate = true;
    nc.accent = 1.0f;
    nc.accentFlag = true;

    // 1. E2 Sustain = 0% with fast decay (50 ms) vs slow decay (2.0 s)
    HalyardParams fast;
    fast.e1Sustain = 0.0f;
    fast.e1DecaySec = 0.05f;
    fast.e2Sustain = 0.0f;
    fast.e2DecaySec = 0.05f;
    voice.reset(sr);
    voice.setParams(fast);
    voice.syncOnActivate(nc);
    assert(fabsf(voice.env2Value() - 0.2f) < 1.0e-5f);
    for (int i = 0; i < 4800; ++i) { // 100 ms (~6 tau)
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(voice.env2Value() < 0.002f);

    HalyardParams slow = fast;
    slow.e2DecaySec = 2.0f; // tau = 667 ms
    voice.reset(sr);
    voice.setParams(slow);
    voice.syncOnActivate(nc);
    for (int i = 0; i < 4800; ++i) { // 100 ms -> ~0.2 * exp(-0.15) ~= 0.172
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(voice.env2Value() > 0.15f && voice.env2Value() < 0.19f);
    for (int i = 0; i < 480000; ++i) { // 10 s (~15 tau)
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(voice.env2Value() < 1.0e-4f);

    // 2. E2 Sustain = 10% (below 20% floor) decays from 0.2 down to 0.10
    HalyardParams lowSus = fast;
    lowSus.e2Sustain = 0.10f;
    voice.reset(sr);
    voice.setParams(lowSus);
    voice.syncOnActivate(nc);
    for (int i = 0; i < 9600; ++i) { // 200 ms
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(fabsf(voice.env2Value() - 0.10f) < 0.002f);

    // 3. E2 Sustain = 65% (> 20%) and E1 Sustain = 40% continue at set sustain levels
    HalyardParams highSus = fast;
    highSus.e1Sustain = 0.40f;
    highSus.e2Sustain = 0.65f;
    highSus.accentAmt = 0.50f;
    voice.reset(sr);
    voice.setParams(highSus);
    voice.syncOnActivate(nc); // accented -> peak = 1.0
    for (int i = 0; i < 24000; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(fabsf(voice.env1Value() - 0.40f) < 1.0e-4f);
    assert(fabsf(voice.env2Value() - 0.65f) < 1.0e-4f);

    // Unaccented held note matches Halyard's normal accent-scaled sustain level
    nc.accent = 0.4f;
    nc.accentFlag = false;
    voice.reset(sr);
    voice.setParams(highSus);
    voice.syncOnActivate(nc);
    for (int i = 0; i < 24000; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
    }
    assert(fabsf(voice.env1Value() - (0.40f * 0.80f)) < 1.0e-4f);
    assert(fabsf(voice.env2Value() - (0.65f * 0.775f)) < 1.0e-4f);
}

static void testLateAccentWithinOnsetWindow() {
    const float rates[] = { 32000.0f, 48000.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        const float sr = rates[r];
        const float maxAllowedEnvStep = 1.0f / (0.001f * sr) + 1.0e-4f;

        auto runAccentDelay = [&](float attSec, float decSec, float accentAmt, bool legato,
                                  float glideSec, int accentDelaySamples,
                                  float& outE1Peak, float& outE2Peak,
                                  float& outE1Sus, float& outE2Sus,
                                  float& outMaxE1Step, float& outMaxE2Step) {
            HalyardVoice voice;
            HalyardParams p;
            p.e1AttackSec = attSec;
            p.e1DecaySec = decSec;
            p.e1Sustain = 0.30f;
            p.e2AttackSec = attSec;
            p.e2DecaySec = decSec;
            p.e2Sustain = 0.70f;
            p.accentAmt = accentAmt;
            p.legato = legato;
            p.glideSec = glideSec;
            voice.reset(sr);
            voice.setParams(p);

            NoteControl nc = {};
            nc.midiPitch = 60.0f;
            nc.gate = true;
            nc.retrigger = true;
            outE1Peak = 0.0f;
            outE2Peak = 0.0f;
            outMaxE1Step = 0.0f;
            outMaxE2Step = 0.0f;
            float prevE1 = 0.0f;
            float prevE2 = 0.0f;
            const int totalSamples = static_cast<int>(0.6f * sr + 0.5f);
            for (int i = 0; i < totalSamples; ++i) {
                const bool accOn = (accentDelaySamples >= 0 && i >= accentDelaySamples);
                nc.accent = accOn ? 1.0f : 0.0f;
                nc.accentFlag = accOn;
                HalyardVoiceOutput o;
                voice.processSample(nc, o);
                nc.retrigger = false;
                const float e1 = voice.env1Value();
                const float e2 = voice.env2Value();
                if (e1 > outE1Peak)
                    outE1Peak = e1;
                if (e2 > outE2Peak)
                    outE2Peak = e2;
                const float d1 = fabsf(e1 - prevE1);
                const float d2 = fabsf(e2 - prevE2);
                if (d1 > outMaxE1Step)
                    outMaxE1Step = d1;
                if (d2 > outMaxE2Step)
                    outMaxE2Step = d2;
                prevE1 = e1;
                prevE2 = e2;
            }
            outE1Sus = voice.env1Value();
            outE2Sus = voice.env2Value();
        };

        // 1. Default 3 ms attack AND minimum 1 ms attack, Legato On & Off, Glide 0 & 90 ms
        const float attacks[] = { 0.003f, 0.001f };
        const int delays[] = {
            0,
            1,
            static_cast<int>(0.0005f * sr + 0.5f), // 0.5 ms (24 samples at 48 kHz)
            static_cast<int>(0.0020f * sr + 0.5f), // 2.0 ms (already in decay for 1 ms attack!)
        };
        for (size_t a = 0; a < 2; ++a) {
            for (int leg = 0; leg < 2; ++leg) {
                const float glide = (leg == 0) ? 0.090f : 0.0f;
                for (size_t d = 0; d < sizeof(delays) / sizeof(delays[0]); ++d) {
                    float e1Pk, e2Pk, e1Sus, e2Sus, d1Max, d2Max;
                    runAccentDelay(attacks[a], 0.06f, 0.5f, leg != 0, glide, delays[d],
                                   e1Pk, e2Pk, e1Sus, e2Sus, d1Max, d2Max);
                    assert(e1Pk >= 0.99f && e2Pk >= 0.99f);
                    assert(fabsf(e1Sus - 0.30f) < 0.005f);
                    assert(fabsf(e2Sus - 0.70f) < 0.005f);
                    assert(d1Max <= maxAllowedEnvStep);
                    assert(d2Max <= maxAllowedEnvStep);
                }
            }
        }

        // 2. Accent arriving AFTER the 3 ms window (4.0 ms) does NOT re-accent
        {
            const int late4ms = static_cast<int>(0.004f * sr + 0.5f);
            float e1Pk, e2Pk, e1Sus, e2Sus, d1Max, d2Max;
            runAccentDelay(0.003f, 0.06f, 0.5f, true, 0.0f, late4ms,
                           e1Pk, e2Pk, e1Sus, e2Sus, d1Max, d2Max);
            assert(fabsf(e1Pk - 0.80f) < 0.01f);
            assert(fabsf(e2Pk - 0.775f) < 0.01f);
            assert(fabsf(e1Sus - 0.30f * 0.80f) < 0.005f);
            assert(fabsf(e2Sus - 0.70f * 0.775f) < 0.005f);
        }

        // 3. Tied note (legatoChange) arriving 1 ms in with accentFlag=true does NOT re-accent
        {
            HalyardVoice voice;
            HalyardParams p;
            p.e1AttackSec = 0.003f;
            p.e1DecaySec = 0.06f;
            p.e1Sustain = 0.30f;
            p.e2AttackSec = 0.003f;
            p.e2DecaySec = 0.06f;
            p.e2Sustain = 0.70f;
            p.accentAmt = 0.5f;
            p.legato = true;
            voice.reset(sr);
            voice.setParams(p);

            NoteControl nc = {};
            nc.midiPitch = 60.0f;
            nc.gate = true;
            nc.retrigger = true;
            nc.accent = 0.0f;
            nc.accentFlag = false;
            const int tieSample = static_cast<int>(0.001f * sr + 0.5f);
            float e1Pk = 0.0f, e2Pk = 0.0f;
            const int totalSamples = static_cast<int>(0.6f * sr + 0.5f);
            for (int i = 0; i < totalSamples; ++i) {
                if (i == tieSample) {
                    nc.midiPitch = 67.0f;
                    nc.legatoChange = true;
                    nc.accent = 1.0f;
                    nc.accentFlag = true;
                } else {
                    nc.legatoChange = false;
                }
                HalyardVoiceOutput o;
                voice.processSample(nc, o);
                nc.retrigger = false;
                if (voice.env1Value() > e1Pk)
                    e1Pk = voice.env1Value();
                if (voice.env2Value() > e2Pk)
                    e2Pk = voice.env2Value();
            }
            assert(fabsf(e1Pk - 0.80f) < 0.01f);
            assert(fabsf(e2Pk - 0.775f) < 0.01f);
            assert(fabsf(voice.env1Value() - 0.30f * 0.80f) < 0.005f);
            assert(fabsf(voice.env2Value() - 0.70f * 0.775f) < 0.005f);
        }

        // 4. With H: Accent = 0%, late accent in decay must NOT spuriously re-attack
        {
            HalyardVoice voice;
            HalyardParams p;
            p.e2AttackSec = 0.001f;
            p.e2DecaySec = 0.015f;
            p.e2Sustain = 0.0f;
            p.accentAmt = 0.0f;
            voice.reset(sr);
            voice.setParams(p);

            NoteControl nc = {};
            nc.midiPitch = 60.0f;
            nc.gate = true;
            nc.retrigger = true;
            const int accSample = static_cast<int>(0.002f * sr + 0.5f);
            const int attSamples = static_cast<int>(0.001f * sr + 0.5f);
            float prevE2 = 0.0f;
            for (int i = 0; i < accSample + attSamples * 2; ++i) {
                nc.accent = (i >= accSample) ? 1.0f : 0.0f;
                nc.accentFlag = (i >= accSample);
                HalyardVoiceOutput o;
                voice.processSample(nc, o);
                nc.retrigger = false;
                if (i > attSamples + 2)
                    assert(voice.env2Value() <= prevE2 + 1.0e-6f);
                prevE2 = voice.env2Value();
            }
        }
    }
}

int main() {
    testRingNormalizationAndBellFoundry();
    testFourFilterModesAndMaxQStability();
    testEnvelopesPinContinuityAndAccentScaling();
    testSquaredTaperAndDelayMod();
    testHeldGateGlideAndPitchBend();
    testDetachedLateAndSettlingPitchCv();
    testSyncOnActivateSustainAndDecay();
    testLateAccentWithinOnsetWindow();
    puts("halyard_voice_test: all tests passed");
    return 0;
}
