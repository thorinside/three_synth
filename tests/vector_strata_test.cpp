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

static void testVectorDetachedVsTiedGlide() {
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
    p.decayMs = 40.0f;
    p.sustainPct = 50.0f;
    p.releaseMs = 40.0f;
    p.glideMs = 400.0f;
    for (int i = 0; i < 8; ++i)
        p.routes[i].src = 0;
    voice.setParams(p);

    // 1. Trigger MIDI 60 (261.63 Hz), let settle
    NoteControl nc = {};
    nc.midiPitch = 60.0f;
    nc.gate = true;
    nc.retrigger = true;
    VectorVoiceOutput out;
    for (int i = 0; i < 14400; ++i) { // 300 ms
        voice.processSample(nc, out);
        nc.retrigger = false;
    }

    // 2. Drop gate for 500 ms, then retrigger at MIDI 72 (523.25 Hz)
    nc.gate = false;
    for (int i = 0; i < 24000; ++i)
        voice.processSample(nc, out);

    nc.midiPitch = 72.0f;
    nc.gate = true;
    nc.retrigger = true;
    float buf[4800];
    for (int i = 0; i < 4800; ++i) { // 100 ms
        voice.processSample(nc, out);
        nc.retrigger = false;
        buf[i] = out.dry;
    }
    // At 10..50 ms (samples 480..2400), detached note must already be on pitch (523.25 Hz)
    const float detachedFreq = measureZeroCrossingFreq(buf, 480, 1920, sr);
    assert(fabsf(detachedFreq - 523.25f) / 523.25f < 0.004f);

    // Let envelope settle to 50% sustain
    for (int i = 0; i < 14400; ++i)
        voice.processSample(nc, out);
    assert(fabsf(voice.envValue() - 0.5f) < 0.02f);

    // 3. Held-gate pitch change to MIDI 84 (1046.50 Hz): must glide slowly without retrigger
    nc.midiPitch = 84.0f;
    float maxEnvDuringTie = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        voice.processSample(nc, out);
        buf[i] = out.dry;
        if (voice.envValue() > maxEnvDuringTie)
            maxEnvDuringTie = voice.envValue();
    }
    const float tiedEarlyFreq = measureZeroCrossingFreq(buf, 480, 1920, sr);
    assert(tiedEarlyFreq > 560.0f && tiedEarlyFreq < 800.0f);
    assert(maxEnvDuringTie < 0.55f);

    // Converges to 1046.50 Hz after ~900 ms
    for (int i = 0; i < 43200; ++i) {
        voice.processSample(nc, out);
        if (i >= 38400)
            buf[i - 38400] = out.dry;
    }
    const float tiedFinalFreq = measureZeroCrossingFreq(buf, 0, 4800, sr);
    assert(fabsf(tiedFinalFreq - 1046.50f) / 1046.50f < 0.004f);

    // 4. Key CV follows the same 1 ms slew on detached notes (route Key CV -> VCA +100%)
    p.sustainPct = 100.0f;
    p.routes[0] = { 5, 3, 100 }; // Key CV -> VCA +100%
    voice.reset(sr);
    voice.setParams(p);

    // Start at MIDI 24 (Key CV = -1.0 -> modAmp = 0.87 - 0.74 = 0.13)
    nc = {};
    nc.midiPitch = 24.0f;
    nc.gate = true;
    nc.retrigger = true;
    for (int i = 0; i < 9600; ++i) {
        voice.processSample(nc, out);
        nc.retrigger = false;
    }
    // Drop gate, then retrigger at MIDI 72 (Key CV = +1.0 -> modAmp = 0.87 + 0.74 = 1.61)
    nc.gate = false;
    for (int i = 0; i < 14400; ++i)
        voice.processSample(nc, out);

    nc.midiPitch = 72.0f;
    nc.gate = true;
    nc.retrigger = true;
    float detachedRmsSq = 0.0f;
    for (int i = 0; i < 2400; ++i) { // 50 ms
        voice.processSample(nc, out);
        nc.retrigger = false;
        if (i >= 480) // 10..50 ms
            detachedRmsSq += out.dry * out.dry;
    }
    const float detachedRms = sqrtf(detachedRmsSq / 1920.0f);

    // Compare against Glide = 0 detached note (Key CV should match closely by 10..50 ms)
    p.glideMs = 0.0f;
    voice.reset(sr);
    voice.setParams(p);
    nc.midiPitch = 24.0f;
    nc.gate = true;
    nc.retrigger = true;
    for (int i = 0; i < 9600; ++i) {
        voice.processSample(nc, out);
        nc.retrigger = false;
    }
    nc.gate = false;
    for (int i = 0; i < 14400; ++i)
        voice.processSample(nc, out);
    nc.midiPitch = 72.0f;
    nc.gate = true;
    nc.retrigger = true;
    float refRmsSq = 0.0f;
    for (int i = 0; i < 2400; ++i) {
        voice.processSample(nc, out);
        nc.retrigger = false;
        if (i >= 480)
            refRmsSq += out.dry * out.dry;
    }
    const float refRms = sqrtf(refRmsSq / 1920.0f);
    assert(refRms > 0.3f);
    assert(fabsf(detachedRms - refRms) / refRms < 0.02f);
}

