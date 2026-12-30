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
    nc.accent = 0.0f;
    for (int i = 0; i < 300; ++i) {
        HalyardVoiceOutput o;
        voice.processSample(nc, o);
        nc.retrigger = false;
    }
    assert(fabsf(voice.env2Value() - 0.55f) < 0.03f);

    nc.retrigger = true;
    nc.accent = 1.0f;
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

int main() {
    testRingNormalizationAndBellFoundry();
    testFourFilterModesAndMaxQStability();
    testEnvelopesPinContinuityAndAccentScaling();
    testSquaredTaperAndDelayMod();
    puts("halyard_voice_test: all tests passed");
    return 0;
}
