#include "strata_voice.h"
#include "vector_voice.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

using namespace three;

static float measureZeroCrossingFreq(const float* buf, int start, int count, float sr) {
    int crossings = 0;
    int firstIdx = -1;
    int lastIdx = -1;
    for (int i = start + 1; i < start + count; ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            if (firstIdx < 0)
                firstIdx = i;
            lastIdx = i;
            ++crossings;
        }
    }
    if (crossings < 2 || lastIdx <= firstIdx)
        return 0.0f;
    return sr * static_cast<float>(crossings - 1) / static_cast<float>(lastIdx - firstIdx);
}

static void testVectorPitchTrackingAndEnvelope() {
    VectorVoice voice;
    const float sr = 48000.0f;
    voice.reset(sr);

    VectorParams p;
    p.waveA = 3; // Sine
    p.octA = 2;  // 8'
    p.levelA = 100.0f;
    p.levelB = 0.0f;
    p.cutoffHz = 15000.0f;
    p.resonance = 0.0f;
    p.drive = 0.0f;
    p.attackMs = 2.0f;
    p.decayMs = 50.0f;
    p.sustainPct = 100.0f;
    p.releaseMs = 40.0f;
    p.glideMs = 0.0f;
    for (int i = 0; i < 8; ++i)
        p.routes[i].src = 0;
    voice.setParams(p);

    // Pitch tracking across +-2 octaves around A4 (MIDI 69 = 440 Hz)
    const int notes[] = { 45, 57, 69, 81, 93 };
    const float expectedHz[] = { 110.0f, 220.0f, 440.0f, 880.0f, 1760.0f };
    float buf[4096];

    for (size_t n = 0; n < sizeof(notes) / sizeof(notes[0]); ++n) {
        NoteControl nc = {};
        nc.midiPitch = static_cast<float>(notes[n]);
        nc.gate = true;
        nc.retrigger = true;
        nc.velocity = 1.0f;
        nc.accent = 0.0f;

        for (int i = 0; i < 4096; ++i) {
            VectorVoiceOutput out;
            voice.processSample(nc, out);
            nc.retrigger = false;
            buf[i] = out.dry;
            assert(isfinite(out.dry) && isfinite(out.delaySend));
        }
        const float measured = measureZeroCrossingFreq(buf, 1024, 3000, sr);
        assert(fabsf(measured - expectedHz[n]) / expectedHz[n] < 0.02f);
    }

    // S&H updates on retrigger, stays constant on legato tie
    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    VectorVoiceOutput out;
    voice.processSample(nc, out);
    const float sh1 = voice.sampleHoldValue();

    nc.retrigger = false;
    nc.legatoChange = true;
    nc.midiPitch = 67.0f;
    voice.processSample(nc, out);
    assert(voice.sampleHoldValue() == sh1);

    nc.legatoChange = false;
    nc.retrigger = true;
    voice.processSample(nc, out);
    assert(voice.sampleHoldValue() != sh1);

    // Release decays to silence
    nc.gate = false;
    nc.retrigger = false;
    for (int i = 0; i < 16000; ++i)
        voice.processSample(nc, out);
    assert(voice.envValue() < 1.0e-4f);
}

static void testVectorAccentAndPostFilterDrive() {
    VectorVoice voice;
    voice.reset(48000.0f);
    VectorParams p;
    p.waveA = 0; // Saw
    p.levelA = 90.0f;
    p.levelB = 0.0f;
    p.cutoffHz = 300.0f;
    p.resonance = 40.0f;
    p.drive = 80.0f;
    p.sustainPct = 100.0f;
    for (int i = 0; i < 8; ++i)
        p.routes[i].src = 0;
    voice.setParams(p);

    // Measure normal vs accented level driven by accentFlag (independent of continuous nc.accent)
    auto renderPeak = [&](bool accentFlag, float continuousAccent) {
        voice.reset(48000.0f);
        voice.setParams(p);
        NoteControl nc = {};
        nc.midiPitch = 48.0f;
        nc.gate = true;
        nc.retrigger = true;
        nc.accent = continuousAccent;
        nc.accentFlag = accentFlag;
        float rms = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            VectorVoiceOutput o;
            voice.processSample(nc, o);
            nc.retrigger = false;
            if (i >= 1200)
                rms += o.dry * o.dry;
        }
        return sqrtf(rms / 3600.0f);
    };

    const float rmsNormal = renderPeak(false, 0.4f);
    const float rmsAccent = renderPeak(true, 0.4f);
    const float rmsAccentFullCv = renderPeak(true, 1.0f);
    assert(rmsNormal > 0.05f);
    // Accent gain ratio is 1.0 / 0.79 ~= 1.265; full hard-wired accent is identical regardless of continuous CV
    assert(rmsAccent > rmsNormal * 1.15f);
    assert(fabsf(rmsAccent - rmsAccentFullCv) < 1.0e-5f);
    assert(fabsf(VectorVoice::applyOutputLimiter(10.0f)) <= 0.91f);
}