static void testVectorLateSettlingAndNoisyDetachedCv() {
    const float rates[] = { 48000.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        const float sr = rates[r];
        const int srScale = static_cast<int>(sr / 48000.0f + 0.5f);

        VectorVoice voice;
        VectorParams p;
        p.waveA = 3; // Sine
        p.octA = 2;  // 8'
        p.levelA = 100.0f;
        p.levelB = 0.0f;
        p.cutoffHz = 15000.0f;
        p.resonance = 0.0f;
        p.drive = 0.0f;
        p.attackMs = 2.0f;
        p.decayMs = 40.0f;
        p.sustainPct = 100.0f;
        p.releaseMs = 40.0f;
        p.glideMs = 400.0f;
        for (int i = 0; i < 8; ++i)
            p.routes[i].src = 0;

        // 1. Late Pitch CV (24 samples at 48 kHz / 48 samples at 96 kHz = 0.5 ms) + +-0.5 mV noise
        voice.reset(sr);
        voice.setParams(p);

        NoteControl nc = {};
        nc.midiPitch = 60.0f;
        nc.gate = true;
        nc.retrigger = true;
        VectorVoiceOutput out;
        for (int i = 0; i < 4800 * srScale; ++i) {
            voice.processSample(nc, out);
            nc.retrigger = false;
        }
        nc.gate = false;
        for (int i = 0; i < 4800 * srScale; ++i)
            voice.processSample(nc, out);

        // Retrigger with pitch arriving 0.5 ms late and alternating +-0.5 mV (+-0.006 st) noise
        const int delaySamples = 24 * srScale;
        const int capLen = 1440 * srScale; // 30 ms
        float buf[2880];
        nc.gate = true;
        nc.retrigger = true;
        for (int i = 0; i < capLen; ++i) {
            const float noiseSemis = ((i & 1) ? 0.0005f : -0.0005f) * 12.0f;
            nc.midiPitch = ((i >= delaySamples) ? 72.0f : 60.0f) + noiseSemis;
            voice.processSample(nc, out);
            nc.retrigger = false;
            buf[i] = out.dry;
        }
        const float lateNoisyFreq = measureZeroCrossingFreq(
            buf, 480 * srScale, 960 * srScale, sr);
        assert(fabsf(lateNoisyFreq - 523.25f) / 523.25f < 0.005f);

        // 2. Shared 50 us one-pole settle on both Pitch CV and Gate CV
        voice.reset(sr);
        voice.setParams(p);
        const float rcCoeff = 1.0f - expf(-1.0f / (50.0e-6f * sr));
        float filtPitchV = 1.0f;
        float filtGateV = 5.0f;
        bool gateHigh = false;
        for (int i = 0; i < 4800 * srScale; ++i) {
            filtPitchV += rcCoeff * (1.0f - filtPitchV);
            filtGateV += rcCoeff * (5.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, out);
        }
        for (int i = 0; i < 4800 * srScale; ++i) {
            filtPitchV += rcCoeff * (1.0f - filtPitchV);
            filtGateV += rcCoeff * (0.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, out);
        }
        for (int i = 0; i < capLen; ++i) {
            filtPitchV += rcCoeff * (2.0f - filtPitchV);
            filtGateV += rcCoeff * (5.0f - filtGateV);
            const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
            nc.retrigger = nextHigh && !gateHigh;
            gateHigh = nextHigh;
            nc.gate = gateHigh;
            nc.midiPitch = 48.0f + filtPitchV * 12.0f;
            voice.processSample(nc, out);
            buf[i] = out.dry;
        }
        const float rcFreq = measureZeroCrossingFreq(
            buf, 480 * srScale, 960 * srScale, sr);
        assert(fabsf(rcFreq - 523.25f) / 523.25f < 0.005f);
    }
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

static void testStrataCvTieHoldOnsetDeadbandAndPitchBend() {
    const float rates[] = { 48000.0f, 96000.0f };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        const float sr = rates[r];
        const int srScale = static_cast<int>(sr / 48000.0f + 0.5f);

        StrataParams p; // Copper Current defaults: att=5ms, dec=180ms, sus=0.28, rel=92ms, glide=12ms
        for (int i = 0; i < 8; ++i)
            p.routes[i].src = 0;
        p.echoMix = 0.0f;

        // 1. CV tie at 60 ms matches MIDI tie at 60 ms (~0.548) and stays held until gate falls
        auto runTieCase = [&](bool useMidiLegato, bool doTie, float tiePitch,
                              float& outEnvAt600ms, float& outEnvAfterRel,
                              float& outEnvAfterRetrigPeak, float& outEnvAfterRetrigSus) {
            StrataVoice voice;
            voice.reset(sr);
            voice.setParams(p);
            NoteControl nc = {};
            nc.midiPitch = 48.0f;
            nc.gate = true;
            nc.retrigger = true;
            StrataVoiceOutput o;

            const int tieSample = 2880 * srScale; // 60 ms
            const int endSample = 28800 * srScale; // 600 ms
            for (int i = 0; i < endSample; ++i) {
                if (doTie && i == tieSample) {
                    nc.midiPitch = tiePitch;
                    nc.legatoChange = useMidiLegato;
                }
                voice.processSample(nc, o);
                nc.retrigger = false;
                nc.legatoChange = false;
            }
            outEnvAt600ms = voice.envValue();

            // Release for 400 ms
            nc.gate = false;
            for (int i = 0; i < 19200 * srScale; ++i)
                voice.processSample(nc, o);
            outEnvAfterRel = voice.envValue();

            // Fresh gate rise retriggers full envelope and decays back to sustain
            nc.gate = true;
            nc.retrigger = true;
            outEnvAfterRetrigPeak = 0.0f;
            for (int i = 0; i < 28800 * srScale; ++i) {
                voice.processSample(nc, o);
                nc.retrigger = false;
                if (voice.envValue() > outEnvAfterRetrigPeak)
                    outEnvAfterRetrigPeak = voice.envValue();
            }
            outEnvAfterRetrigSus = voice.envValue();
        };

        float cvEnv = 0.0f, cvRel = 0.0f, cvRetrigPeak = 0.0f, cvRetrigSus = 0.0f;
        float midiEnv = 0.0f, midiRel = 0.0f, midiRetrigPeak = 0.0f, midiRetrigSus = 0.0f;
        float untiedEnv = 0.0f, untiedRel = 0.0f, untiedRetrigPeak = 0.0f, untiedRetrigSus = 0.0f;
        runTieCase(false, true, 55.0f, cvEnv, cvRel, cvRetrigPeak, cvRetrigSus);
        runTieCase(true, true, 55.0f, midiEnv, midiRel, midiRetrigPeak, midiRetrigSus);
        runTieCase(false, false, 48.0f, untiedEnv, untiedRel, untiedRetrigPeak, untiedRetrigSus);

        assert(fabsf(untiedEnv - 0.28f) < 0.005f);
        assert(midiEnv > 0.50f && midiEnv < 0.60f);
        assert(fabsf(cvEnv - midiEnv) < 1.0e-4f);
        assert(cvRel < 1.0e-4f);
        assert(cvRetrigPeak > 0.90f);
        assert(fabsf(cvRetrigSus - 0.28f) < 0.005f);

        // 2. Late Pitch CV (0.5 ms and 2.5 ms) and RC-settling Pitch CV (50 us and 300 us) within
        //    the 3 ms onset window do NOT hold the envelope
        const int lateDelays[] = { 24 * srScale, 120 * srScale, 144 * srScale };
        for (size_t d = 0; d < sizeof(lateDelays) / sizeof(lateDelays[0]); ++d) {
            StrataVoice voice;
            voice.reset(sr);
            voice.setParams(p);
            NoteControl nc = {};
            nc.midiPitch = 48.0f;
            nc.gate = true;
            nc.retrigger = true;
            StrataVoiceOutput o;
            for (int i = 0; i < 4800 * srScale; ++i) {
                voice.processSample(nc, o);
                nc.retrigger = false;
            }
            nc.gate = false;
            for (int i = 0; i < 14400 * srScale; ++i)
                voice.processSample(nc, o);

            nc.gate = true;
            nc.retrigger = true;
            float peakEnv = 0.0f;
            for (int i = 0; i < 28800 * srScale; ++i) {
                nc.midiPitch = (i >= lateDelays[d]) ? 55.0f : 48.0f;
                voice.processSample(nc, o);
                nc.retrigger = false;
                if (voice.envValue() > peakEnv)
                    peakEnv = voice.envValue();
            }
            assert(peakEnv > 0.90f);
            assert(fabsf(voice.envValue() - 0.28f) < 0.005f);
        }

        // RC-settling Pitch CV + Gate CV (50 us and 300 us)
        const float rcTaus[] = { 50.0e-6f, 300.0e-6f };
        for (size_t t = 0; t < sizeof(rcTaus) / sizeof(rcTaus[0]); ++t) {
            StrataVoice voice;
            voice.reset(sr);
            voice.setParams(p);
            const float rcCoeff = 1.0f - expf(-1.0f / (rcTaus[t] * sr));
            float filtPitchV = 0.0f;
            float filtGateV = 0.0f;
            bool gateHigh = false;
            StrataVoiceOutput o;
            NoteControl nc = {};
            float peakEnv = 0.0f;
            for (int i = 0; i < 28800 * srScale; ++i) {
                filtPitchV += rcCoeff * ((7.0f / 12.0f) - filtPitchV);
                filtGateV += rcCoeff * (5.0f - filtGateV);
                const bool nextHigh = gateHigh ? (filtGateV >= 1.0f) : (filtGateV > 1.5f);
                nc.retrigger = nextHigh && !gateHigh;
                gateHigh = nextHigh;
                nc.gate = gateHigh;
                nc.midiPitch = 48.0f + filtPitchV * 12.0f;
                voice.processSample(nc, o);
                if (voice.envValue() > peakEnv)
                    peakEnv = voice.envValue();
            }
            assert(peakEnv > 0.90f);
            assert(fabsf(voice.envValue() - 0.28f) < 0.005f);
        }

        // 3. Pitch CV noise (+-10 ct alternating) and Pitch Bend (+2 st via pitchBendSemis) do NOT hold
        {
            StrataVoice voice;
            voice.reset(sr);
            voice.setParams(p);
            NoteControl nc = {};
            nc.gate = true;
            nc.retrigger = true;
            StrataVoiceOutput o;
            for (int i = 0; i < 28800 * srScale; ++i) {
                const float noiseSemis = ((i & 1) ? 10.0f : -10.0f) * 0.01f;
                const float bendSemis = (i >= 2880 * srScale) ? 2.0f : 0.0f;
                nc.midiPitch = 48.0f + noiseSemis + bendSemis;
                nc.pitchBendSemis = bendSemis;
                voice.processSample(nc, o);
                nc.retrigger = false;
            }
            assert(fabsf(voice.envValue() - 0.28f) < 0.005f);
        }
    }
}

int main() {
    testVectorPitchTrackingAndEnvelope();
    testVectorDetachedVsTiedGlide();
    testVectorLateSettlingAndNoisyDetachedCv();
    testVectorAccentAndPostFilterDrive();
    testStrataAccentBrightnessLevelAndBAudioFm();
    testStrataCvTieHoldOnsetDeadbandAndPitchBend();
    puts("vector_strata_test: all tests passed");
    return 0;
}