static void testStrataAccentBrightnessLevelAndBAudioFm() {
    StrataVoice voice;
    const float sr = 48000.0f;
    voice.reset(sr);

    // Verify B-audio delay tap length scales with sample rate (~2.67 ms)
    assert(voice.bTapDelaySamples() == 128);
    voice.setSampleRate(96000.0f);
    assert(voice.bTapDelaySamples() == 256);
    voice.setSampleRate(sr);

    // Verify hard-wired Strata Accent (+760 ct cutoff + +0.36 post-VCA gain)
    StrataParams p;
    p.waveA = 0;
    p.mixAB = 0.0f;
    p.subLevel = 0.0f;
    p.noiseLevel = 0.0f;
    p.cutoffHz = 250.0f;
    p.resDb = 4.0f;
    p.envOct = 0.0f;
    p.drive = 0.1f;
    p.attackSec = 0.003f;
    p.decaySec = 0.05f;
    p.sustain = 1.0f;
    for (int i = 0; i < 8; ++i)
        p.routes[i].src = 0;

    auto measureStats = [&](bool accentFlag, float continuousAccent, float& outRms, float& outDiffRms) {
        voice.reset(sr);
        voice.setParams(p);
        NoteControl nc = {};
        nc.midiPitch = 48.0f;
        nc.gate = true;
        nc.retrigger = true;
        nc.accent = continuousAccent;
        nc.accentFlag = accentFlag;
        float sumSq = 0.0f;
        float diffSq = 0.0f;
        float prev = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            StrataVoiceOutput o;
            voice.processSample(nc, o);
            nc.retrigger = false;
            assert(isfinite(o.dry) && isfinite(o.delaySend));
            if (i >= 1200) {
                sumSq += o.dry * o.dry;
                const float d = o.dry - prev;
                diffSq += d * d;
            }
            prev = o.dry;
        }
        outRms = sqrtf(sumSq / 3600.0f);
        outDiffRms = sqrtf(diffSq / 3600.0f);
    };

    float rmsNorm = 0.0f, diffNorm = 0.0f;
    float rmsAcc = 0.0f, diffAcc = 0.0f;
    float rmsAccFull = 0.0f, diffAccFull = 0.0f;
    measureStats(false, 0.4f, rmsNorm, diffNorm);
    measureStats(true, 0.4f, rmsAcc, diffAcc);
    measureStats(true, 1.0f, rmsAccFull, diffAccFull);
    assert(rmsAcc > rmsNorm * 1.3f);
    assert(fabsf(rmsAcc - rmsAccFull) < 1.0e-5f);
    // Brightness ratio (HF derivative / RMS) increases due to +760 ct cutoff shift
    assert((diffAcc / rmsAcc) > (diffNorm / rmsNorm) * 1.15f);

    // Glass Orchard-style B-audio FM + extreme matrix routes stay finite across all sample rates
    p.waveA = 3;
    p.waveB = 2;
    p.tuneBSemis = 12.03f;
    p.mixAB = 0.34f;
    p.resDb = 19.0f;
    p.routes[0] = { 6, 0, 100 }; // B audio -> Pitch +100%
    p.routes[1] = { 6, 2, 100 }; // B audio -> Cutoff +100%
    p.routes[2] = { 6, 3, 100 }; // B audio -> Res +100%

    const float rates[] = { 32000.0f, 44100.0f, 48000.0f, 88200.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        voice.reset(rates[r]);
        voice.setParams(p);
        NoteControl nc = {};
        nc.midiPitch = 62.0f;
        nc.gate = true;
        nc.retrigger = true;
        float peak = 0.0f;
        for (int i = 0; i < 4000; ++i) {
            StrataVoiceOutput o;
            voice.processSample(nc, o);
            nc.retrigger = false;
            assert(isfinite(o.dry) && isfinite(o.delaySend));
            if (fabsf(o.dry) > peak)
                peak = fabsf(o.dry);
        }
        assert(peak > 0.05f && peak < 10.0f);
    }

    // Legato holds envelope without retriggering
    voice.reset(sr);
    p.attackSec = 0.1f;
    p.decaySec = 0.1f;
    p.sustain = 0.3f;
    p.routes[0].src = 0;
    p.routes[1].src = 0;
    p.routes[2].src = 0;
    voice.setParams(p);
    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    StrataVoiceOutput o;
    for (int i = 0; i < 1200; ++i) { // ~25 ms into 100 ms attack
        voice.processSample(nc, o);
        nc.retrigger = false;
    }
    const float envBeforeTie = voice.envValue();
    assert(envBeforeTie > 0.2f && envBeforeTie < 0.9f);
    nc.legatoChange = true;
    nc.midiPitch = 64.0f;
    for (int i = 0; i < 1200; ++i) {
        voice.processSample(nc, o);
        nc.legatoChange = false;
    }
    // Envelope held level during legato tie
    assert(fabsf(voice.envValue() - envBeforeTie) < 0.01f);
}

int main() {
    testVectorPitchTrackingAndEnvelope();
    testVectorAccentAndPostFilterDrive();
    testStrataAccentBrightnessLevelAndBAudioFm();
    puts("vector_strata_test: all tests passed");
    return 0;
}
