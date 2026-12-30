#include <distingnt/api.h>

#include "params.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

using namespace three;

namespace {

int gPageUpdateCalls = 0;

} // namespace

extern "C" {

void testSetSampleRate(uint32_t sr);

int32_t NT_algorithmIndex(const _NT_algorithm*) {
    return 0;
}

void NT_updateParameterPages(uint32_t) {
    ++gPageUpdateCalls;
}

} // extern "C"

static void verifyPagesIntegrity(const _NT_algorithm* alg, uint32_t expectedPages) {
    assert(alg->parameterPages != nullptr);
    assert(alg->parameterPages->numPages == expectedPages);
    assert(alg->parameterPages->numPages <= 32);
    assert(alg->parameterPages->pages != nullptr);

    bool seen[kNumParams];
    memset(seen, 0, sizeof(seen));

    for (uint32_t pg = 0; pg < alg->parameterPages->numPages; ++pg) {
        const _NT_parameterPage& page = alg->parameterPages->pages[pg];
        assert(page.name != nullptr && page.name[0] != '\0');
        assert(page.numParams > 0);
        assert(page.params != nullptr);
        for (uint8_t i = 0; i < page.numParams; ++i) {
            const uint8_t idx = page.params[i];
            assert(idx < kNumParams);
            assert(!seen[idx]); // No duplicate parameter index across active pages
            seen[idx] = true;
        }
    }
    assert(seen[kParamEngine]);
    assert(seen[kParamVolume]);
    assert(seen[kParamOutputL]);
    assert(seen[kParamOutputR]);
    assert(seen[kParamPitchCv]);
    assert(seen[kParamGateCv]);
    assert(seen[kParamAccentCv]);
    assert(seen[kParamVelModCv]);
}

static inline size_t busIdx(size_t bus0Based, size_t nf, size_t frame) {
    return bus0Based * nf + frame;
}

static float measureDominantFreq(const std::vector<float>& samples, size_t start,
                                 size_t count, float sr) {
    int crossings = 0;
    size_t firstIdx = 0;
    size_t lastIdx = 0;
    for (size_t i = start + 1; i < start + count && i < samples.size(); ++i) {
        if (samples[i - 1] <= 0.0f && samples[i] > 0.0f) {
            if (crossings == 0)
                firstIdx = i;
            lastIdx = i;
            ++crossings;
        }
    }
    if (crossings < 2 || lastIdx <= firstIdx)
        return 0.0f;
    return sr * static_cast<float>(crossings - 1) / static_cast<float>(lastIdx - firstIdx);
}

static float measureInterpolatedFreq(const std::vector<float>& samples, size_t start,
                                     size_t count, float sr) {
    int crossings = 0;
    double firstPos = 0.0;
    double lastPos = 0.0;
    for (size_t i = start + 1; i < start + count && i < samples.size(); ++i) {
        const float y0 = samples[i - 1];
        const float y1 = samples[i];
        if (y0 <= 0.0f && y1 > 0.0f) {
            const double frac = static_cast<double>(-y0) / static_cast<double>(y1 - y0);
            const double pos = static_cast<double>(i - 1) + frac;
            if (crossings == 0)
                firstPos = pos;
            lastPos = pos;
            ++crossings;
        }
    }
    if (crossings < 2 || lastPos <= firstPos)
        return 0.0f;
    return static_cast<float>(static_cast<double>(sr) * static_cast<double>(crossings - 1)
                              / (lastPos - firstPos));
}

static float freqErrorCents(float measuredHz, float targetHz) {
    if (measuredHz <= 0.0f || targetHz <= 0.0f)
        return 1.0e6f;
    return 1200.0f * log2f(measuredHz / targetHz);
}

static void initFreshPlugin(const _NT_factory* factory,
                            const _NT_algorithmMemoryPtrs& ptrs,
                            const _NT_algorithmRequirements& req,
                            std::vector<int16_t>& vals,
                            _NT_algorithm*& alg) {
    memset(ptrs.sram, 0, req.sram);
    memset(ptrs.dram, 0, req.dram);
    alg = factory->construct(ptrs, req, nullptr);
    assert(alg != nullptr);
    vals.resize(req.numParameters);
    for (uint32_t i = 0; i < req.numParameters; ++i)
        vals[i] = alg->parameters[i].def;
    alg->v = vals.data();
    alg->vIncludingCommon = vals.data();
    for (uint32_t i = 0; i < req.numParameters; ++i)
        factory->parameterChanged(alg, static_cast<int>(i));
}

static void configureCleanSinePatch(const _NT_factory* factory, _NT_algorithm* alg,
                                    std::vector<int16_t>& vals, int engine, int16_t glideMs) {
    auto setP = [&](int p, int16_t v) {
        vals[static_cast<size_t>(p)] = v;
        factory->parameterChanged(alg, p);
    };
    setP(kParamEngine, static_cast<int16_t>(engine));
    setP(kParamVolume, 100);
    setP(kParamOutputLMode, 1); // Replace
    setP(kParamOutputRMode, 1); // Replace

    if (engine == kEngineVector) {
        setP(kParamVWaveA, 3); // Sine
        setP(kParamVOctA, 2);  // 8'
        setP(kParamVLevelA, 100);
        setP(kParamVLevelB, 0);
        setP(kParamVCutoff, kLogParamMax);
        setP(kParamVReso, 0);
        setP(kParamVDrive, 0);
        setP(kParamVAttack, 0);
        setP(kParamVSustain, 100);
        setP(kParamVGlide, glideMs);
        setP(kParamVEchoMix, 0);
        for (int s = 0; s < 8; ++s)
            setP(kParamVR1Src + s * 3, 0);
    } else if (engine == kEngineHalyard) {
        setP(kParamHO1Wave, 3); // Sine
        setP(kParamHO1Oct, 2);  // 8'
        setP(kParamHM1, 100);
        setP(kParamHM2, 0);
        setP(kParamHMs, 0);
        setP(kParamHMn, 0);
        setP(kParamHMr, 0);
        setP(kParamHDrive, 0);
        setP(kParamHCutoff, kLogParamMax);
        setP(kParamHReso, 0);
        setP(kParamHFltEnv, 0);
        setP(kParamHE2Attack, 0);
        setP(kParamHE2Decay, 200);
        setP(kParamHE2Sustain, 50);
        setP(kParamHGlide, glideMs);
        setP(kParamHLegato, 1);
        setP(kParamHDelayMix, 0);
        setP(kParamHRevMix, 0);
        for (int s = 0; s < 8; ++s)
            setP(kParamHR1Src + s * 3, 0);
    } else {
        setP(kParamSWaveA, 3); // Sine
        setP(kParamSMixAB, 0);
        setP(kParamSSub, 0);
        setP(kParamSNoise, 0);
        setP(kParamSCutoff, kLogParamMax);
        setP(kParamSReso, 0);
        setP(kParamSEnvOct, 0);
        setP(kParamSDrive, 0);
        setP(kParamSAttack, 0);
        setP(kParamSSustain, 100);
        setP(kParamSGlide, glideMs);
        setP(kParamSEchoMix, 0);
        for (int s = 0; s < 8; ++s)
            setP(kParamSR1Src + s * 3, 0);
    }
}

static void testHeldGateGlideAndHalyardPitchBend(const _NT_factory* factory,
                                                 const _NT_algorithmMemoryPtrs& ptrs,
                                                 const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // 1. Held-gate CV glide (0 V -> 1 V, Glide = 100 ms) across ALL three engines
    for (int eng = 0; eng < kNumEngines; ++eng) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, eng, 100);
        vals[kParamPitchCv] = 1;
        vals[kParamGateCv] = 2;
        vals[kParamZeroVoltNote] = 48; // C3 = 130.81 Hz
        factory->parameterChanged(alg, kParamZeroVoltNote);

        // Hold Gate=5V, Pitch=0V for 300 ms (600 blocks of 24 frames)
        std::vector<float> capture;
        capture.reserve(4800);
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 0.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 400) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float startFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(startFreq - 130.81f) / 130.81f < 0.02f);

        float sustainPeak = 0.0f;
        for (size_t i = 0; i < capture.size(); ++i) {
            if (fabsf(capture[i]) > sustainPeak)
                sustainPeak = fabsf(capture[i]);
        }

        // Step Pitch CV to +1 V (MIDI 60 = 261.63 Hz) while Gate CV stays at 5 V
        capture.clear();
        float postStepPeak = 0.0f;
        for (int b = 0; b < 1200; ++b) { // 600 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = bus[busIdx(12, nf, f)];
                if (fabsf(v) > postStepPeak)
                    postStepPeak = fabsf(v);
                if (b >= 1000)
                    capture.push_back(v);
            }
        }
        const float endFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        // Must reach 1 octave above start (261.63 Hz) within a few cents (< 0.3%)
        assert(fabsf(endFreq - 261.63f) / 261.63f < 0.003f);
        // On Halyard (sustain=50%), amplitude must NOT jump back to attack peak (no retrigger)
        if (eng == kEngineHalyard) {
            assert(postStepPeak < sustainPeak * 1.15f);
        }
    }

    // 2. Halyard MIDI Pitch Bend with Glide = 100 ms (held note & mid-legato-glide)
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, kEngineHalyard, 100);
        vals[kParamBendRange] = 2;
        factory->parameterChanged(alg, kParamBendRange);

        // Hold MIDI 60 (261.63 Hz), send full pitch bend up (+2 st -> 293.66 Hz)
        factory->midiMessage(alg, 0x90, 60, 100);
        for (int b = 0; b < 100; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0xE0, 0x7F, 0x7F);
        std::vector<float> capture;
        for (int b = 0; b < 1200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1000) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float bentFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(bentFreq - 293.66f) / 293.66f < 0.003f);

        // Center pitch bend, start legato glide 60 -> 67, send full bend up 30 ms into glide
        factory->midiMessage(alg, 0xE0, 0x00, 0x40);
        for (int b = 0; b < 1000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x90, 67, 100); // overlapping legato note
        for (int b = 0; b < 60; ++b) {            // 30 ms into 100 ms glide
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0xE0, 0x7F, 0x7F); // +2 st bend -> MIDI 69 = 440.00 Hz
        capture.clear();
        for (int b = 0; b < 1200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1000) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float legatoBentFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(legatoBentFreq - 440.0f) / 440.0f < 0.003f);
    }
}

static void testVectorDetachedVsTiedGlide(const _NT_factory* factory,
                                          const _NT_algorithmMemoryPtrs& ptrs,
                                          const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // 1. CV/Gate detached vs tied notes at V: Glide = 400 ms
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, kEngineVector, 400);
        vals[kParamPitchCv] = 1;
        vals[kParamGateCv] = 2;
        vals[kParamZeroVoltNote] = 48; // 0 V = C3, 1 V = 261.63 Hz, 2 V = 523.25 Hz
        vals[kParamVDecay] = 150;
        vals[kParamVSustain] = 50;
        factory->parameterChanged(alg, kParamZeroVoltNote);
        factory->parameterChanged(alg, kParamVDecay);
        factory->parameterChanged(alg, kParamVSustain);

        // Hold 1 V for 300 ms
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // Gate low for 500 ms
        for (int b = 0; b < 1000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(0, nf, f)] = 1.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // Detached new note at 2 V (523.25 Hz): measure 10..50 ms (blocks 20..100)
        std::vector<float> capture;
        for (int b = 0; b < 100; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 20) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float detachedCvFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(detachedCvFreq - 523.25f) / 523.25f < 0.004f);

        // Let sustain settle at 50%
        float sustainPeak = 0.0f;
        for (int b = 0; b < 800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 700) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > sustainPeak)
                        sustainPeak = v;
                }
            }
        }

        // Held-gate Pitch CV change 2 V -> 1 V (523.25 Hz -> 261.63 Hz): must glide, no retrigger
        capture.clear();
        std::vector<float> finalCapture;
        float postStepPeak = 0.0f;
        for (int b = 0; b < 1800; ++b) { // 900 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = bus[busIdx(12, nf, f)];
                if (fabsf(v) > postStepPeak)
                    postStepPeak = fabsf(v);
                if (b >= 20 && b < 100)
                    capture.push_back(v);
                if (b >= 1600)
                    finalCapture.push_back(v);
            }
        }
        const float tiedEarlyFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        const float tiedEndFreq = measureDominantFreq(finalCapture, 0, finalCapture.size(), sr);
        assert(tiedEarlyFreq < 490.0f && tiedEarlyFreq > 320.0f);
        assert(fabsf(tiedEndFreq - 261.63f) / 261.63f < 0.004f);
        assert(postStepPeak < sustainPeak * 1.15f);

        // Continuous slow Pitch CV ramp on held gate (1.0 V -> 1.5 V over 150 ms -> 369.99 Hz)
        finalCapture.clear();
        for (int b = 0; b < 1600; ++b) { // 800 ms
            const float ramp = (b < 300) ? (static_cast<float>(b) / 300.0f) : 1.0f;
            const float cvV = 1.0f + 0.5f * ramp;
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = cvV;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1400) {
                for (size_t f = 0; f < nf; ++f)
                    finalCapture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float rampEndFreq = measureDominantFreq(finalCapture, 0, finalCapture.size(), sr);
        assert(fabsf(rampEndFreq - 369.99f) / 369.99f < 0.004f);
    }

    // 2. MIDI detached, overlapping legato, and Pitch Bend at V: Glide = 400 ms
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, kEngineVector, 400);
        vals[kParamVDecay] = 150;
        vals[kParamVSustain] = 50;
        vals[kParamBendRange] = 2;
        factory->parameterChanged(alg, kParamVDecay);
        factory->parameterChanged(alg, kParamVSustain);
        factory->parameterChanged(alg, kParamBendRange);

        // Play MIDI 60 (261.63 Hz), release, wait 500 ms
        factory->midiMessage(alg, 0x90, 60, 100);
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 60, 0);
        for (int b = 0; b < 1000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // Detached MIDI 72 (523.25 Hz): measure 10..50 ms
        factory->midiMessage(alg, 0x90, 72, 100);
        std::vector<float> capture;
        for (int b = 0; b < 100; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 20) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float detachedMidiFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(detachedMidiFreq - 523.25f) / 523.25f < 0.004f);

        // Let sustain settle
        float sustainPeak = 0.0f;
        for (int b = 0; b < 800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 700) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > sustainPeak)
                        sustainPeak = v;
                }
            }
        }

        // Overlapping MIDI 60 while 72 is held: glides smoothly without envelope retrigger
        factory->midiMessage(alg, 0x90, 60, 100);
        capture.clear();
        std::vector<float> finalCapture;
        float postLegatoPeak = 0.0f;
        for (int b = 0; b < 1800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = bus[busIdx(12, nf, f)];
                if (fabsf(v) > postLegatoPeak)
                    postLegatoPeak = fabsf(v);
                if (b >= 20 && b < 100)
                    capture.push_back(v);
                if (b >= 1600)
                    finalCapture.push_back(v);
            }
        }
        const float legatoEarlyFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        const float legatoEndFreq = measureDominantFreq(finalCapture, 0, finalCapture.size(), sr);
        assert(legatoEarlyFreq < 490.0f && legatoEarlyFreq > 320.0f);
        assert(fabsf(legatoEndFreq - 261.63f) / 261.63f < 0.004f);
        assert(postLegatoPeak < sustainPeak * 1.15f);

        // Pitch bend +2 st on held MIDI 60 -> reaches 293.66 Hz
        factory->midiMessage(alg, 0xE0, 0x7F, 0x7F);
        finalCapture.clear();
        for (int b = 0; b < 1800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1600) {
                for (size_t f = 0; f < nf; ++f)
                    finalCapture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float bentFreq = measureDominantFreq(finalCapture, 0, finalCapture.size(), sr);
        assert(fabsf(bentFreq - 293.66f) / 293.66f < 0.004f);
    }
}

static void testSameBlockMidiNoteOnOff(const _NT_factory* factory,
                                       const _NT_algorithmMemoryPtrs& ptrs,
                                       const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    for (int eng = 0; eng < kNumEngines; ++eng) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        vals[kParamEngine] = static_cast<int16_t>(eng);
        factory->parameterChanged(alg, kParamEngine);
        vals[kParamOutputLMode] = 1; // Replace
        vals[kParamOutputRMode] = 1;

        // Prime one silent block so initial engine selection settles
        memset(bus.data(), 0, bus.size() * sizeof(float));
        factory->step(alg, bus.data(), static_cast<int>(nf / 4));

        // 1. Same-block Note On followed immediately by Note Off before next step()
        factory->midiMessage(alg, 0x90, 60, 110);
        factory->midiMessage(alg, 0x80, 60, 0);

        float attackPeak = 0.0f;
        float tailPeak = 0.0f;
        // Render 5 s (10000 blocks * 24 samples = 240000 samples @ 48 kHz)
        for (int b = 0; b < 10000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float l = fabsf(bus[busIdx(12, nf, f)]);
                const float r = fabsf(bus[busIdx(13, nf, f)]);
                const float m = l > r ? l : r;
                if (b < 200 && m > attackPeak)
                    attackPeak = m;
                if (b >= 9800 && m > tailPeak)
                    tailPeak = m;
            }
        }
        // Must trigger an audible attack and then decay completely to silence (no stuck note)
        assert(attackPeak > 0.1f);
        assert(tailPeak < 1.0e-3f);

        // 2. Same-block Note Off then Note On retriggers and holds while key is down
        factory->midiMessage(alg, 0x90, 60, 110);
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 60, 0);
        factory->midiMessage(alg, 0x90, 67, 110);
        float retriggerPeak = 0.0f;
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = fabsf(bus[busIdx(12, nf, f)]);
                if (v > retriggerPeak)
                    retriggerPeak = v;
            }
        }
        assert(retriggerPeak > 0.1f);

        // 3. Sustain pedal holds same-block Note On/Off until CC 64 released
        factory->midiMessage(alg, 0x80, 67, 0);
        for (int b = 0; b < 3000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0xB0, 64, 127);
        factory->midiMessage(alg, 0x90, 60, 110);
        factory->midiMessage(alg, 0x80, 60, 0);
        float sustainedPeak = 0.0f;
        for (int b = 0; b < 2000; ++b) { // 1.0 s while pedal held
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1900) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > sustainedPeak)
                        sustainedPeak = v;
                }
            }
        }
        assert(sustainedPeak > 0.1f);

        factory->midiMessage(alg, 0xB0, 64, 0);
        float postSustainPeak = 0.0f;
        for (int b = 0; b < 10000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 9800) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > postSustainPeak)
                        postSustainPeak = v;
                }
            }
        }
        assert(postSustainPeak < 1.0e-3f);
    }
}

static void testMidiReleasePitchWithPitchCvTranspose(const _NT_factory* factory,
                                                     const _NT_algorithmMemoryPtrs& ptrs,
                                                     const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    for (int eng = 0; eng < kNumEngines; ++eng) {
        // 1. Gate CV = None, Pitch CV assigned (0 V and +0.5 V): release tail keeps note + transpose
        const float pitchVolts[] = { 0.0f, 0.5f };
        const float expectedHz[] = { 523.25f, 739.99f }; // MIDI 72 and MIDI 78

        for (int t = 0; t < 2; ++t) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, eng, 0);
            vals[kParamPitchCv] = 1;
            vals[kParamGateCv] = 0;
            vals[kParamZeroVoltNote] = 48; // 130.81 Hz
            factory->parameterChanged(alg, kParamZeroVoltNote);

            // Set maximum release so release tail is strong and easy to measure
            if (eng == kEngineVector) {
                vals[kParamVRelease] = kLogParamMax;
                factory->parameterChanged(alg, kParamVRelease);
            } else if (eng == kEngineHalyard) {
                vals[kParamHE2Release] = kLogParamMax;
                factory->parameterChanged(alg, kParamHE2Release);
            } else {
                vals[kParamSRelease] = kLogParamMax;
                factory->parameterChanged(alg, kParamSRelease);
            }

            // Hold MIDI note 72 for 200 ms
            factory->midiMessage(alg, 0x90, 72, 110);
            std::vector<float> heldCapture;
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f)
                    bus[busIdx(0, nf, f)] = pitchVolts[t];
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f)
                        heldCapture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float heldFreq = measureDominantFreq(heldCapture, 0, heldCapture.size(), sr);
            assert(fabsf(heldFreq - expectedHz[t]) / expectedHz[t] < 0.01f);

            // Release MIDI note 72 and capture 100..250 ms into the release tail
            factory->midiMessage(alg, 0x80, 72, 0);
            std::vector<float> releaseCapture;
            for (int b = 0; b < 500; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f)
                    bus[busIdx(0, nf, f)] = pitchVolts[t];
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f)
                        releaseCapture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float relFreq = measureDominantFreq(releaseCapture, 0, releaseCapture.size(), sr);
            assert(fabsf(relFreq - expectedHz[t]) / expectedHz[t] < 0.01f);
        }

        // 2. CV Gate high, Pitch CV = None: 0V Note before MIDI, then latched MIDI note after Note Off
        {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, eng, 0);
            vals[kParamPitchCv] = 0;
            vals[kParamGateCv] = 2;
            vals[kParamZeroVoltNote] = 48; // 130.81 Hz
            factory->parameterChanged(alg, kParamZeroVoltNote);

            std::vector<float> capture;
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f)
                    bus[busIdx(1, nf, f)] = 5.0f;
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f)
                        capture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float initFreq = measureDominantFreq(capture, 0, capture.size(), sr);
            assert(fabsf(initFreq - 130.81f) / 130.81f < 0.015f);

            // Play and release MIDI note 72 while CV Gate stays high -> stays latched at 523.25 Hz
            factory->midiMessage(alg, 0x90, 72, 100);
            for (int b = 0; b < 100; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f)
                    bus[busIdx(1, nf, f)] = 5.0f;
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, 72, 0);
            capture.clear();
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f)
                    bus[busIdx(1, nf, f)] = 5.0f;
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f)
                        capture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float latchedFreq = measureDominantFreq(capture, 0, capture.size(), sr);
            assert(fabsf(latchedFreq - 523.25f) / 523.25f < 0.01f);
        }
    }
}

static void testAccentThresholdAcrossAllEngines(const _NT_factory* factory,
                                                const _NT_algorithmMemoryPtrs& ptrs,
                                                const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    auto renderAccentCase = [&](int eng, float accVolts, int16_t threshRaw,
                                bool clearRoutes, bool addMatrixAmpRoute,
                                std::vector<float>& outSamples) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, static_cast<int16_t>(eng));
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamGateCv, 2);
        setP(kParamAccentCv, 3);
        setP(kParamAccentThresh, threshRaw);

        if (clearRoutes) {
            if (eng == kEngineVector) {
                for (int s = 0; s < 8; ++s)
                    setP(kParamVR1Src + s * 3, 0);
                if (addMatrixAmpRoute) {
                    setP(kParamVR1Src, 3); // Accent
                    setP(kParamVR1Dst, 3); // VCA
                    setP(kParamVR1Amt, 100);
                }
            } else if (eng == kEngineHalyard) {
                for (int s = 0; s < 8; ++s)
                    setP(kParamHR1Src + s * 3, 0);
                if (addMatrixAmpRoute) {
                    setP(kParamHR1Src, 13); // Accent
                    setP(kParamHR1Dst, 10); // Amp
                    setP(kParamHR1Amt, 100);
                }
            } else {
                for (int s = 0; s < 8; ++s)
                    setP(kParamSR1Src + s * 3, 0);
                if (addMatrixAmpRoute) {
                    setP(kParamSR1Src, 4); // Accent
                    setP(kParamSR1Dst, 4); // Level
                    setP(kParamSR1Amt, 100);
                }
            }
        }

        outSamples.clear();
        outSamples.reserve(300 * nf);
        for (int b = 0; b < 300; ++b) { // 150 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(1, nf, f)] = 5.0f;
                bus[busIdx(2, nf, f)] = accVolts;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f)
                outSamples.push_back(bus[busIdx(12, nf, f)]);
        }
    };

    auto computeRms = [](const std::vector<float>& s, size_t start) {
        double sum = 0.0;
        for (size_t i = start; i < s.size(); ++i)
            sum += static_cast<double>(s[i]) * static_cast<double>(s[i]);
        return sqrtf(static_cast<float>(sum / static_cast<double>(s.size() - start)));
    };

    for (int eng = 0; eng < kNumEngines; ++eng) {
        // 1. Fixed Accent CV = 2.0 V: moving Accent thresh 0.5 V (5) vs 5.0 V (50) changes output
        std::vector<float> belowThresh, aboveThresh, full5V;
        renderAccentCase(eng, 2.0f, 5, false, false, belowThresh);  // 2.0 V >= 0.5 V -> accented
        renderAccentCase(eng, 2.0f, 50, false, false, aboveThresh); // 2.0 V < 5.0 V -> unaccented
        float maxDiff = 0.0f;
        for (size_t i = 0; i < belowThresh.size(); ++i) {
            const float d = fabsf(belowThresh[i] - aboveThresh[i]);
            if (d > maxDiff)
                maxDiff = d;
        }
        assert(maxDiff > 0.15f);
        assert(computeRms(belowThresh, 1200) > computeRms(aboveThresh, 1200) * 1.15f);

        // 2. With routes cleared, 2.0 V >= 0.5 V gives the EXACT full hard-wired accent of 5.0 V >= 2.5 V
        renderAccentCase(eng, 2.0f, 5, true, false, belowThresh);
        renderAccentCase(eng, 5.0f, 25, true, false, full5V);
        float maxHardDiff = 0.0f;
        for (size_t i = 0; i < belowThresh.size(); ++i) {
            const float d = fabsf(belowThresh[i] - full5V[i]);
            if (d > maxHardDiff)
                maxHardDiff = d;
        }
        assert(maxHardDiff < 1.0e-4f);

        // 3. Matrix Accent source still tracks continuous 0..5 V even when both voltages are below thresh
        std::vector<float> lowCont, highCont;
        renderAccentCase(eng, 1.0f, 50, true, true, lowCont);  // 0.2 continuous, hard accent OFF
        renderAccentCase(eng, 4.0f, 50, true, true, highCont); // 0.8 continuous, hard accent OFF
        assert(computeRms(highCont, 1200) > computeRms(lowCont, 1200) * 1.15f);
    }
}

static void testEngineSwitchClickSafety(const _NT_factory* factory,
                                        const _NT_algorithmMemoryPtrs& ptrs,
                                        const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    auto configureAllThreeSine = [&](_NT_algorithm* alg, std::vector<int16_t>& vals,
                                     bool distinctOctaves) {
        configureCleanSinePatch(factory, alg, vals, kEngineVector, 0);
        configureCleanSinePatch(factory, alg, vals, kEngineHalyard, 0);
        configureCleanSinePatch(factory, alg, vals, kEngineStrata, 0);
        if (distinctOctaves) {
            // Distinct pitches on MIDI 48: Vector=130.8 Hz (8'), Halyard=261.6 Hz (4'), Strata=392.0 Hz (+19 st)
            vals[kParamVOctA] = 2; // 8' -> 130.81 Hz
            factory->parameterChanged(alg, kParamVOctA);
            vals[kParamHO1Oct] = 3; // 4' -> 261.63 Hz
            factory->parameterChanged(alg, kParamHO1Oct);
            vals[kParamSWaveB] = 3; // Sine
            vals[kParamSMixAB] = 100;
            vals[kParamSTuneB] = 1900; // +19 st -> 392.00 Hz
            factory->parameterChanged(alg, kParamSWaveB);
            factory->parameterChanged(alg, kParamSMixAB);
            factory->parameterChanged(alg, kParamSTuneB);
        }
    };

    // 1. All 6 directed engine pairs on a held low sine note at Volume=100 across 40 switch phases
    for (int fromEng = 0; fromEng < kNumEngines; ++fromEng) {
        for (int toEng = 0; toEng < kNumEngines; ++toEng) {
            if (fromEng == toEng)
                continue;

            float worstSteadyStep = 0.0f;
            float worstSwitchBoundaryJump = 0.0f;
            float worstFadeStep = 0.0f;

            for (int phaseIdx = 0; phaseIdx < 40; ++phaseIdx) {
                std::vector<int16_t> vals;
                _NT_algorithm* alg = nullptr;
                initFreshPlugin(factory, ptrs, req, vals, alg);
                configureAllThreeSine(alg, vals, false);
                vals[kParamEngine] = static_cast<int16_t>(fromEng);
                factory->parameterChanged(alg, kParamEngine);

                factory->midiMessage(alg, 0x90, 48, 127); // C3 = 130.81 Hz

                const int settleBlocks = 120 + phaseIdx; // vary switch phase across wave cycle
                float prevL = 0.0f;
                for (int b = 0; b < settleBlocks; ++b) {
                    memset(bus.data(), 0, bus.size() * sizeof(float));
                    factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        if (b >= 60 && (b > 60 || f > 0)) {
                            const float d = fabsf(l - prevL);
                            if (d > worstSteadyStep)
                                worstSteadyStep = d;
                        }
                        prevL = l;
                    }
                }

                // Switch engine
                vals[kParamEngine] = static_cast<int16_t>(toEng);
                factory->parameterChanged(alg, kParamEngine);

                for (int b = 0; b < 40; ++b) { // 20 ms covering full 12 ms fade + settle
                    memset(bus.data(), 0, bus.size() * sizeof(float));
                    factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        const float d = fabsf(l - prevL);
                        if (b == 0 && f == 0 && d > worstSwitchBoundaryJump)
                            worstSwitchBoundaryJump = d;
                        if (d > worstFadeStep)
                            worstFadeStep = d;
                        prevL = l;
                    }
                }
            }
            // Boundary step must match steady-state step (old bug jumped 0.419-1.308 V!)
            assert(worstSwitchBoundaryJump <= worstSteadyStep * 1.35f + 0.005f);
            assert(worstFadeStep < 0.12f);
        }
    }

    // 2. Second engine change 3 ms into an active crossfade: zero jump & lands on final engine
    const int sequences[][3] = {
        { kEngineVector, kEngineHalyard, kEngineVector }, // switch back mid-fade
        { kEngineHalyard, kEngineStrata, kEngineHalyard },
        { kEngineStrata, kEngineVector, kEngineStrata },
        { kEngineVector, kEngineHalyard, kEngineStrata }, // switch onward mid-fade
        { kEngineHalyard, kEngineVector, kEngineStrata },
        { kEngineStrata, kEngineHalyard, kEngineVector },
    };
    const float expectedEngHz[kNumEngines] = { 130.81f, 261.63f, 392.00f };

    for (size_t s = 0; s < sizeof(sequences) / sizeof(sequences[0]); ++s) {
        const int e0 = sequences[s][0];
        const int e1 = sequences[s][1];
        const int e2 = sequences[s][2];

        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureAllThreeSine(alg, vals, true);
        vals[kParamEngine] = static_cast<int16_t>(e0);
        factory->parameterChanged(alg, kParamEngine);

        factory->midiMessage(alg, 0x90, 48, 127);
        float prevL = 0.0f;
        for (int b = 0; b < 120; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            prevL = bus[busIdx(12, nf, nf - 1)];
        }

        // First switch e0 -> e1
        vals[kParamEngine] = static_cast<int16_t>(e1);
        factory->parameterChanged(alg, kParamEngine);

        float maxDoubleSwitchStep = 0.0f;
        for (int b = 0; b < 6; ++b) { // 3 ms into 12 ms fade
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float l = bus[busIdx(12, nf, f)];
                const float d = fabsf(l - prevL);
                if (d > maxDoubleSwitchStep)
                    maxDoubleSwitchStep = d;
                prevL = l;
            }
        }

        // Second switch e1 -> e2 mid-fade
        vals[kParamEngine] = static_cast<int16_t>(e2);
        factory->parameterChanged(alg, kParamEngine);

        std::vector<float> finalCapture;
        for (int b = 0; b < 240; ++b) { // 120 ms (covers both fades + steady capture)
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float l = bus[busIdx(12, nf, f)];
                const float d = fabsf(l - prevL);
                if (d > maxDoubleSwitchStep)
                    maxDoubleSwitchStep = d;
                prevL = l;
                if (b >= 120)
                    finalCapture.push_back(l);
            }
        }
        // Old code jumped 1.1-2.0 V here; with deferred fade + limiter crossfade max step is tiny
        assert(maxDoubleSwitchStep < 0.25f);
        // Must land cleanly on the last selected engine e2
        const float finalFreq = measureDominantFreq(finalCapture, 0, finalCapture.size(), sr);
        assert(fabsf(finalFreq - expectedEngHz[e2]) / expectedEngHz[e2] < 0.015f);
    }

    // 3. Delay and reverb tails keep a continuous level across a switch (Halyard -> Strata/Vector)
    const int tailTargets[] = { kEngineStrata, kEngineVector };
    for (int t = 0; t < 2; ++t) {
        for (int matchDelayTime = 0; matchDelayTime < 2; ++matchDelayTime) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureAllThreeSine(alg, vals, false);
            vals[kParamEngine] = kEngineHalyard;
            vals[kParamHTrim] = 250;        // hot FX tail (~1.5-2.5 V) to stress limiter transition
            vals[kParamHE2Release] = 0;     // fast 10 ms release so voice drops out quickly
            vals[kParamHDelayTime] = 100;   // 100 ms echo
            vals[kParamHDelayFb] = 65;      // 65% feedback
            vals[kParamHDelayMix] = 75;     // strong delay tail
            vals[kParamHRevDecay] = 700;    // long reverb tail
            vals[kParamHRevMix] = 80;       // strong reverb tail
            if (matchDelayTime != 0) {
                vals[kParamSEchoTime] = 100;
                vals[kParamVEchoTime] = 100;
                factory->parameterChanged(alg, kParamSEchoTime);
                factory->parameterChanged(alg, kParamVEchoTime);
            }
            factory->parameterChanged(alg, kParamEngine);
            factory->parameterChanged(alg, kParamHTrim);
            factory->parameterChanged(alg, kParamHE2Release);
            factory->parameterChanged(alg, kParamHDelayTime);
            factory->parameterChanged(alg, kParamHDelayFb);
            factory->parameterChanged(alg, kParamHDelayMix);
            factory->parameterChanged(alg, kParamHRevDecay);
            factory->parameterChanged(alg, kParamHRevMix);

            // Play a 120 ms note, then release and let dry voice silence while FX tail rings
            factory->midiMessage(alg, 0x90, 48, 127);
            for (int b = 0; b < 240; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, 48, 0);

            float prevL = 0.0f;
            float preTailMaxStep = 0.0f;
            double preTailEnergy = 0.0;
            for (int b = 0; b < 240; ++b) { // 120 ms into tail
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    if (b >= 180) {
                        const float d = fabsf(l - prevL);
                        if (d > preTailMaxStep)
                            preTailMaxStep = d;
                        preTailEnergy += static_cast<double>(l) * static_cast<double>(l);
                    }
                    prevL = l;
                }
            }
            const float preTailRms = sqrtf(static_cast<float>(preTailEnergy / (60.0 * nf)));
            assert(preTailRms > 0.5f);

            // Switch away from Halyard mid-tail
            vals[kParamEngine] = static_cast<int16_t>(tailTargets[t]);
            factory->parameterChanged(alg, kParamEngine);

            float switchBoundaryJump = 0.0f;
            float postTailMaxStep = 0.0f;
            double postTailEnergy = 0.0;
            for (int b = 0; b < 60; ++b) { // 30 ms across fade & post-fade tail
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    const float d = fabsf(l - prevL);
                    if (b == 0 && f == 0)
                        switchBoundaryJump = d;
                    if (d > postTailMaxStep)
                        postTailMaxStep = d;
                    postTailEnergy += static_cast<double>(l) * static_cast<double>(l);
                    prevL = l;
                }
            }
            const float postTailRms = sqrtf(static_cast<float>(postTailEnergy / (60.0 * nf)));
            assert(postTailRms > 0.3f);
            assert(switchBoundaryJump <= preTailMaxStep * 1.5f + 0.02f);
            if (matchDelayTime != 0) {
                assert(postTailMaxStep <= preTailMaxStep * 1.8f + 0.03f);
            } else {
                // Allow gentle Doppler slope increase during 45 ms delay-time slew, still no click
                assert(postTailMaxStep < 0.35f);
            }
        }
    }
}

static void testEngineSwitchDelayTailScaling(const _NT_factory* factory,
                                             const _NT_algorithmMemoryPtrs& ptrs,
                                             const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // 1. Silent case: Halyard with Delay Mix 0%, Reverb Mix 0%, min E2 Release -> switch to Vector/Strata
    const int targets[2] = { kEngineVector, kEngineStrata };
    for (int t = 0; t < 2; ++t) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, kEngineHalyard);
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamHDelayMix, 0);
        setP(kParamHRevMix, 0);
        setP(kParamHE2Release, 0);
        setP(kParamVEchoMix, 0);
        setP(kParamSEchoMix, 0);
        for (int s = 0; s < 8; ++s) {
            setP(kParamVR1Src + s * 3, 0);
            setP(kParamSR1Src + s * 3, 0);
        }

        // Play MIDI 60 for 150 ms
        factory->midiMessage(alg, 0x90, 60, 110);
        float notePeak = 0.0f;
        for (int b = 0; b < 300; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = fabsf(bus[busIdx(12, nf, f)]);
                if (v > notePeak)
                    notePeak = v;
            }
        }
        assert(notePeak > 0.3f);

        // Release and wait 100 ms; confirm silence in last 20 ms before switch
        factory->midiMessage(alg, 0x80, 60, 0);
        float preSwitchPeak = 0.0f;
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 160) {
                for (size_t f = 0; f < nf; ++f) {
                    const float l = fabsf(bus[busIdx(12, nf, f)]);
                    const float r = fabsf(bus[busIdx(13, nf, f)]);
                    const float m = l > r ? l : r;
                    if (m > preSwitchPeak)
                        preSwitchPeak = m;
                }
            }
        }
        assert(preSwitchPeak < 1.0e-3f);

        // Switch to Vector or Strata with no note held; render 1000 ms (multiple delay periods)
        setP(kParamEngine, static_cast<int16_t>(targets[t]));
        float postSwitchPeak = 0.0f;
        for (int b = 0; b < 2000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float l = fabsf(bus[busIdx(12, nf, f)]);
                const float r = fabsf(bus[busIdx(13, nf, f)]);
                const float m = l > r ? l : r;
                if (m > postSwitchPeak)
                    postSwitchPeak = m;
            }
        }
        assert(postSwitchPeak < 1.0e-3f);
    }

    // 2. Audible echo tail bridging: Halyard -> Vector/Strata (incoming Echo Mix = 0%)
    for (int t = 0; t < 2; ++t) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, kEngineHalyard);
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamHE2Release, 0);
        setP(kParamHDelayTime, 120);
        setP(kParamHDelayFb, 65);
        setP(kParamHDelayMix, 70);
        setP(kParamHRevMix, 0);
        setP(kParamVEchoTime, 120);
        setP(kParamVEchoRepeat, 65);
        setP(kParamVEchoMix, 0);
        setP(kParamSEchoTime, 120);
        setP(kParamSEchoRegen, 65);
        setP(kParamSEchoMix, 0);
        for (int s = 0; s < 8; ++s) {
            setP(kParamVR1Src + s * 3, 0);
            setP(kParamSR1Src + s * 3, 0);
        }

        // Play 80 ms note, release, wait 100 ms so dry voice ends and echo #1 is ringing
        factory->midiMessage(alg, 0x90, 60, 110);
        for (int b = 0; b < 160; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 60, 0);
        float preEchoPeak = 0.0f;
        for (int b = 0; b < 240; ++b) { // 120 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 120) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > preEchoPeak)
                        preEchoPeak = v;
                }
            }
        }
        assert(preEchoPeak > 0.25f);

        // Switch to Vector or Strata; echo tail must continue at comparable level (not cleared)
        setP(kParamEngine, static_cast<int16_t>(targets[t]));
        float postEchoPeak = 0.0f;
        for (int b = 0; b < 300; ++b) { // 150 ms (>1 echo repeat)
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 60) { // after 30 ms (> 12 ms crossfade)
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > postEchoPeak)
                        postEchoPeak = v;
                }
            }
        }
        assert(postEchoPeak > preEchoPeak * 0.30f);
        assert(postEchoPeak < preEchoPeak * 1.60f);
    }

    // 3. Reverse audible tail bridging: Vector/Strata -> Halyard (with H: Delay Mix = 0%, Reverb Mix = 0%)
    for (int src = 0; src < 2; ++src) {
        const int srcEng = targets[src];
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, static_cast<int16_t>(srcEng));
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamVRelease, 0);
        setP(kParamVEchoTime, 120);
        setP(kParamVEchoRepeat, 65);
        setP(kParamVEchoMix, 70);
        setP(kParamSRelease, 0);
        setP(kParamSEchoTime, 120);
        setP(kParamSEchoRegen, 65);
        setP(kParamSEchoMix, 70);
        setP(kParamHDelayTime, 120);
        setP(kParamHDelayFb, 65);
        setP(kParamHDelayMix, 0); // default 0% must NOT mute an already-audible echo tail
        setP(kParamHRevMix, 0);
        for (int s = 0; s < 8; ++s) {
            setP(kParamVR1Src + s * 3, 0);
            setP(kParamSR1Src + s * 3, 0);
        }

        // Play 80 ms note, release, measure echo #1 peak after dry voice ends
        factory->midiMessage(alg, 0x90, 60, 110);
        for (int b = 0; b < 160; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 60, 0);
        float preEchoPeak = 0.0f;
        for (int b = 0; b < 240; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 120) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > preEchoPeak)
                        preEchoPeak = v;
                }
            }
        }
        assert(preEchoPeak > 0.20f);

        // Switch to Halyard (Delay Mix 0%); check echo continues past 30..180 ms
        setP(kParamEngine, kEngineHalyard);
        float postEchoPeak = 0.0f;
        for (int b = 0; b < 360; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 60) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > postEchoPeak)
                        postEchoPeak = v;
                }
            }
        }
        assert(postEchoPeak > preEchoPeak * 0.30f);
        assert(postEchoPeak < preEchoPeak * 2.00f);
    }

    // 4. Within Halyard: H: Delay Mix controls both echo level and echo's share of reverb input
    {
        auto measureHalyardEcho = [&](int16_t delayMixPct, int16_t revMixPct,
                                      int16_t delayTimeMs, float& outEchoPeak,
                                      float& outStereoDiffRms) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            auto setP = [&](int p, int16_t v) {
                vals[static_cast<size_t>(p)] = v;
                factory->parameterChanged(alg, p);
            };
            setP(kParamEngine, kEngineHalyard);
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            setP(kParamHE2Release, 0);
            setP(kParamHDelayTime, delayTimeMs);
            setP(kParamHDelayFb, 0);
            setP(kParamHDelayMix, delayMixPct);
            setP(kParamHRevDecay, 0); // 0.3 s fast decay so dry reverb drops before 500 ms echo
            setP(kParamHRevMix, revMixPct);

            // Short 40 ms note
            factory->midiMessage(alg, 0x90, 60, 110);
            for (int b = 0; b < 80; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, 60, 0);

            const int startBlock = static_cast<int>(delayTimeMs) * 2 - 80;
            const int endBlock = startBlock + 260;
            outEchoPeak = 0.0f;
            double diffSq = 0.0;
            size_t diffCount = 0;
            for (int b = 0; b < endBlock; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= startBlock) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        const float r = bus[busIdx(13, nf, f)];
                        const float m = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
                        if (m > outEchoPeak)
                            outEchoPeak = m;
                        const double d = static_cast<double>(l - r);
                        diffSq += d * d;
                        ++diffCount;
                    }
                }
            }
            outStereoDiffRms = sqrtf(static_cast<float>(diffSq / static_cast<double>(diffCount)));
        };

        float peak0 = 0.0f, peak35 = 0.0f, peak70 = 0.0f, dummy = 0.0f;
        measureHalyardEcho(0, 0, 150, peak0, dummy);
        measureHalyardEcho(35, 0, 150, peak35, dummy);
        measureHalyardEcho(70, 0, 150, peak70, dummy);
        assert(peak0 < 1.0e-3f);
        assert(peak35 > 0.15f);
        assert(peak70 > peak35 * 1.5f);

        // Stereo difference |L - R| isolates reverb response when the 500 ms echo arrives
        float revDiff0 = 0.0f, revDiff80 = 0.0f;
        measureHalyardEcho(0, 80, 500, dummy, revDiff0);
        measureHalyardEcho(80, 80, 500, dummy, revDiff80);
        assert(revDiff80 > 0.05f);
        assert(revDiff80 > revDiff0 * 3.0f);
    }
}

static void testHeldNoteEngineSwitchSustainAndDecay(const _NT_factory* factory,
                                                    const _NT_algorithmMemoryPtrs& ptrs,
                                                    const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // 1. Switch into EVERY engine with Sustain 0% and FX mixes 0% while MIDI 48 is held:
    //    must decay cleanly to silence (no drone).
    for (int targetEng = 0; targetEng < kNumEngines; ++targetEng) {
        const int startEng = (targetEng + 1) % kNumEngines;
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, static_cast<int16_t>(startEng));
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamVSustain, 0);
        setP(kParamVEchoMix, 0);
        setP(kParamHE1Sustain, 0);
        setP(kParamHE2Sustain, 0);
        setP(kParamHDelayMix, 0);
        setP(kParamHRevMix, 0);
        setP(kParamSSustain, 0);
        setP(kParamSEchoMix, 0);
        for (int s = 0; s < 8; ++s) {
            setP(kParamVR1Src + s * 3, 0);
            setP(kParamHR1Src + s * 3, 0);
            setP(kParamSR1Src + s * 3, 0);
        }

        // Hold MIDI 48 for 2 s in outgoing engine, then switch to targetEng while still held
        factory->midiMessage(alg, 0x90, 48, 110);
        for (int b = 0; b < 4000; ++b) { // 2 s
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        setP(kParamEngine, static_cast<int16_t>(targetEng));

        // Render 6 s (12000 blocks) and measure peak over final 100 ms
        float latePeak = 0.0f;
        for (int b = 0; b < 12000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 11800) {
                for (size_t f = 0; f < nf; ++f) {
                    const float l = fabsf(bus[busIdx(12, nf, f)]);
                    const float r = fabsf(bus[busIdx(13, nf, f)]);
                    const float m = l > r ? l : r;
                    if (m > latePeak)
                        latePeak = m;
                }
            }
        }
        assert(latePeak < 1.0e-3f);
    }

    // 2. Switching to Halyard at E2 Sustain 0% decays at the E2 Decay rate (fast vs slow)
    {
        auto renderHalyardSwitchDecay = [&](int16_t e2DecayRaw, float& outMidPeak,
                                            float& outLatePeak) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            auto setP = [&](int p, int16_t v) {
                vals[static_cast<size_t>(p)] = v;
                factory->parameterChanged(alg, p);
            };
            setP(kParamEngine, kEngineVector);
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            setP(kParamVEchoMix, 0);
            setP(kParamHDelayMix, 0);
            setP(kParamHRevMix, 0);
            setP(kParamHE1Sustain, 0);
            setP(kParamHE2Sustain, 0);
            setP(kParamHE2Decay, e2DecayRaw);
            for (int s = 0; s < 8; ++s)
                setP(kParamVR1Src + s * 3, 0);

            factory->midiMessage(alg, 0x90, 48, 110);
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            setP(kParamEngine, kEngineHalyard);

            outMidPeak = 0.0f;
            outLatePeak = 0.0f;
            for (int b = 0; b < 20000; ++b) { // 10 s
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (b >= 300 && b < 400 && v > outMidPeak) // 150..200 ms after switch
                        outMidPeak = v;
                    if (b >= 19800 && v > outLatePeak) // 9.9..10.0 s after switch
                        outLatePeak = v;
                }
            }
        };

        float fastMid = 0.0f, fastLate = 0.0f;
        float slowMid = 0.0f, slowLate = 0.0f;
        renderHalyardSwitchDecay(240, fastMid, fastLate); // ~50 ms
        renderHalyardSwitchDecay(820, slowMid, slowLate); // ~2.4 s (Bell Foundry scale)
        assert(fastMid < 0.02f);
        assert(slowMid > 0.15f);
        assert(fastLate < 1.0e-3f);
        assert(slowLate < 1.0e-3f);
    }

    // 3. With H: E2 Sustain above 20% (65%), switching to Halyard continues at the set sustain level
    {
        auto measureSteadyRms = [&](bool viaSwitch) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            auto setP = [&](int p, int16_t v) {
                vals[static_cast<size_t>(p)] = v;
                factory->parameterChanged(alg, p);
            };
            setP(kParamEngine, static_cast<int16_t>(viaSwitch ? kEngineVector : kEngineHalyard));
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            setP(kParamVEchoMix, 0);
            setP(kParamHDelayMix, 0);
            setP(kParamHRevMix, 0);
            setP(kParamHE1Decay, 200);
            setP(kParamHE1Sustain, 40);
            setP(kParamHE2Decay, 200);
            setP(kParamHE2Sustain, 65);
            for (int s = 0; s < 8; ++s)
                setP(kParamVR1Src + s * 3, 0);

            factory->midiMessage(alg, 0x90, 48, 110);
            for (int b = 0; b < 600; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            if (viaSwitch) {
                setP(kParamEngine, kEngineHalyard);
            }
            double sumSq = 0.0;
            size_t count = 0;
            for (int b = 0; b < 2000; ++b) { // 1 s
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 1600) {
                    for (size_t f = 0; f < nf; ++f) {
                        const double s = static_cast<double>(bus[busIdx(12, nf, f)]);
                        sumSq += s * s;
                        ++count;
                    }
                }
            }
            return sqrtf(static_cast<float>(sumSq / static_cast<double>(count)));
        };

        const float directRms = measureSteadyRms(false);
        const float switchedRms = measureSteadyRms(true);
        assert(directRms > 0.25f);
        assert(fabsf(switchedRms - directRms) / directRms < 0.02f);
    }
}

static void testSoftVsHardPanicWithCvGateAndMidi(const _NT_factory* factory,
                                                 const _NT_algorithmMemoryPtrs& ptrs,
                                                 const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // 1. With Gate CV assigned and held high, CC 123, MIDI Stop (0xFC), and MIDI channel change
    //    leave the note sounding in ALL THREE engines, with no envelope retrigger, and remove bend.
    for (int eng = 0; eng < kNumEngines; ++eng) {
        for (int ev = 0; ev < 3; ++ev) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, eng, 0);
            vals[kParamPitchCv] = 1;
            vals[kParamGateCv] = 2;
            vals[kParamZeroVoltNote] = 48;
            vals[kParamBendRange] = 2;
            vals[kParamVSustain] = 50;
            vals[kParamVDecay] = 150;
            vals[kParamHE2Sustain] = 50;
            vals[kParamHE2Decay] = 150;
            vals[kParamSSustain] = 50;
            vals[kParamSDecay] = 150;
            factory->parameterChanged(alg, kParamZeroVoltNote);
            factory->parameterChanged(alg, kParamBendRange);
            factory->parameterChanged(alg, kParamVSustain);
            factory->parameterChanged(alg, kParamVDecay);
            factory->parameterChanged(alg, kParamHE2Sustain);
            factory->parameterChanged(alg, kParamHE2Decay);
            factory->parameterChanged(alg, kParamSSustain);
            factory->parameterChanged(alg, kParamSDecay);

            // Hold CV Gate = 5 V, Pitch CV = 1 V (MIDI 60 = 261.63 Hz) for 500 ms until settled
            float sustainPeak = 0.0f;
            for (int b = 0; b < 1000; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = 1.0f;
                    bus[busIdx(1, nf, f)] = 5.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float v = fabsf(bus[busIdx(12, nf, f)]);
                        if (v > sustainPeak)
                            sustainPeak = v;
                    }
                }
            }
            assert(sustainPeak > 0.3f);

            // Add active MIDI state (held note, sustain, pitch bend +2 st -> 293.66 Hz, CC 1)
            factory->midiMessage(alg, 0xB0, 64, 127);
            factory->midiMessage(alg, 0x90, 72, 90);
            factory->midiMessage(alg, 0xB0, 1, 127);
            factory->midiMessage(alg, 0xE0, 0x7F, 0x7F);
            std::vector<float> bentCapture;
            for (int b = 0; b < 200; ++b) { // 100 ms
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = 1.0f;
                    bus[busIdx(1, nf, f)] = 5.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 100) {
                    for (size_t f = 0; f < nf; ++f)
                        bentCapture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float bentFreq = measureDominantFreq(bentCapture, 0, bentCapture.size(), sr);
            assert(fabsf(bentFreq - 293.66f) / 293.66f < 0.01f);

            // Trigger soft-panic event while Gate CV remains held at 5 V
            if (ev == 0) {
                factory->midiMessage(alg, 0xB0, 123, 0);
            } else if (ev == 1) {
                factory->midiRealtime(alg, 0xFC);
            } else {
                vals[kParamMidiChannel] = 2;
                factory->parameterChanged(alg, kParamMidiChannel);
            }

            // Render 2 s (4000 blocks): check no retrigger spike and note keeps sounding at 261.63 Hz
            float maxPostPeak = 0.0f;
            float latePeak = 0.0f;
            std::vector<float> postCapture;
            for (int b = 0; b < 4000; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = 1.0f;
                    bus[busIdx(1, nf, f)] = 5.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                for (size_t f = 0; f < nf; ++f) {
                    const float v = bus[busIdx(12, nf, f)];
                    const float av = fabsf(v);
                    if (av > maxPostPeak)
                        maxPostPeak = av;
                    if (b >= 3800) {
                        if (av > latePeak)
                            latePeak = av;
                        postCapture.push_back(v);
                    }
                }
            }
            assert(latePeak > sustainPeak * 0.85f);
            assert(maxPostPeak < sustainPeak * 1.15f); // no envelope retrigger
            const float postFreq = measureDominantFreq(postCapture, 0, postCapture.size(), sr);
            assert(fabsf(postFreq - 261.63f) / 261.63f < 0.005f);
        }
    }

    // 2. With Gate CV held and Pitch CV = None, soft panic keeps latched MIDI pitch (no jump)
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, kEngineHalyard, 0);
        vals[kParamPitchCv] = 0;
        vals[kParamGateCv] = 2;
        vals[kParamZeroVoltNote] = 48;
        factory->parameterChanged(alg, kParamZeroVoltNote);

        factory->midiMessage(alg, 0x90, 72, 100); // 523.25 Hz
        for (int b = 0; b < 400; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(1, nf, f)] = 5.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        factory->midiRealtime(alg, 0xFC);
        std::vector<float> capture;
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(1, nf, f)] = 5.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 400) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float latchedFreq = measureDominantFreq(capture, 0, capture.size(), sr);
        assert(fabsf(latchedFreq - 523.25f) / 523.25f < 0.005f);
    }

    // 3. With Gate CV = None, CC 123, MIDI Stop (0xFC), and MIDI channel change release MIDI notes
    for (int ev = 0; ev < 3; ++ev) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, kEngineHalyard, 0);
        vals[kParamHE2Release] = 0; // fast release
        factory->parameterChanged(alg, kParamHE2Release);

        factory->midiMessage(alg, 0xB0, 64, 127);
        factory->midiMessage(alg, 0x90, 60, 100);
        float heldPeak = 0.0f;
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 100) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > heldPeak)
                        heldPeak = v;
                }
            }
        }
        assert(heldPeak > 0.3f);

        if (ev == 0) {
            factory->midiMessage(alg, 0xB0, 123, 0);
        } else if (ev == 1) {
            factory->midiRealtime(alg, 0xFC);
        } else {
            vals[kParamMidiChannel] = 3;
            factory->parameterChanged(alg, kParamMidiChannel);
        }

        float afterPeak = 0.0f;
        for (int b = 0; b < 400; ++b) { // 200 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 360) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > afterPeak)
                        afterPeak = v;
                }
            }
        }
        assert(afterPeak < 1.0e-3f);
    }

    // 4. Hard panics (CC 120 and System Reset 0xFF) silence voice + FX immediately and require fresh CV gate
    for (int hp = 0; hp < 2; ++hp) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, kEngineHalyard);
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamPitchCv, 1);
        setP(kParamGateCv, 2);
        setP(kParamHDelayTime, 120);
        setP(kParamHDelayFb, 80);
        setP(kParamHDelayMix, 80);
        setP(kParamHRevDecay, 900);
        setP(kParamHRevMix, 80);
        setP(kParamHE2Release, kLogParamMax); // long release proves fast anti-click fade + FX clear

        // Hold Gate CV = 5 V for 300 ms to build dry voice + delay + reverb
        float activePeak = 0.0f;
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 500) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > activePeak)
                        activePeak = v;
                }
            }
        }
        assert(activePeak > 0.3f);

        if (hp == 0)
            factory->midiMessage(alg, 0xB0, 120, 0);
        else
            factory->midiRealtime(alg, 0xFF);

        // Must silence rapidly (~100 ms) and stay silent even while Gate CV stays 5 V
        float silencedPeak = 0.0f;
        for (int b = 0; b < 400; ++b) { // 200 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) { // 100..200 ms after hard panic
                for (size_t f = 0; f < nf; ++f) {
                    const float l = fabsf(bus[busIdx(12, nf, f)]);
                    const float r = fabsf(bus[busIdx(13, nf, f)]);
                    const float m = l > r ? l : r;
                    if (m > silencedPeak)
                        silencedPeak = m;
                }
            }
        }
        assert(silencedPeak < 1.0e-3f);

        // Drop Gate CV below 1.0 V, then rise above 1.5 V -> plays again cleanly
        for (int b = 0; b < 20; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(0, nf, f)] = 1.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        float resumedPeak = 0.0f;
        for (int b = 0; b < 100; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = fabsf(bus[busIdx(12, nf, f)]);
                if (v > resumedPeak)
                    resumedPeak = v;
            }
        }
        assert(resumedPeak > 0.3f);
    }
}

static void testSustainPedalReleaseTailsAndLatch(const _NT_factory* factory,
                                                 const _NT_algorithmMemoryPtrs& ptrs,
                                                 const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    auto setMaxRelease = [&](_NT_algorithm* alg, std::vector<int16_t>& vals, int eng) {
        if (eng == kEngineVector) {
            vals[kParamVRelease] = kLogParamMax;
            factory->parameterChanged(alg, kParamVRelease);
        } else if (eng == kEngineHalyard) {
            vals[kParamHE2Release] = kLogParamMax;
            factory->parameterChanged(alg, kParamHE2Release);
        } else {
            vals[kParamSRelease] = kLogParamMax;
            factory->parameterChanged(alg, kParamSRelease);
        }
    };

    // 1. Descending & ascending pedal-held notes with no keys held: release tail keeps
    //    the sounding note's pitch across Vector, Halyard, and Strata.
    struct NotePairCase {
        uint8_t firstNote;
        uint8_t secondNote;
        float expectedHz;
    };
    const NotePairCase cases[] = {
        { 64, 60, 261.63f }, // descending (repro case 1)
        { 72, 48, 130.81f }, // descending wide (repro case 2)
        { 60, 64, 329.63f }, // ascending
    };

    for (int eng = 0; eng < kNumEngines; ++eng) {
        for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, eng, 0);
            setMaxRelease(alg, vals, eng);

            factory->midiMessage(alg, 0xB0, 64, 127);
            factory->midiMessage(alg, 0x90, cases[c].firstNote, 120);
            for (int b = 0; b < 100; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, cases[c].firstNote, 0);

            factory->midiMessage(alg, 0x90, cases[c].secondNote, 50);
            std::vector<float> heldCapture;
            for (int b = 0; b < 300; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 120) {
                    for (size_t f = 0; f < nf; ++f)
                        heldCapture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            factory->midiMessage(alg, 0x80, cases[c].secondNote, 0);

            const float heldFreq = measureDominantFreq(heldCapture, 0, heldCapture.size(), sr);
            assert(fabsf(heldFreq - cases[c].expectedHz) / cases[c].expectedHz < 0.015f);

            // Lift sustain pedal and measure pitch 100..250 ms into the release tail
            factory->midiMessage(alg, 0xB0, 64, 0);
            std::vector<float> tailCapture;
            for (int b = 0; b < 500; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f)
                        tailCapture.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            const float tailFreq = measureDominantFreq(tailCapture, 0, tailCapture.size(), sr);
            assert(fabsf(tailFreq - cases[c].expectedHz) / cases[c].expectedHz < 0.015f);
        }
    }

    // 2. Release tail accent/velocity stays with the sounding note (Vector and Strata read
    //    accentFlag during release; older pedal-held note's velocity must not alter the tail).
    const int accEngines[] = { kEngineVector, kEngineStrata };
    for (size_t e = 0; e < 2; ++e) {
        const int eng = accEngines[e];
        double tailRms[2] = { 0.0, 0.0 };
        const uint8_t olderVel[2] = { 40, 120 }; // unaccented vs accented older note

        for (int v = 0; v < 2; ++v) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, eng, 0);
            setMaxRelease(alg, vals, eng);
            if (eng == kEngineVector) {
                vals[kParamVR1Src] = 3; // Accent -> VCA +80%
                vals[kParamVR1Dst] = 3;
                vals[kParamVR1Amt] = 80;
                factory->parameterChanged(alg, kParamVR1Src);
                factory->parameterChanged(alg, kParamVR1Dst);
                factory->parameterChanged(alg, kParamVR1Amt);
            } else {
                vals[kParamSR1Src] = 4; // Accent -> Level +80%
                vals[kParamSR1Dst] = 4;
                vals[kParamSR1Amt] = 80;
                factory->parameterChanged(alg, kParamSR1Src);
                factory->parameterChanged(alg, kParamSR1Dst);
                factory->parameterChanged(alg, kParamSR1Amt);
            }

            factory->midiMessage(alg, 0xB0, 64, 127);
            factory->midiMessage(alg, 0x90, 64, olderVel[v]);
            for (int b = 0; b < 100; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, 64, 0);

            factory->midiMessage(alg, 0x90, 60, 50); // sounding unaccented note
            for (int b = 0; b < 300; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x80, 60, 0);
            factory->midiMessage(alg, 0xB0, 64, 0);

            double sumSq = 0.0;
            size_t count = 0;
            for (int b = 0; b < 500; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const double s = static_cast<double>(bus[busIdx(12, nf, f)]);
                        sumSq += s * s;
                        ++count;
                    }
                }
            }
            tailRms[v] = sqrt(sumSq / static_cast<double>(count));
            assert(tailRms[v] > 0.2);
        }
        assert(fabs(tailRms[1] - tailRms[0]) / tailRms[0] < 0.01);
    }

    // 3. Pedal-up with keys still physically held resumes newest physically held key (all engines)
    for (int eng = 0; eng < kNumEngines; ++eng) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, eng, 0);

        factory->midiMessage(alg, 0xB0, 64, 127);
        factory->midiMessage(alg, 0x90, 60, 80);  // physically held (older)
        for (int b = 0; b < 40; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x90, 67, 110); // physically held (newest -> 392.00 Hz)
        for (int b = 0; b < 40; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x90, 64, 120); // pedal-held
        for (int b = 0; b < 40; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 64, 0);
        factory->midiMessage(alg, 0x90, 48, 50);  // pedal-held sounding note (130.81 Hz)
        for (int b = 0; b < 120; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 48, 0);

        // Lift pedal -> must move directly to note 67 (392.00 Hz) and stay gated
        factory->midiMessage(alg, 0xB0, 64, 0);
        std::vector<float> resumedCapture;
        for (int b = 0; b < 400; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) {
                for (size_t f = 0; f < nf; ++f)
                    resumedCapture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float resumedFreq = measureDominantFreq(resumedCapture, 0, resumedCapture.size(), sr);
        assert(fabsf(resumedFreq - 392.00f) / 392.00f < 0.015f);
    }

    // 4. Gate CV assigned + Pitch CV = None: latched pitch after pedal-up is last sounding MIDI note
    for (int eng = 0; eng < kNumEngines; ++eng) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, eng, 0);
        vals[kParamPitchCv] = 0;
        vals[kParamGateCv] = 2;

        factory->midiMessage(alg, 0xB0, 64, 127);
        factory->midiMessage(alg, 0x90, 72, 120);
        factory->midiMessage(alg, 0x80, 72, 0);
        factory->midiMessage(alg, 0x90, 48, 50);
        factory->midiMessage(alg, 0x80, 48, 0);
        for (int b = 0; b < 120; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(1, nf, f)] = 5.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // Lift pedal while Gate CV stays high -> pitch stays latched at 48 (130.81 Hz)
        factory->midiMessage(alg, 0xB0, 64, 0);
        std::vector<float> latchedCapture;
        for (int b = 0; b < 400; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(1, nf, f)] = 5.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) {
                for (size_t f = 0; f < nf; ++f)
                    latchedCapture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float latchedFreq = measureDominantFreq(latchedCapture, 0, latchedCapture.size(), sr);
        assert(fabsf(latchedFreq - 130.81f) / 130.81f < 0.015f);

        // Drop Gate CV and retrigger -> still plays latched MIDI note 48 (130.81 Hz)
        for (int b = 0; b < 40; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        latchedCapture.clear();
        for (int b = 0; b < 400; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(1, nf, f)] = 5.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) {
                for (size_t f = 0; f < nf; ++f)
                    latchedCapture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float retriggeredFreq = measureDominantFreq(latchedCapture, 0, latchedCapture.size(), sr);
        assert(fabsf(retriggeredFreq - 130.81f) / 130.81f < 0.015f);
    }
}

static void testDetachedCvLateSettlingAndNoisyPitch(const _NT_factory* factory,
                                                    const _NT_algorithmMemoryPtrs& ptrs,
                                                    const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    // Deterministic +-0.5 mV Pitch CV noise generator (cycles uniformly in [-0.5 mV, +0.5 mV])
    struct CvNoiseGen {
        uint32_t state;
        explicit CvNoiseGen(uint32_t seed = 0x13579BDFu) : state(seed) {}
        float nextVolts(float ampVolts) {
            uint32_t x = state;
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            state = x;
            const int32_t s = static_cast<int32_t>(x) >> 8;
            return (static_cast<float>(s) * (1.0f / 8388608.0f)) * ampVolts;
        }
    };

    auto runDetachedCvCase = [&](int engine, int16_t glideMs, bool halyardLegato,
                                 int pitchDelaySamples, float rcTauSec,
                                 float noiseAmpVolts, bool alternatingNoise = false) -> float {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, engine, glideMs);
        vals[kParamPitchCv] = 1;
        vals[kParamGateCv] = 2;
        vals[kParamZeroVoltNote] = 48; // 0 V = C3, 1 V = 261.63 Hz, 2 V = 523.25 Hz
        factory->parameterChanged(alg, kParamZeroVoltNote);
        if (engine == kEngineHalyard) {
            vals[kParamHLegato] = halyardLegato ? 1 : 0;
            factory->parameterChanged(alg, kParamHLegato);
        }

        const float rcCoeff = (rcTauSec > 0.0f)
            ? (1.0f - expf(-1.0f / (rcTauSec * sr)))
            : 1.0f;
        float filtPitch = 1.0f;
        float filtGate = 5.0f;
        CvNoiseGen noise(0x2468ACE1u);
        int noiseSampleIdx = 0;
        auto nextNoiseV = [&]() -> float {
            const int idx = noiseSampleIdx++;
            if (noiseAmpVolts <= 0.0f)
                return 0.0f;
            if (alternatingNoise)
                return (idx & 1) ? noiseAmpVolts : -noiseAmpVolts;
            return noise.nextVolts(noiseAmpVolts);
        };

        // 1. First note at 1 V for 300 ms
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                filtPitch += rcCoeff * (1.0f - filtPitch);
                filtGate += rcCoeff * (5.0f - filtGate);
                bus[busIdx(0, nf, f)] = filtPitch + nextNoiseV();
                bus[busIdx(1, nf, f)] = filtGate;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // 2. Gate low for 300 ms at 1 V
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                filtPitch += rcCoeff * (1.0f - filtPitch);
                filtGate += rcCoeff * (0.0f - filtGate);
                bus[busIdx(0, nf, f)] = filtPitch + nextNoiseV();
                bus[busIdx(1, nf, f)] = filtGate;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        // 3. Detached note: Gate rises to 5 V, Pitch moves to 2 V (optionally late / RC / noisy)
        // Capture 10..30 ms (samples 480..1440 -> blocks 20..60)
        std::vector<float> capture;
        capture.reserve(960);
        int sampleIndex = 0;
        for (int b = 0; b < 60; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                const float rawPitch = (sampleIndex >= pitchDelaySamples) ? 2.0f : 1.0f;
                const float rawGate = 5.0f;
                filtPitch += rcCoeff * (rawPitch - filtPitch);
                filtGate += rcCoeff * (rawGate - filtGate);
                bus[busIdx(0, nf, f)] = filtPitch + nextNoiseV();
                bus[busIdx(1, nf, f)] = filtGate;
                ++sampleIndex;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 20) {
                for (size_t f = 0; f < nf; ++f)
                    capture.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        return measureInterpolatedFreq(capture, 0, capture.size(), sr);
    };

    const float targetHz = 523.25113f; // MIDI 72 (C5)

    // 1. Vector at Glide = 78 ms (default) and 400 ms: late Pitch CV (0, 1, 24 samples)
    const int16_t vecGlides[] = { 78, 400 };
    const int delays[] = { 0, 1, 24 };
    for (size_t g = 0; g < 2; ++g) {
        for (size_t d = 0; d < 3; ++d) {
            const float fClean = runDetachedCvCase(
                kEngineVector, vecGlides[g], true, delays[d], 0.0f, 0.0f);
            assert(fabsf(freqErrorCents(fClean, targetHz)) < 5.0f);

            // Same cases with +-0.5 mV Pitch CV noise
            const float fNoisy = runDetachedCvCase(
                kEngineVector, vecGlides[g], true, delays[d], 0.0f, 0.0005f);
            assert(fabsf(freqErrorCents(fNoisy, targetHz)) < 5.0f);
        }

        // Worst-case alternating +-0.5 mV sample-to-sample noise on aligned detached note
        const float fAltNoisy = runDetachedCvCase(
            kEngineVector, vecGlides[g], true, 0, 0.0f, 0.0005f, true);
        assert(fabsf(freqErrorCents(fAltNoisy, targetHz)) < 5.0f);

        // Shared 20 us and 50 us analog-style one-pole settle on both Pitch CV and Gate CV
        const float fRc20 = runDetachedCvCase(
            kEngineVector, vecGlides[g], true, 0, 20.0e-6f, 0.0f);
        assert(fabsf(freqErrorCents(fRc20, targetHz)) < 5.0f);

        const float fRc = runDetachedCvCase(
            kEngineVector, vecGlides[g], true, 0, 50.0e-6f, 0.0f);
        assert(fabsf(freqErrorCents(fRc, targetHz)) < 5.0f);

        const float fRcNoisy = runDetachedCvCase(
            kEngineVector, vecGlides[g], true, 0, 50.0e-6f, 0.0005f);
        assert(fabsf(freqErrorCents(fRcNoisy, targetHz)) < 5.0f);
    }

    // 2. Halyard at Glide = 90 ms, Legato On: late Pitch CV (0, 1, 24 samples), noisy & 20/50 us RC
    for (size_t d = 0; d < 3; ++d) {
        const float fClean = runDetachedCvCase(
            kEngineHalyard, 90, true, delays[d], 0.0f, 0.0f);
        assert(fabsf(freqErrorCents(fClean, targetHz)) < 5.0f);

        const float fNoisy = runDetachedCvCase(
            kEngineHalyard, 90, true, delays[d], 0.0f, 0.0005f);
        assert(fabsf(freqErrorCents(fNoisy, targetHz)) < 5.0f);
    }
    {
        const float fRc20 = runDetachedCvCase(
            kEngineHalyard, 90, true, 0, 20.0e-6f, 0.0f);
        assert(fabsf(freqErrorCents(fRc20, targetHz)) < 5.0f);

        const float fRc = runDetachedCvCase(
            kEngineHalyard, 90, true, 0, 50.0e-6f, 0.0f);
        assert(fabsf(freqErrorCents(fRc, targetHz)) < 5.0f);

        const float fRcNoisy = runDetachedCvCase(
            kEngineHalyard, 90, true, 0, 50.0e-6f, 0.0005f);
        assert(fabsf(freqErrorCents(fRcNoisy, targetHz)) < 5.0f);
    }

    // 3. Unchanged behavior checks: Halyard Legato Off and Strata still glide detached notes
    {
        const float fHalLegatoOff = runDetachedCvCase(
            kEngineHalyard, 90, false, 0, 0.0f, 0.0f);
        assert(fHalLegatoOff > 300.0f && fHalLegatoOff < 450.0f);

        const float fStrata = runDetachedCvCase(
            kEngineStrata, 90, true, 0, 0.0f, 0.0f);
        assert(fStrata > 300.0f && fStrata < 450.0f);
    }

    // 4. Held-gate Pitch CV change after onset window WITH +-0.5 mV noise still glides without
    //    retriggering envelopes, and slow Pitch CV movement / small & large Pitch Bend reach target
    const struct HeldGlideCase {
        int engine;
        int16_t glideMs;
        float earlyMinHz;
        float earlyMaxHz;
    } heldCases[] = {
        { kEngineVector, 78, 300.0f, 460.0f },
        { kEngineVector, 400, 270.0f, 360.0f },
        { kEngineHalyard, 90, 300.0f, 460.0f },
    };

    for (size_t c = 0; c < sizeof(heldCases) / sizeof(heldCases[0]); ++c) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, heldCases[c].engine, heldCases[c].glideMs);
        vals[kParamPitchCv] = 1;
        vals[kParamGateCv] = 2;
        vals[kParamZeroVoltNote] = 48;
        vals[kParamBendRange] = 2;
        factory->parameterChanged(alg, kParamZeroVoltNote);
        factory->parameterChanged(alg, kParamBendRange);
        if (heldCases[c].engine == kEngineVector) {
            vals[kParamVDecay] = 150;
            vals[kParamVSustain] = 50;
            factory->parameterChanged(alg, kParamVDecay);
            factory->parameterChanged(alg, kParamVSustain);
        }

        CvNoiseGen noise(0x9E3779B9u);

        // Hold 1 V + noise for 400 ms so envelope reaches 50% sustain
        float sustainPeak = 0.0f;
        for (int b = 0; b < 800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f + noise.nextVolts(0.0005f);
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 700) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > sustainPeak)
                        sustainPeak = v;
                }
            }
        }
        assert(sustainPeak > 0.2f);

        // Step Pitch CV from 1 V -> 2 V with +-0.5 mV noise on held gate: must glide, no retrigger
        std::vector<float> earlyCap;
        std::vector<float> endCap;
        float postStepPeak = 0.0f;
        for (int b = 0; b < 1800; ++b) { // 900 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f + noise.nextVolts(0.0005f);
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = bus[busIdx(12, nf, f)];
                if (fabsf(v) > postStepPeak)
                    postStepPeak = fabsf(v);
                if (b >= 20 && b < 60) // 10..30 ms
                    earlyCap.push_back(v);
                if (b >= 1600)
                    endCap.push_back(v);
            }
        }
        const float earlyHz = measureInterpolatedFreq(earlyCap, 0, earlyCap.size(), sr);
        const float endHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        assert(earlyHz > heldCases[c].earlyMinHz && earlyHz < heldCases[c].earlyMaxHz);
        assert(fabsf(freqErrorCents(endHz, targetHz)) < 5.0f);
        assert(postStepPeak < sustainPeak * 1.15f);

        // Slow Pitch CV movement on held note (2.0 V -> 2.25 V over 200 ms -> 604.20 Hz)
        const float slowTargetHz = 523.25113f * powf(2.0f, 0.25f);
        endCap.clear();
        for (int b = 0; b < 1800; ++b) {
            const float ramp = (b < 400) ? (static_cast<float>(b) / 400.0f) : 1.0f;
            const float cvV = 2.0f + 0.25f * ramp;
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = cvV + noise.nextVolts(0.0005f);
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1600) {
                for (size_t f = 0; f < nf; ++f)
                    endCap.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float slowEndHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        assert(fabsf(freqErrorCents(slowEndHz, slowTargetHz)) < 5.0f);

        // Small sub-deadband Pitch CV nudge on a freshly detached held note (+8 ct = +6.67 mV)
        // Drop gate 300 ms, trigger at 2.0 V, settle 100 ms, nudge by +8 ct -> must still reach +8 ct
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(0, nf, f)] = 2.0f;
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        const float microDeltaV = 8.0f / 1200.0f;
        const float microTargetHz = targetHz * powf(2.0f, 8.0f / 1200.0f);
        endCap.clear();
        for (int b = 0; b < 1200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f + microDeltaV;
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1000) {
                for (size_t f = 0; f < nf; ++f)
                    endCap.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float microEndHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        assert(fabsf(freqErrorCents(microEndHz, microTargetHz)) < 2.0f);

        // MIDI Pitch Bend (+2 st) on held CV-gated note with noisy Pitch CV reaches bent target
        const float bendTargetHz = microTargetHz * powf(2.0f, 2.0f / 12.0f);
        factory->midiMessage(alg, 0xE0, 0x7F, 0x7F);
        endCap.clear();
        for (int b = 0; b < 1800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 2.0f + microDeltaV + noise.nextVolts(0.0005f);
                bus[busIdx(1, nf, f)] = 5.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1600) {
                for (size_t f = 0; f < nf; ++f)
                    endCap.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float bendEndHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        assert(fabsf(freqErrorCents(bendEndHz, bendTargetHz)) < 5.0f);
    }

    // 5. Overlapping MIDI note (with Pitch CV transpose carrying +-0.5 mV noise) glides cleanly
    //    both after settling and even when overlapping 1 ms into the onset window
    for (size_t c = 0; c < sizeof(heldCases) / sizeof(heldCases[0]); ++c) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureCleanSinePatch(factory, alg, vals, heldCases[c].engine, heldCases[c].glideMs);
        vals[kParamPitchCv] = 1; // Transpose bus with +-0.5 mV noise
        vals[kParamGateCv] = 0;  // MIDI owns gating
        if (heldCases[c].engine == kEngineVector) {
            vals[kParamVDecay] = 150;
            vals[kParamVSustain] = 50;
            factory->parameterChanged(alg, kParamVDecay);
            factory->parameterChanged(alg, kParamVSustain);
        }

        CvNoiseGen noise(0xCAFEBABEu);

        // Play MIDI 60 (261.63 Hz) and settle to sustain
        factory->midiMessage(alg, 0x90, 60, 100);
        float sustainPeak = 0.0f;
        for (int b = 0; b < 800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(0, nf, f)] = noise.nextVolts(0.0005f);
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 700) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > sustainPeak)
                        sustainPeak = v;
                }
            }
        }

        // Overlapping MIDI 72 (523.25 Hz): must glide at Glide time without retrigger
        factory->midiMessage(alg, 0x90, 72, 100);
        std::vector<float> earlyCap;
        std::vector<float> endCap;
        float postLegatoPeak = 0.0f;
        for (int b = 0; b < 1800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f)
                bus[busIdx(0, nf, f)] = noise.nextVolts(0.0005f);
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = bus[busIdx(12, nf, f)];
                if (fabsf(v) > postLegatoPeak)
                    postLegatoPeak = fabsf(v);
                if (b >= 20 && b < 60)
                    earlyCap.push_back(v);
                if (b >= 1600)
                    endCap.push_back(v);
            }
        }
        const float earlyHz = measureInterpolatedFreq(earlyCap, 0, earlyCap.size(), sr);
        const float endHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        assert(earlyHz > heldCases[c].earlyMinHz && earlyHz < heldCases[c].earlyMaxHz);
        assert(fabsf(freqErrorCents(endHz, targetHz)) < 5.0f);
        assert(postLegatoPeak < sustainPeak * 1.15f);

        // Release 72 (resuming held 60) and settle at 60, then release 60, wait 300 ms,
        // play detached MIDI 60, and overlap MIDI 72 just 1 ms later:
        // explicit MIDI legato must STILL glide (not be swallowed by CV onset window)
        factory->midiMessage(alg, 0x80, 72, 0);
        for (int b = 0; b < 1800; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x80, 60, 0);
        for (int b = 0; b < 600; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x90, 60, 100);
        for (int b = 0; b < 2; ++b) { // 1 ms (48 samples)
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        factory->midiMessage(alg, 0x90, 72, 100);
        earlyCap.clear();
        for (int b = 0; b < 60; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 20) {
                for (size_t f = 0; f < nf; ++f)
                    earlyCap.push_back(bus[busIdx(12, nf, f)]);
            }
        }
        const float quickOverlapHz = measureInterpolatedFreq(earlyCap, 0, earlyCap.size(), sr);
        assert(quickOverlapHz > heldCases[c].earlyMinHz && quickOverlapHz < heldCases[c].earlyMaxHz);
    }
}

static void testLateAndSettlingAccentCvAllEngines(const _NT_factory* factory,
                                                  const _NT_algorithmMemoryPtrs& ptrs,
                                                  const _NT_algorithmRequirements& req) {
    struct AccentMetrics {
        float rms100ms;
        float sustainRms;
        float maxStep;
    };

    auto runCvAccentCase = [&](uint32_t sampleRateU32, int engine, bool minAttack,
                               bool halyardLegato, int16_t halyardGlideMs,
                               int16_t halyardAccentPct, bool cleanSine,
                               float gateHighVolts, float accentHighVolts,
                               int accentDelaySamples, float rcTauSec) -> AccentMetrics {
        testSetSampleRate(sampleRateU32);
        const float sr = static_cast<float>(sampleRateU32);
        const size_t nf = 24;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };

        if (cleanSine) {
            configureCleanSinePatch(factory, alg, vals, engine, halyardGlideMs);
            if (engine == kEngineHalyard) {
                setP(kParamHE2Sustain, 100);
                setP(kParamHAccent, halyardAccentPct);
            }
        } else {
            setP(kParamEngine, static_cast<int16_t>(engine));
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            for (int s = 0; s < 8; ++s) {
                setP(kParamVR1Src + s * 3, 0);
                setP(kParamHR1Src + s * 3, 0);
                setP(kParamSR1Src + s * 3, 0);
            }
            if (engine == kEngineHalyard) {
                setP(kParamHGlide, halyardGlideMs);
                setP(kParamHLegato, halyardLegato ? 1 : 0);
                setP(kParamHAccent, halyardAccentPct);
                if (minAttack) {
                    setP(kParamHE1Attack, 0); // 1 ms minimum attack
                    setP(kParamHE2Attack, 0); // 1 ms minimum attack
                }
            }
        }

        if (cleanSine && engine == kEngineHalyard) {
            setP(kParamHLegato, halyardLegato ? 1 : 0);
            if (minAttack) {
                setP(kParamHE1Attack, 0);
                setP(kParamHE2Attack, 0);
            }
        }

        setP(kParamGateCv, 2);
        setP(kParamAccentCv, 3);

        // Settle initial idle state for 20 ms
        const int idleBlocks = static_cast<int>((0.02f * sr) / static_cast<float>(nf) + 0.5f);
        for (int b = 0; b < idleBlocks; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }

        const float rcCoeff = (rcTauSec > 0.0f)
            ? (1.0f - expf(-1.0f / (rcTauSec * sr)))
            : 1.0f;
        float filtGate = 0.0f;
        float filtAcc = 0.0f;

        const int totalSamples = static_cast<int>(0.85f * sr + 0.5f);
        const int totalBlocks = (totalSamples + static_cast<int>(nf) - 1) / static_cast<int>(nf);
        const int rmsEndSample = static_cast<int>(0.10f * sr + 0.5f);
        const int susStartSample = static_cast<int>(0.65f * sr + 0.5f);
        const int susEndSample = static_cast<int>(0.80f * sr + 0.5f);

        double sumSq100 = 0.0;
        int count100 = 0;
        double sumSqSus = 0.0;
        int countSus = 0;
        float prevL = 0.0f;
        float maxStep = 0.0f;

        int sampleIdx = 0;
        for (int b = 0; b < totalBlocks; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                const float rawGate = gateHighVolts;
                const float rawAcc = (accentDelaySamples >= 0 && sampleIdx >= accentDelaySamples)
                    ? accentHighVolts
                    : 0.0f;
                filtGate += rcCoeff * (rawGate - filtGate);
                filtAcc += rcCoeff * (rawAcc - filtAcc);
                bus[busIdx(1, nf, f)] = filtGate;
                bus[busIdx(2, nf, f)] = filtAcc;
                ++sampleIdx;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            const int blockStart = b * static_cast<int>(nf);
            for (size_t f = 0; f < nf; ++f) {
                const int sIdx = blockStart + static_cast<int>(f);
                const float l = bus[busIdx(12, nf, f)];
                assert(isfinite(l));
                if (sIdx > 0) {
                    const float d = fabsf(l - prevL);
                    if (d > maxStep)
                        maxStep = d;
                }
                prevL = l;
                if (sIdx < rmsEndSample) {
                    sumSq100 += static_cast<double>(l) * static_cast<double>(l);
                    ++count100;
                }
                if (sIdx >= susStartSample && sIdx < susEndSample) {
                    sumSqSus += static_cast<double>(l) * static_cast<double>(l);
                    ++countSus;
                }
            }
        }

        AccentMetrics m;
        m.rms100ms = sqrtf(static_cast<float>(sumSq100 / static_cast<double>(count100)));
        m.sustainRms = sqrtf(static_cast<float>(sumSqSus / static_cast<double>(countSus)));
        m.maxStep = maxStep;
        return m;
    };

    // 1. All three engines at 48 kHz: none, below-thresh (2.4V), aligned (0), 1 sample late,
    //    24 samples late, and shared 50 us RC settle with both 5 V and 10 V gates.
    for (int eng = 0; eng < kNumEngines; ++eng) {
        const AccentMetrics none = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 0.0f, -1, 0.0f);
        const AccentMetrics below = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 2.4f, 0, 0.0f);
        const AccentMetrics aligned = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 5.0f, 0, 0.0f);
        const AccentMetrics late1 = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 5.0f, 1, 0.0f);
        const AccentMetrics late24 = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 5.0f, 24, 0.0f);
        const AccentMetrics rc5v = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 5.0f, 5.0f, 0, 50.0e-6f);
        const AccentMetrics rc10v = runCvAccentCase(
            48000u, eng, false, true, 0, 50, false, 10.0f, 5.0f, 0, 50.0e-6f);

        assert(none.rms100ms > 0.2f);
        assert(aligned.rms100ms > none.rms100ms * 1.15f);
        assert(fabsf(below.rms100ms - none.rms100ms) / none.rms100ms < 0.02f);
        assert(fabsf(late1.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.02f);
        assert(fabsf(late24.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.03f);
        assert(fabsf(rc5v.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.03f);
        assert(fabsf(rc10v.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.03f);
    }

    // 2. Halyard at 1 ms minimum attack: 0, 1, 24, and 96 samples (2 ms, already in decay)
    {
        const AccentMetrics none = runCvAccentCase(
            48000u, kEngineHalyard, true, true, 0, 50, false, 5.0f, 0.0f, -1, 0.0f);
        const AccentMetrics aligned = runCvAccentCase(
            48000u, kEngineHalyard, true, true, 0, 50, false, 5.0f, 5.0f, 0, 0.0f);
        const int delays[] = { 1, 24, 96 };
        for (size_t d = 0; d < sizeof(delays) / sizeof(delays[0]); ++d) {
            const AccentMetrics late = runCvAccentCase(
                48000u, kEngineHalyard, true, true, 0, 50, false, 5.0f, 5.0f, delays[d], 0.0f);
            assert(fabsf(late.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.04f);
            assert(fabsf(late.sustainRms - aligned.sustainRms) / aligned.sustainRms < 0.02f);
            assert(late.sustainRms > none.sustainRms * 1.15f);
        }
    }

    // 3. Halyard click-safety check at 1 ms attack and 100% Accent depth (mid-attack, end-attack, decay)
    {
        const AccentMetrics alignedSine = runCvAccentCase(
            48000u, kEngineHalyard, true, true, 0, 100, true, 5.0f, 5.0f, 0, 0.0f);
        const int clickDelays[] = { 1, 24, 47, 96 };
        for (size_t d = 0; d < sizeof(clickDelays) / sizeof(clickDelays[0]); ++d) {
            const AccentMetrics lateSine = runCvAccentCase(
                48000u, kEngineHalyard, true, true, 0, 100, true, 5.0f, 5.0f, clickDelays[d], 0.0f);
            assert(fabsf(lateSine.sustainRms - alignedSine.sustainRms) / alignedSine.sustainRms < 0.02f);
            // Smooth ramp must not exceed the aligned 1 ms accented attack step slope
            assert(lateSine.maxStep <= alignedSine.maxStep * 1.25f + 0.02f);
        }
    }

    // 4. Halyard sample-rate scaling (32 kHz, 48 kHz, 96 kHz): 2 ms accepts, 4 ms rejects
    {
        const uint32_t rates[] = { 32000u, 48000u, 96000u };
        for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
            const uint32_t srU32 = rates[r];
            const int d2ms = static_cast<int>(0.002f * static_cast<float>(srU32) + 0.5f);
            const int d4ms = static_cast<int>(0.004f * static_cast<float>(srU32) + 0.5f);
            const AccentMetrics none = runCvAccentCase(
                srU32, kEngineHalyard, false, true, 0, 50, false, 5.0f, 0.0f, -1, 0.0f);
            const AccentMetrics aligned = runCvAccentCase(
                srU32, kEngineHalyard, false, true, 0, 50, false, 5.0f, 5.0f, 0, 0.0f);
            const AccentMetrics late2ms = runCvAccentCase(
                srU32, kEngineHalyard, false, true, 0, 50, false, 5.0f, 5.0f, d2ms, 0.0f);
            const AccentMetrics late4ms = runCvAccentCase(
                srU32, kEngineHalyard, false, true, 0, 50, false, 5.0f, 5.0f, d4ms, 0.0f);
            assert(fabsf(late2ms.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.04f);
            assert(fabsf(late2ms.sustainRms - aligned.sustainRms) / aligned.sustainRms < 0.02f);
            assert(fabsf(late4ms.rms100ms - none.rms100ms) / none.rms100ms < 0.01f);
            assert(fabsf(late4ms.sustainRms - none.sustainRms) / none.sustainRms < 0.01f);
        }
    }

    // 5. Halyard works with H: Legato Off (with Glide = 0 and Glide = 90 ms)
    {
        const int16_t glides[] = { 0, 90 };
        for (size_t g = 0; g < 2; ++g) {
            const AccentMetrics aligned = runCvAccentCase(
                48000u, kEngineHalyard, false, false, glides[g], 50, false, 5.0f, 5.0f, 0, 0.0f);
            const AccentMetrics late24 = runCvAccentCase(
                48000u, kEngineHalyard, false, false, glides[g], 50, false, 5.0f, 5.0f, 24, 0.0f);
            const AccentMetrics rc5v = runCvAccentCase(
                48000u, kEngineHalyard, false, false, glides[g], 50, false, 5.0f, 5.0f, 0, 50.0e-6f);
            assert(fabsf(late24.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.03f);
            assert(fabsf(rc5v.rms100ms - aligned.rms100ms) / aligned.rms100ms < 0.03f);
        }
    }

    // 6. Halyard: accent change on a tied CV note or tied MIDI note does NOT re-accent
    {
        testSetSampleRate(48000u);
        const size_t nf = 24;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

        // 6a. Tied CV note: hold Gate=5V, Pitch=0V for 50 ms unaccented, then step Pitch=1V & Accent=5V
        {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            auto setP = [&](int p, int16_t v) {
                vals[static_cast<size_t>(p)] = v;
                factory->parameterChanged(alg, p);
            };
            setP(kParamEngine, kEngineHalyard);
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            setP(kParamPitchCv, 1);
            setP(kParamGateCv, 2);
            setP(kParamAccentCv, 3);
            setP(kParamHKeyTrack, 0); // isolate level from pitch change
            for (int s = 0; s < 8; ++s)
                setP(kParamHR1Src + s * 3, 0);

            double sumSqUnaccRef = 0.0;
            int cntRef = 0;
            // First measure clean unaccented at Pitch=1V (no keytrack)
            for (int b = 0; b < 1600; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = 1.0f;
                    bus[busIdx(1, nf, f)] = 5.0f;
                    bus[busIdx(2, nf, f)] = 0.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 1300) {
                    for (size_t f = 0; f < nf; ++f) {
                        const double v = static_cast<double>(bus[busIdx(12, nf, f)]);
                        sumSqUnaccRef += v * v;
                        ++cntRef;
                    }
                }
            }
            const float unaccAt1V = sqrtf(static_cast<float>(sumSqUnaccRef / static_cast<double>(cntRef)));

            // Reset fresh instance and do tied CV transition at 50 ms
            initFreshPlugin(factory, ptrs, req, vals, alg);
            setP(kParamEngine, kEngineHalyard);
            setP(kParamOutputLMode, 1);
            setP(kParamOutputRMode, 1);
            setP(kParamPitchCv, 1);
            setP(kParamGateCv, 2);
            setP(kParamAccentCv, 3);
            setP(kParamHKeyTrack, 0);
            for (int s = 0; s < 8; ++s)
                setP(kParamHR1Src + s * 3, 0);

            double sumSqTied = 0.0;
            int cntTied = 0;
            for (int b = 0; b < 1600; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                const bool tiedStep = (b >= 100); // 50 ms
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = tiedStep ? 1.0f : 0.0f;
                    bus[busIdx(1, nf, f)] = 5.0f;
                    bus[busIdx(2, nf, f)] = tiedStep ? 5.0f : 0.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 1300) {
                    for (size_t f = 0; f < nf; ++f) {
                        const double v = static_cast<double>(bus[busIdx(12, nf, f)]);
                        sumSqTied += v * v;
                        ++cntTied;
                    }
                }
            }
            const float tiedSus = sqrtf(static_cast<float>(sumSqTied / static_cast<double>(cntTied)));
            assert(fabsf(tiedSus - unaccAt1V) / unaccAt1V < 0.02f);
        }

        // 6b. Tied MIDI note: unaccented MIDI 48 (vel 60), then overlapping accented MIDI 55 (vel 120)
        //     just 1 ms later (inside 3 ms window!) with H: Legato = On must NOT re-accent
        {
            const AccentMetrics refSineUnacc = runCvAccentCase(
                48000u, kEngineHalyard, false, true, 0, 50, true, 5.0f, 0.0f, -1, 0.0f);
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, kEngineHalyard, 0);
            vals[kParamHE2Sustain] = 100;
            vals[kParamHAccent] = 50;
            vals[kParamHLegato] = 1;
            factory->parameterChanged(alg, kParamHE2Sustain);
            factory->parameterChanged(alg, kParamHAccent);
            factory->parameterChanged(alg, kParamHLegato);

            factory->midiMessage(alg, 0x90, 48, 60); // unaccented
            for (int b = 0; b < 2; ++b) {            // 1 ms
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            factory->midiMessage(alg, 0x90, 55, 120); // overlapping accented legato note
            double sumSqMidiTied = 0.0;
            int cntMidiTied = 0;
            for (int b = 0; b < 1600; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 1300) {
                    for (size_t f = 0; f < nf; ++f) {
                        const double v = static_cast<double>(bus[busIdx(12, nf, f)]);
                        sumSqMidiTied += v * v;
                        ++cntMidiTied;
                    }
                }
            }
            const float midiTiedSus = sqrtf(
                static_cast<float>(sumSqMidiTied / static_cast<double>(cntMidiTied)));
            assert(fabsf(midiTiedSus - refSineUnacc.sustainRms) / refSineUnacc.sustainRms < 0.02f);
        }
    }

    testSetSampleRate(48000u);
}

static void testBellFoundryLinearFmPitch(const _NT_factory* factory,
                                         const _NT_algorithmMemoryPtrs& ptrs,
                                         const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    auto hannDftMag = [&](const std::vector<float>& x, size_t start, size_t len, double freqHz) {
        const double twoPi = 6.28318530717958647692;
        const double wStep = twoPi * freqHz / static_cast<double>(sr);
        const double invN = 1.0 / static_cast<double>(len);
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < len; ++i) {
            const double win = 0.5 * (1.0 - cos(twoPi * static_cast<double>(i) * invN));
            const double s = static_cast<double>(x[start + i]) * win;
            const double a = wStep * static_cast<double>(i);
            re += s * cos(a);
            im -= s * sin(a);
        }
        return sqrt(re * re + im * im) * (2.0 * invN);
    };

    auto findPeakHz = [&](const std::vector<float>& x, size_t start, size_t len,
                          float minHz, float maxHz) -> float {
        const double step = static_cast<double>(sr) / (static_cast<double>(len) * 2.0);
        double bestF = static_cast<double>(minHz);
        double bestM = -1.0;
        for (double f = static_cast<double>(minHz); f <= static_cast<double>(maxHz); f += step) {
            const double m = hannDftMag(x, start, len, f);
            if (m > bestM) {
                bestM = m;
                bestF = f;
            }
        }
        double lo = bestF - step;
        double hi = bestF + step;
        if (lo < static_cast<double>(minHz))
            lo = static_cast<double>(minHz);
        if (hi > static_cast<double>(maxHz))
            hi = static_cast<double>(maxHz);
        const double fine = (hi - lo) / 40.0;
        if (fine > 0.0) {
            for (double f = lo; f <= hi; f += fine) {
                const double m = hannDftMag(x, start, len, f);
                if (m > bestM) {
                    bestM = m;
                    bestF = f;
                }
            }
        }
        return static_cast<float>(bestF);
    };

    // Bell Foundry voice settings (with Delay/Reverb muted to inspect VCO 1 directly)
    const uint8_t midiNotes[3] = { 48, 60, 72 }; // C3, C4, C5
    const float expectedHz[3] = { 130.81278f, 261.62556f, 523.25113f };
    const float windowsSec[] = { 0.020f, 0.100f, 0.250f, 0.500f, 1.000f, 1.500f };
    const size_t winLen = 4800; // 100 ms

    for (int n = 0; n < 3; ++n) {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, kEngineHalyard);
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamHO1Wave, 3); // Sine
        setP(kParamHO1Oct, 2);  // 8'
        setP(kParamHO2Wave, 3); // Sine
        setP(kParamHO2Oct, 3);  // 4'
        setP(kParamHO2Semi, 7);
        setP(kParamHO2Fine, 11);
        setP(kParamHM1, 80);
        setP(kParamHM2, 0);
        setP(kParamHMs, 0);
        setP(kParamHMn, 0);
        setP(kParamHMr, 0);
        setP(kParamHDrive, 0);
        setP(kParamHCutoff, 906);   // ~9500 Hz
        setP(kParamHReso, 0);
        setP(kParamHFltEnv, 0);
        setP(kParamHKeyTrack, 0);
        setP(kParamHE1Attack, 129); // ~3 ms
        setP(kParamHE1Decay, 703);  // ~1.1 s
        setP(kParamHE1Sustain, 0);
        setP(kParamHE2Attack, 81);  // ~2 ms
        setP(kParamHE2Decay, 820);  // ~2.4 s
        setP(kParamHE2Sustain, 0);
        setP(kParamHAccent, 45);
        setP(kParamHDelayMix, 0);
        setP(kParamHRevMix, 0);
        setP(kParamHTrim, 120);
        setP(kParamHR1Src, 2); setP(kParamHR1Dst, 5); setP(kParamHR1Amt, 100); // vco2 -> ra
        setP(kParamHR2Src, 9); setP(kParamHR2Dst, 6); setP(kParamHR2Amt, 100); // env1 -> rb
        setP(kParamHR3Src, 5); setP(kParamHR3Dst, 1); setP(kParamHR3Amt, 72);  // ring -> fm1

        factory->midiMessage(alg, 0x90, midiNotes[n], 90); // unaccented (~0.71 vel)
        const size_t totalBlocks = 3300; // 1.65 s
        std::vector<float> capture;
        capture.reserve(totalBlocks * nf);
        for (size_t b = 0; b < totalBlocks; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f)
                capture.push_back(bus[busIdx(12, nf, f)]);
        }

        const float fc = expectedHz[n];
        for (size_t w = 0; w < sizeof(windowsSec) / sizeof(windowsSec[0]); ++w) {
            const size_t start = static_cast<size_t>(windowsSec[w] * sr);
            const float peakHz = findPeakHz(capture, start, winLen, fc * 0.65f, fc * 1.75f);
            assert(fabsf(freqErrorCents(peakHz, fc)) < 5.0f);
        }
    }
}

static void testStrataCvTieHoldAndEdgeCases(const _NT_factory* factory,
                                            const _NT_algorithmMemoryPtrs& ptrs,
                                            const _NT_algorithmRequirements& req) {
    testSetSampleRate(48000u);
    const float sr = 48000.0f;
    const size_t nf = 24;
    std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);

    auto configureStrataRepro = [&](_NT_algorithm* alg, std::vector<int16_t>& vals, bool useCv) {
        auto setP = [&](int p, int16_t v) {
            vals[static_cast<size_t>(p)] = v;
            factory->parameterChanged(alg, p);
        };
        setP(kParamEngine, kEngineStrata);
        setP(kParamOutputLMode, 1);
        setP(kParamOutputRMode, 1);
        setP(kParamZeroVoltNote, 48);
        setP(kParamBendRange, 2);
        setP(kParamSEchoMix, 0);
        setP(kParamSR1Src, 0);
        setP(kParamSR2Src, 0);
        setP(kParamSR3Src, 0);
        if (useCv) {
            setP(kParamPitchCv, 1);
            setP(kParamGateCv, 2);
            setP(kParamAccentCv, 3);
        } else {
            setP(kParamPitchCv, 0);
            setP(kParamGateCv, 0);
            setP(kParamAccentCv, 0);
        }
    };

    auto rmsToDbv = [](float rms) -> float {
        return 20.0f * log10f((rms > 1.0e-9f) ? rms : 1.0e-9f);
    };

    // 1. Exact reproduction: Strata defaults, R1-R3 Off, Echo Mix 0, no accent.
    //    Note 48 -> tie to note 55 at 60 ms -> measure Output L RMS from 400 to 600 ms.
    //    Verify CV tie and MIDI tie match within 0.5 dB, both well above untied sustain,
    //    and held level lasts until gate falls then releases and retriggers cleanly.
    float cvTieDbv = -100.0f;
    float cvTieLateDbv = -100.0f;
    float midiTieDbv = -100.0f;
    float midiTieLateDbv = -100.0f;
    float untiedCvDbv = -100.0f;
    float untiedMidiDbv = -100.0f;

    // 1a. CV tie + release + retrigger
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureStrataRepro(alg, vals, true);

        double sumSq = 0.0;
        size_t count = 0;
        for (int b = 0; b < 1200; ++b) { // 0..600 ms (24 frames = 0.5 ms/block)
            const float pitchV = (b >= 120) ? (7.0f / 12.0f) : 0.0f; // tie at 60 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = pitchV;
                bus[busIdx(1, nf, f)] = 5.0f;
                bus[busIdx(2, nf, f)] = 2.0f; // below 2.5 V accent thresh
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 800 && b < 1200) { // 400..600 ms
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    sumSq += static_cast<double>(l) * static_cast<double>(l);
                    ++count;
                }
            }
        }
        cvTieDbv = rmsToDbv(static_cast<float>(sqrt(sumSq / static_cast<double>(count))));

        // Keep holding to 900 ms: held level must stay steady (within 0.2 dB)
        double lateHoldSq = 0.0;
        size_t lateHoldN = 0;
        for (int b = 0; b < 600; ++b) { // +300 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 7.0f / 12.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
                bus[busIdx(2, nf, f)] = 2.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) {
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    lateHoldSq += static_cast<double>(l) * static_cast<double>(l);
                    ++lateHoldN;
                }
            }
        }
        cvTieLateDbv = rmsToDbv(
            static_cast<float>(sqrt(lateHoldSq / static_cast<double>(lateHoldN))));

        // Drop Gate CV to 0 V: must release normally to silence
        float releaseEndPeak = 0.0f;
        for (int b = 0; b < 1000; ++b) { // 500 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 7.0f / 12.0f;
                bus[busIdx(1, nf, f)] = 0.0f;
                bus[busIdx(2, nf, f)] = 2.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 900) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > releaseEndPeak)
                        releaseEndPeak = v;
                }
            }
        }
        assert(releaseEndPeak < 0.005f);

        // Fresh gate rise at note 55 retriggers full envelope (bright attack then settles to sustain)
        double retrigEarlySq = 0.0;
        size_t retrigEarlyN = 0;
        double retrigSusSq = 0.0;
        size_t retrigSusN = 0;
        for (int b = 0; b < 1200; ++b) { // 600 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 7.0f / 12.0f;
                bus[busIdx(1, nf, f)] = 5.0f;
                bus[busIdx(2, nf, f)] = 2.0f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 10 && b < 100) { // 5..50 ms (attack/early decay)
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    retrigEarlySq += static_cast<double>(l) * static_cast<double>(l);
                    ++retrigEarlyN;
                }
            } else if (b >= 800 && b < 1200) { // 400..600 ms (sustain)
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    retrigSusSq += static_cast<double>(l) * static_cast<double>(l);
                    ++retrigSusN;
                }
            }
        }
        const float retrigEarlyDbv = rmsToDbv(
            static_cast<float>(sqrt(retrigEarlySq / static_cast<double>(retrigEarlyN))));
        const float retrigSusDbv = rmsToDbv(
            static_cast<float>(sqrt(retrigSusSq / static_cast<double>(retrigSusN))));
        assert(retrigEarlyDbv > retrigSusDbv + 5.0f);
        assert(cvTieDbv > retrigSusDbv + 4.0f);
    }

    // 1b. MIDI tie reproduction
    {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureStrataRepro(alg, vals, false);

        factory->midiMessage(alg, 0x90, 48, 80);
        double sumSq = 0.0;
        size_t count = 0;
        for (int b = 0; b < 1200; ++b) {
            if (b == 120)
                factory->midiMessage(alg, 0x90, 55, 80); // tie at 60 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 800 && b < 1200) {
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    sumSq += static_cast<double>(l) * static_cast<double>(l);
                    ++count;
                }
            }
        }
        midiTieDbv = rmsToDbv(static_cast<float>(sqrt(sumSq / static_cast<double>(count))));

        double lateHoldSq = 0.0;
        size_t lateHoldN = 0;
        for (int b = 0; b < 600; ++b) { // 600..900 ms
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 200) { // 700..900 ms
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    lateHoldSq += static_cast<double>(l) * static_cast<double>(l);
                    ++lateHoldN;
                }
            }
        }
        midiTieLateDbv = rmsToDbv(
            static_cast<float>(sqrt(lateHoldSq / static_cast<double>(lateHoldN))));
    }

    // 1c. Untied reference (CV and MIDI, note 55 directly and note 48 directly)
    auto measureUntied = [&](bool useCv, uint8_t note) -> float {
        std::vector<int16_t> vals;
        _NT_algorithm* alg = nullptr;
        initFreshPlugin(factory, ptrs, req, vals, alg);
        configureStrataRepro(alg, vals, useCv);
        if (!useCv)
            factory->midiMessage(alg, 0x90, note, 80);
        const float pitchV = static_cast<float>(static_cast<int>(note) - 48) / 12.0f;
        double sumSq = 0.0;
        size_t count = 0;
        for (int b = 0; b < 1200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            if (useCv) {
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = pitchV;
                    bus[busIdx(1, nf, f)] = 5.0f;
                    bus[busIdx(2, nf, f)] = 2.0f;
                }
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 800 && b < 1200) {
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    sumSq += static_cast<double>(l) * static_cast<double>(l);
                    ++count;
                }
            }
        }
        return rmsToDbv(static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
    };

    untiedCvDbv = measureUntied(true, 48);
    untiedMidiDbv = measureUntied(false, 48);
    const float untiedNote55CvDbv = measureUntied(true, 55);
    assert(fabsf(cvTieDbv - midiTieDbv) < 0.5f);
    assert(fabsf(cvTieDbv - midiTieDbv) < 0.05f); // Same sample hold -> virtually identical
    assert(fabsf(cvTieLateDbv - midiTieLateDbv) < 0.05f);
    assert(fabsf(untiedCvDbv - untiedMidiDbv) < 0.1f);
    assert(cvTieDbv > untiedNote55CvDbv + 4.0f);
    assert(cvTieLateDbv > untiedNote55CvDbv + 4.0f);

    // Also verify a 1-semitone CV tie (48 -> 49) matches MIDI tie within 0.5 dB
    {
        auto measureOneSemiTie = [&](bool useCv) -> float {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureStrataRepro(alg, vals, useCv);
            if (!useCv)
                factory->midiMessage(alg, 0x90, 48, 80);
            double sumSq = 0.0;
            size_t count = 0;
            for (int b = 0; b < 1200; ++b) {
                if (!useCv && b == 120)
                    factory->midiMessage(alg, 0x90, 49, 80);
                memset(bus.data(), 0, bus.size() * sizeof(float));
                if (useCv) {
                    const float pv = (b >= 120) ? (1.0f / 12.0f) : 0.0f;
                    for (size_t f = 0; f < nf; ++f) {
                        bus[busIdx(0, nf, f)] = pv;
                        bus[busIdx(1, nf, f)] = 5.0f;
                        bus[busIdx(2, nf, f)] = 2.0f;
                    }
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800 && b < 1200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        sumSq += static_cast<double>(l) * static_cast<double>(l);
                        ++count;
                    }
                }
            }
            return rmsToDbv(static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
        };
        const float cv1St = measureOneSemiTie(true);
        const float midi1St = measureOneSemiTie(false);
        assert(fabsf(cv1St - midi1St) < 0.5f);
        assert(cv1St > untiedCvDbv + 4.0f);
    }

    // 2. Late or RC-settling Pitch CV within 3 ms after a gate rise does NOT hold the envelope:
    //    both early (10..100 ms) and sustain (400..600 ms) RMS match an already-settled detached note.
    {
        auto measureDetached = [&](int pitchDelaySamples, float rcTauSec,
                                   float& outEarlyDbv, float& outSusDbv) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureStrataRepro(alg, vals, true);

            const float rcCoeff = (rcTauSec > 0.0f)
                ? (1.0f - expf(-1.0f / (rcTauSec * sr)))
                : 1.0f;
            float filtPitch = 0.0f;
            float filtGate = 5.0f;

            // Play note 48 for 200 ms, then gate low for 500 ms so envelope is idle
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    filtPitch += rcCoeff * (0.0f - filtPitch);
                    filtGate += rcCoeff * (5.0f - filtGate);
                    bus[busIdx(0, nf, f)] = filtPitch;
                    bus[busIdx(1, nf, f)] = filtGate;
                    bus[busIdx(2, nf, f)] = 2.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }
            for (int b = 0; b < 1000; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    filtPitch += rcCoeff * (0.0f - filtPitch);
                    filtGate += rcCoeff * (0.0f - filtGate);
                    bus[busIdx(0, nf, f)] = filtPitch;
                    bus[busIdx(1, nf, f)] = filtGate;
                    bus[busIdx(2, nf, f)] = 2.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }

            // Detached note 55 (7/12 V) with optional late step or shared RC settle
            double earlySq = 0.0, susSq = 0.0;
            size_t earlyN = 0, susN = 0;
            int sampleIdx = 0;
            for (int b = 0; b < 1200; ++b) { // 600 ms
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    const float rawP = (sampleIdx >= pitchDelaySamples) ? (7.0f / 12.0f) : 0.0f;
                    filtPitch += rcCoeff * (rawP - filtPitch);
                    filtGate += rcCoeff * (5.0f - filtGate);
                    bus[busIdx(0, nf, f)] = filtPitch;
                    bus[busIdx(1, nf, f)] = filtGate;
                    bus[busIdx(2, nf, f)] = 2.0f;
                    ++sampleIdx;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 20 && b < 200) { // 10..100 ms
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        earlySq += static_cast<double>(l) * static_cast<double>(l);
                        ++earlyN;
                    }
                } else if (b >= 800 && b < 1200) { // 400..600 ms
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        susSq += static_cast<double>(l) * static_cast<double>(l);
                        ++susN;
                    }
                }
            }
            outEarlyDbv = rmsToDbv(static_cast<float>(sqrt(earlySq / static_cast<double>(earlyN))));
            outSusDbv = rmsToDbv(static_cast<float>(sqrt(susSq / static_cast<double>(susN))));
        };

        float refEarly = 0.0f, refSus = 0.0f;
        measureDetached(0, 0.0f, refEarly, refSus);

        const int delays[] = { 1, 24, 120, 144 }; // 0.02 ms, 0.5 ms, 2.5 ms, 3.0 ms
        for (size_t d = 0; d < sizeof(delays) / sizeof(delays[0]); ++d) {
            float e = 0.0f, s = 0.0f;
            measureDetached(delays[d], 0.0f, e, s);
            assert(fabsf(e - refEarly) < 0.3f);
            assert(fabsf(s - refSus) < 0.2f);
        }

        const float rcTaus[] = { 20.0e-6f, 50.0e-6f, 300.0e-6f };
        for (size_t t = 0; t < sizeof(rcTaus) / sizeof(rcTaus[0]); ++t) {
            float e = 0.0f, s = 0.0f;
            measureDetached(0, rcTaus[t], e, s);
            assert(fabsf(e - refEarly) < 0.3f);
            assert(fabsf(s - refSus) < 0.2f);
        }
    }

    // 3. Pitch CV noise below ~12 cents on a held note does NOT trigger a hold
    {
        struct NoiseGen {
            uint32_t state;
            explicit NoiseGen(uint32_t s) : state(s) {}
            float next(float ampV) {
                uint32_t x = state;
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                state = x;
                const int32_t v = static_cast<int32_t>(x) >> 8;
                return (static_cast<float>(v) * (1.0f / 8388608.0f)) * ampV;
            }
        };

        const struct NoiseCase {
            float ampCents;
            bool alternating;
            bool stepAt60ms;
        } noiseCases[] = {
            { 0.6f, false, false },  // +-0.5 mV uniform PRNG
            { 5.0f, true, false },   // +-5 ct (10 ct p-p) alternating
            { 10.0f, false, false }, // +-10 ct uniform PRNG
            { 10.0f, true, false },  // +-10 ct alternating
            { 12.0f, false, true },  // +12 ct step at 60 ms
        };

        for (size_t c = 0; c < sizeof(noiseCases) / sizeof(noiseCases[0]); ++c) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureStrataRepro(alg, vals, true);

            NoiseGen rng(0x517CC1B7u + static_cast<uint32_t>(c));
            const float ampV = noiseCases[c].ampCents / 1200.0f;
            double sumSq = 0.0;
            size_t count = 0;
            int sIdx = 0;
            for (int b = 0; b < 1200; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    float nV = 0.0f;
                    if (noiseCases[c].stepAt60ms) {
                        nV = (b >= 120) ? ampV : 0.0f;
                    } else if (noiseCases[c].alternating) {
                        nV = (sIdx & 1) ? ampV : -ampV;
                    } else {
                        nV = rng.next(ampV);
                    }
                    bus[busIdx(0, nf, f)] = nV;
                    bus[busIdx(1, nf, f)] = 5.0f;
                    bus[busIdx(2, nf, f)] = 2.0f;
                    ++sIdx;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800 && b < 1200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        sumSq += static_cast<double>(l) * static_cast<double>(l);
                        ++count;
                    }
                }
            }
            const float noisyDbv = rmsToDbv(
                static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
            assert(fabsf(noisyDbv - untiedCvDbv) < 0.3f);
        }
    }

    // 4. MIDI Pitch Bend in BOTH CV mode and MIDI mode does NOT trigger a hold (even at +-12 st),
    //    while still bending pitch and allowing a subsequent CV tie to hold.
    {
        const int16_t bendRanges[] = { 2, 12 };
        for (size_t r = 0; r < sizeof(bendRanges) / sizeof(bendRanges[0]); ++r) {
            for (int mode = 0; mode < 2; ++mode) { // 0=CV mode, 1=MIDI mode
                const bool useCv = (mode == 0);
                std::vector<int16_t> vals;
                _NT_algorithm* alg = nullptr;
                initFreshPlugin(factory, ptrs, req, vals, alg);
                configureStrataRepro(alg, vals, useCv);
                vals[kParamBendRange] = bendRanges[r];
                factory->parameterChanged(alg, kParamBendRange);
                if (!useCv)
                    factory->midiMessage(alg, 0x90, 48, 80);

                double sumSq = 0.0;
                size_t count = 0;
                for (int b = 0; b < 1200; ++b) {
                    if (b == 120)
                        factory->midiMessage(alg, 0xE0, 0x7F, 0x7F); // full up at 60 ms
                    if (b == 400)
                        factory->midiMessage(alg, 0xE0, 0x00, 0x40); // back to center at 200 ms
                    memset(bus.data(), 0, bus.size() * sizeof(float));
                    if (useCv) {
                        for (size_t f = 0; f < nf; ++f) {
                            bus[busIdx(0, nf, f)] = 0.0f;
                            bus[busIdx(1, nf, f)] = 5.0f;
                            bus[busIdx(2, nf, f)] = 2.0f;
                        }
                    }
                    factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                    if (b >= 800 && b < 1200) {
                        for (size_t f = 0; f < nf; ++f) {
                            const float l = bus[busIdx(12, nf, f)];
                            sumSq += static_cast<double>(l) * static_cast<double>(l);
                            ++count;
                        }
                    }
                }
                const float bentDbv = rmsToDbv(
                    static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
                assert(fabsf(bentDbv - untiedCvDbv) < 0.3f);
            }
        }

        // Verify Pitch Bend actually bends pitch on clean sine Strata (CV & MIDI) without holding,
        // and that a CV tie while Pitch Bend is held still engages the hold.
        for (int mode = 0; mode < 2; ++mode) {
            const bool useCv = (mode == 0);
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, kEngineStrata, 12);
            vals[kParamSSustain] = 28;
            vals[kParamSDecay] = 439; // default ~180 ms
            vals[kParamZeroVoltNote] = 48;
            vals[kParamBendRange] = 2;
            factory->parameterChanged(alg, kParamSSustain);
            factory->parameterChanged(alg, kParamSDecay);
            factory->parameterChanged(alg, kParamZeroVoltNote);
            factory->parameterChanged(alg, kParamBendRange);
            if (useCv) {
                vals[kParamPitchCv] = 1;
                vals[kParamGateCv] = 2;
            } else {
                factory->midiMessage(alg, 0x90, 48, 80);
            }

            std::vector<float> bendCap;
            double bendRmsSq = 0.0;
            size_t bendRmsN = 0;
            for (int b = 0; b < 1200; ++b) {
                if (b == 120)
                    factory->midiMessage(alg, 0xE0, 0x7F, 0x7F); // +2 st -> MIDI 50 = 146.83 Hz
                memset(bus.data(), 0, bus.size() * sizeof(float));
                if (useCv) {
                    for (size_t f = 0; f < nf; ++f) {
                        bus[busIdx(0, nf, f)] = 0.0f;
                        bus[busIdx(1, nf, f)] = 5.0f;
                    }
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800 && b < 1200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        bendCap.push_back(l);
                        bendRmsSq += static_cast<double>(l) * static_cast<double>(l);
                        ++bendRmsN;
                    }
                }
            }
            const float bentHz = measureInterpolatedFreq(bendCap, 0, bendCap.size(), sr);
            assert(fabsf(freqErrorCents(bentHz, 146.83238f)) < 5.0f);
            const float bentSusRms = static_cast<float>(
                sqrt(bendRmsSq / static_cast<double>(bendRmsN)));

            // Compare against untied unbent sustain RMS (same clean sine patch, note 50)
            std::vector<int16_t> refVals;
            _NT_algorithm* refAlg = nullptr;
            initFreshPlugin(factory, ptrs, req, refVals, refAlg);
            configureCleanSinePatch(factory, refAlg, refVals, kEngineStrata, 12);
            refVals[kParamSSustain] = 28;
            refVals[kParamSDecay] = 439;
            factory->parameterChanged(refAlg, kParamSSustain);
            factory->parameterChanged(refAlg, kParamSDecay);
            factory->midiMessage(refAlg, 0x90, 50, 80);
            double refSq = 0.0;
            size_t refN = 0;
            for (int b = 0; b < 1200; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                factory->step(refAlg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800 && b < 1200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        refSq += static_cast<double>(l) * static_cast<double>(l);
                        ++refN;
                    }
                }
            }
            const float refSusRms = static_cast<float>(sqrt(refSq / static_cast<double>(refN)));
            assert(fabsf(rmsToDbv(bentSusRms) - rmsToDbv(refSusRms)) < 0.2f);
        }

        // Held +2 st Pitch Bend followed by a CV tie at 60 ms STILL holds the envelope
        {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureStrataRepro(alg, vals, true);
            factory->midiMessage(alg, 0xE0, 0x7F, 0x7F); // bend held from start
            double sumSq = 0.0;
            size_t count = 0;
            for (int b = 0; b < 1200; ++b) {
                const float pv = (b >= 120) ? (7.0f / 12.0f) : 0.0f;
                memset(bus.data(), 0, bus.size() * sizeof(float));
                for (size_t f = 0; f < nf; ++f) {
                    bus[busIdx(0, nf, f)] = pv;
                    bus[busIdx(1, nf, f)] = 5.0f;
                    bus[busIdx(2, nf, f)] = 2.0f;
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 800 && b < 1200) {
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        sumSq += static_cast<double>(l) * static_cast<double>(l);
                        ++count;
                    }
                }
            }
            const float bendThenTieDbv = rmsToDbv(
                static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
            assert(bendThenTieDbv > untiedNote55CvDbv + 3.5f);
        }
    }

    // 5. Pitch glide timing in Strata is unchanged for both detached and tied notes (CV & MIDI)
    {
        auto measureStrataGlide = [&](bool useCv, bool tied, int16_t glideMs,
                                      float& outEarlyHz, float& outEndHz) {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureCleanSinePatch(factory, alg, vals, kEngineStrata, glideMs);
            vals[kParamZeroVoltNote] = 48;
            factory->parameterChanged(alg, kParamZeroVoltNote);
            if (useCv) {
                vals[kParamPitchCv] = 1;
                vals[kParamGateCv] = 2;
            }

            // Note 1 at MIDI 60 (1 V, 261.63 Hz) for 200 ms
            if (!useCv)
                factory->midiMessage(alg, 0x90, 60, 80);
            for (int b = 0; b < 400; ++b) {
                memset(bus.data(), 0, bus.size() * sizeof(float));
                if (useCv) {
                    for (size_t f = 0; f < nf; ++f) {
                        bus[busIdx(0, nf, f)] = 1.0f;
                        bus[busIdx(1, nf, f)] = 5.0f;
                    }
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            }

            if (!tied) {
                // Drop gate for 300 ms
                if (!useCv)
                    factory->midiMessage(alg, 0x80, 60, 0);
                for (int b = 0; b < 600; ++b) {
                    memset(bus.data(), 0, bus.size() * sizeof(float));
                    if (useCv) {
                        for (size_t f = 0; f < nf; ++f) {
                            bus[busIdx(0, nf, f)] = 1.0f;
                            bus[busIdx(1, nf, f)] = 0.0f;
                        }
                    }
                    factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                }
            }

            // Note 2 at MIDI 72 (2 V, 523.25 Hz): capture 10..30 ms and 400..500 ms
            if (!useCv)
                factory->midiMessage(alg, 0x90, 72, 80);
            std::vector<float> earlyCap, endCap;
            for (int b = 0; b < 1000; ++b) { // 500 ms
                memset(bus.data(), 0, bus.size() * sizeof(float));
                if (useCv) {
                    for (size_t f = 0; f < nf; ++f) {
                        bus[busIdx(0, nf, f)] = 2.0f;
                        bus[busIdx(1, nf, f)] = 5.0f;
                    }
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 20 && b < 60) {
                    for (size_t f = 0; f < nf; ++f)
                        earlyCap.push_back(bus[busIdx(12, nf, f)]);
                } else if (b >= 800) {
                    for (size_t f = 0; f < nf; ++f)
                        endCap.push_back(bus[busIdx(12, nf, f)]);
                }
            }
            outEarlyHz = measureInterpolatedFreq(earlyCap, 0, earlyCap.size(), sr);
            outEndHz = measureInterpolatedFreq(endCap, 0, endCap.size(), sr);
        };

        float cvDetEarly = 0.0f, cvDetEnd = 0.0f;
        float midiDetEarly = 0.0f, midiDetEnd = 0.0f;
        float cvTieEarly = 0.0f, cvTieEnd = 0.0f;
        float midiTieEarly = 0.0f, midiTieEnd = 0.0f;
        measureStrataGlide(true, false, 90, cvDetEarly, cvDetEnd);
        measureStrataGlide(false, false, 90, midiDetEarly, midiDetEnd);
        measureStrataGlide(true, true, 90, cvTieEarly, cvTieEnd);
        measureStrataGlide(false, true, 90, midiTieEarly, midiTieEnd);

        // At Glide = 90 ms (tau = 30 ms), 10..30 ms mid-glide sits around ~387 Hz
        // (vs 523.25 Hz if detached snapped). CV and MIDI trajectories match tightly.
        assert(cvDetEarly > 365.0f && cvDetEarly < 410.0f);
        assert(cvTieEarly > 365.0f && cvTieEarly < 410.0f);
        assert(fabsf(freqErrorCents(cvDetEarly, midiDetEarly)) < 1.0f);
        assert(fabsf(freqErrorCents(cvTieEarly, midiTieEarly)) < 1.0f);
        assert(fabsf(freqErrorCents(cvDetEarly, cvTieEarly)) < 35.0f);
        assert(fabsf(freqErrorCents(cvDetEnd, 523.25113f)) < 5.0f);
        assert(fabsf(freqErrorCents(cvTieEnd, 523.25113f)) < 5.0f);
        assert(fabsf(freqErrorCents(midiTieEnd, 523.25113f)) < 5.0f);

        // At Glide = 0 ms, both detached and tied settle crisply onto 523.25 Hz
        float g0DetEarly = 0.0f, g0DetEnd = 0.0f;
        float g0TieEarly = 0.0f, g0TieEnd = 0.0f;
        measureStrataGlide(true, false, 0, g0DetEarly, g0DetEnd);
        measureStrataGlide(true, true, 0, g0TieEarly, g0TieEnd);
        assert(fabsf(freqErrorCents(g0DetEarly, 523.25113f)) < 5.0f);
        assert(fabsf(freqErrorCents(g0TieEnd, 523.25113f)) < 5.0f);
    }

    // 6. Verify CV tie vs MIDI tie match at 96 kHz as well (onset window scales with sample rate)
    {
        testSetSampleRate(96000u);
        auto measureAt96k = [&](bool useCv) -> float {
            std::vector<int16_t> vals;
            _NT_algorithm* alg = nullptr;
            initFreshPlugin(factory, ptrs, req, vals, alg);
            configureStrataRepro(alg, vals, useCv);
            if (!useCv)
                factory->midiMessage(alg, 0x90, 48, 80);
            double sumSq = 0.0;
            size_t count = 0;
            for (int b = 0; b < 2400; ++b) { // 600 ms at 96 kHz (24 frames = 0.25 ms/block)
                if (!useCv && b == 240) // 60 ms
                    factory->midiMessage(alg, 0x90, 55, 80);
                memset(bus.data(), 0, bus.size() * sizeof(float));
                if (useCv) {
                    const float pv = (b >= 240) ? (7.0f / 12.0f) : 0.0f;
                    for (size_t f = 0; f < nf; ++f) {
                        bus[busIdx(0, nf, f)] = pv;
                        bus[busIdx(1, nf, f)] = 5.0f;
                        bus[busIdx(2, nf, f)] = 2.0f;
                    }
                }
                factory->step(alg, bus.data(), static_cast<int>(nf / 4));
                if (b >= 1600 && b < 2400) { // 400..600 ms
                    for (size_t f = 0; f < nf; ++f) {
                        const float l = bus[busIdx(12, nf, f)];
                        sumSq += static_cast<double>(l) * static_cast<double>(l);
                        ++count;
                    }
                }
            }
            return rmsToDbv(static_cast<float>(sqrt(sumSq / static_cast<double>(count))));
        };
        const float cv96 = measureAt96k(true);
        const float midi96 = measureAt96k(false);
        assert(fabsf(cv96 - midi96) < 0.5f);
        assert(cv96 > untiedNote55CvDbv + 4.0f);
        testSetSampleRate(48000u);
    }
}

int main() {
    assert(pluginEntry(kNT_selector_version, 0) == kNT_apiVersion13);
    assert(pluginEntry(kNT_selector_numFactories, 0) == 1);
    assert(pluginEntry(kNT_selector_factoryInfo, 1) == 0);

    const _NT_factory* factory = reinterpret_cast<const _NT_factory*>(
        pluginEntry(kNT_selector_factoryInfo, 0));
    assert(factory != nullptr);
    assert(factory->guid == NT_MULTICHAR('T', 'h', 'r', 'e'));
    assert(strcmp(factory->name, "Three") == 0);
    assert(factory->tags == kNT_tagInstrument);
    assert(factory->draw == nullptr); // V1 scope lock §11.5
    assert(factory->midiMessage != nullptr);
    assert(factory->midiRealtime != nullptr);
    assert(factory->parameterString != nullptr);

    _NT_algorithmRequirements req = {};
    factory->calculateRequirements(req, nullptr);
    assert(req.numParameters == kNumParams);
    assert(req.sram > 0 && req.sram < 32768);
    assert(req.dram > 600000 && req.dram < 900000);
    assert(req.dtc == 0 && req.itc == 0);
    printf("Memory requirements: sram=%u B, dram=%u B (%.1f KiB), params=%u\n",
           req.sram, req.dram, static_cast<double>(req.dram) / 1024.0, req.numParameters);

    void* sram = calloc(1, req.sram);
    void* dram = calloc(1, req.dram);
    assert(sram != nullptr && dram != nullptr);
    const _NT_algorithmMemoryPtrs ptrs = {
        static_cast<uint8_t*>(sram),
        static_cast<uint8_t*>(dram),
        nullptr,
        nullptr,
    };

    _NT_algorithm* alg = factory->construct(ptrs, req, nullptr);
    assert(alg != nullptr);
    assert(alg->parameters != nullptr);

    // Verify all 166 parameter definitions, defaults in [min, max], and enum tables
    std::vector<int16_t> vals(req.numParameters);
    for (uint32_t i = 0; i < req.numParameters; ++i) {
        const _NT_parameter& p = alg->parameters[i];
        assert(p.name != nullptr && p.name[0] != '\0');
        assert(p.min <= p.def && p.def <= p.max);
        if (p.unit == kNT_unitEnum) {
            assert(p.enumStrings != nullptr);
            const int count = p.max - p.min + 1;
            for (int e = 0; e < count; ++e)
                assert(p.enumStrings[e] != nullptr && p.enumStrings[e][0] != '\0');
            assert(p.enumStrings[count] == nullptr);
        }
        vals[i] = p.def;
    }
    assert(vals[kParamEngine] == kEngineHalyard); // §12: default engine is Halyard
    assert(vals[kParamOutputL] == 13 && vals[kParamOutputR] == 14);
    assert(vals[kParamPitchCv] == 0 && vals[kParamGateCv] == 0
           && vals[kParamAccentCv] == 0 && vals[kParamVelModCv] == 0);

    alg->v = vals.data();
    alg->vIncludingCommon = vals.data();

    // Default pages: Halyard (9 pages)
    verifyPagesIntegrity(alg, 9);

    // Initialize all parameters
    gPageUpdateCalls = 0;
    for (uint32_t i = 0; i < req.numParameters; ++i)
        factory->parameterChanged(alg, static_cast<int>(i));
    assert(gPageUpdateCalls == 0);

    // Verify parameterString() formatting for all kNT_unitHasStrings params
    char strBuf[kNT_parameterStringSize];
    for (uint32_t i = 0; i < req.numParameters; ++i) {
        const _NT_parameter& p = alg->parameters[i];
        if (p.unit == kNT_unitHasStrings) {
            memset(strBuf, 0, sizeof(strBuf));
            const int lenMin = factory->parameterString(alg, static_cast<int>(i), p.min, strBuf);
            assert(lenMin > 0 && lenMin < kNT_parameterStringSize);
            const int lenDef = factory->parameterString(alg, static_cast<int>(i), p.def, strBuf);
            assert(lenDef > 0 && lenDef < kNT_parameterStringSize);
            const int lenMax = factory->parameterString(alg, static_cast<int>(i), p.max, strBuf);
            assert(lenMax > 0 && lenMax < kNT_parameterStringSize);
        }
    }
    factory->parameterString(alg, kParamHCutoff, 0, strBuf);
    assert(strcmp(strBuf, "20 Hz") == 0);
    factory->parameterString(alg, kParamHCutoff, 1000, strBuf);
    assert(strcmp(strBuf, "18.0 kHz") == 0);
    factory->parameterString(alg, kParamSReso, 105, strBuf);
    assert(strcmp(strBuf, "10.5 dB") == 0);
    factory->parameterString(alg, kParamSEnvOct, 345, strBuf);
    assert(strcmp(strBuf, "+3.45 oct") == 0);
    factory->parameterString(alg, kParamSEnvOct, -400, strBuf);
    assert(strcmp(strBuf, "-4.00 oct") == 0);

    // Dynamic page switching across all 3 engines
    vals[kParamEngine] = kEngineVector;
    factory->parameterChanged(alg, kParamEngine);
    assert(gPageUpdateCalls == 1);
    verifyPagesIntegrity(alg, 7);

    vals[kParamEngine] = kEngineStrata;
    factory->parameterChanged(alg, kParamEngine);
    assert(gPageUpdateCalls == 2);
    verifyPagesIntegrity(alg, 7);

    vals[kParamEngine] = kEngineHalyard;
    factory->parameterChanged(alg, kParamEngine);
    assert(gPageUpdateCalls == 3);
    verifyPagesIntegrity(alg, 9);

    // Render MIDI notes across all 3 engines, block sizes (1/2/6/16), and sample rates (32..96 kHz)
    const int blocks[] = { 1, 2, 6, 16 };
    const uint32_t rates[] = { 32000u, 44100u, 48000u, 88200u, 96000u };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        testSetSampleRate(rates[r]);
        for (int eng = 0; eng < kNumEngines; ++eng) {
            vals[kParamEngine] = static_cast<int16_t>(eng);
            factory->parameterChanged(alg, kParamEngine);

            factory->midiMessage(alg, 0x90, 48, 110);
            float peakL = 0.0f;
            float peakR = 0.0f;
            for (int b = 0; b < 40; ++b) {
                const int nfBy4 = blocks[b % 4];
                const size_t nf = static_cast<size_t>(nfBy4 * 4);
                std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
                factory->step(alg, bus.data(), nfBy4);
                for (size_t f = 0; f < nf; ++f) {
                    const float l = bus[busIdx(12, nf, f)];
                    const float rOut = bus[busIdx(13, nf, f)];
                    assert(isfinite(l) && isfinite(rOut));
                    assert(fabsf(l) <= 5.0001f && fabsf(rOut) <= 5.0001f);
                    if (fabsf(l) > peakL)
                        peakL = fabsf(l);
                    if (fabsf(rOut) > peakR)
                        peakR = fabsf(rOut);
                }
            }
            assert(peakL > 0.2f && peakR > 0.2f);
            factory->midiMessage(alg, 0x80, 48, 0);
        }
    }
    testSetSampleRate(48000u);

    // Verify Add vs Replace output mode (both silent and with active mono engine signal)
    {
        vals[kParamEngine] = kEngineVector;
        factory->parameterChanged(alg, kParamEngine);
        const size_t nf = 24;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
        vals[kParamOutputLMode] = 0; // Add
        vals[kParamOutputRMode] = 1; // Replace
        factory->midiMessage(alg, 0xB0, 120, 0); // hard silence
        // Drain fast-release fade (~100 ms)
        for (int b = 0; b < 200; ++b) {
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(12, nf, f)] = 1.25f;
                bus[busIdx(13, nf, f)] = 1.25f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        assert(fabsf(bus[busIdx(12, nf, nf - 1)] - 1.25f) < 0.01f);
        assert(fabsf(bus[busIdx(13, nf, nf - 1)]) < 0.01f);

        // Now trigger a note on mono Vector: Out L (Add) must equal Out R (Replace) + 1.25f
        factory->midiMessage(alg, 0x90, 48, 100);
        for (int b = 0; b < 20; ++b) {
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(12, nf, f)] = 1.25f;
                bus[busIdx(13, nf, f)] = 1.25f;
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
        }
        for (size_t f = 0; f < nf; ++f) {
            const float l = bus[busIdx(12, nf, f)];
            const float rOut = bus[busIdx(13, nf, f)];
            assert(fabsf((l - rOut) - 1.25f) < 1.0e-4f);
        }
        factory->midiMessage(alg, 0xB0, 120, 0);
        vals[kParamOutputRMode] = 0;
    }

    // Auto CV/Gate test + Hard panic via realtime System Reset (0xFF)
    {
        vals[kParamPitchCv] = 1;
        vals[kParamGateCv] = 2;
        vals[kParamAccentCv] = 3;
        vals[kParamVelModCv] = 4;
        const size_t nf = 24;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
        float cvPeak = 0.0f;
        for (int b = 0; b < 60; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(0, nf, f)] = 1.0f; // +1V -> MIDI 60
                bus[busIdx(1, nf, f)] = 5.0f; // Gate high
                bus[busIdx(2, nf, f)] = 4.0f; // Accent high
                bus[busIdx(3, nf, f)] = 3.0f; // Vel/Mod = 0.6
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float v = fabsf(bus[busIdx(12, nf, f)]);
                if (v > cvPeak)
                    cvPeak = v;
            }
        }
        assert(cvPeak > 0.2f);

        // System Reset (0xFF) hard-silences voice cleanly even while Gate CV remains 5V
        factory->midiRealtime(alg, 0xFF);
        float afterResetPeak = 0.0f;
        for (int b = 0; b < 400; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(1, nf, f)] = 5.0f; // still high
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 360) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > afterResetPeak)
                        afterResetPeak = v;
                }
            }
        }
        assert(afterResetPeak < 0.01f);

        // Disconnect CV buses back to MIDI mode
        vals[kParamPitchCv] = 0;
        vals[kParamGateCv] = 0;
        vals[kParamAccentCv] = 0;
        vals[kParamVelModCv] = 0;
    }

    // 10,000 engine switches stress test: bounded finite output, zero NaN/Inf/clicks
    {
        std::vector<int16_t> swVals;
        _NT_algorithm* swAlg = nullptr;
        initFreshPlugin(factory, ptrs, req, swVals, swAlg);
        configureCleanSinePatch(factory, swAlg, swVals, kEngineVector, 0);
        configureCleanSinePatch(factory, swAlg, swVals, kEngineHalyard, 0);
        configureCleanSinePatch(factory, swAlg, swVals, kEngineStrata, 0);
        factory->midiMessage(swAlg, 0x90, 52, 100);
        const size_t nf = 4;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
        // Settle initial note attack before measuring switch continuity
        float prevL = 0.0f;
        for (int b = 0; b < 200; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(swAlg, bus.data(), 1);
            prevL = bus[busIdx(12, nf, nf - 1)];
        }
        float maxStepDiff = 0.0f;
        for (int sw = 0; sw < 10000; ++sw) {
            swVals[kParamEngine] = static_cast<int16_t>(sw % 3);
            factory->parameterChanged(swAlg, kParamEngine);
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(swAlg, bus.data(), 1);
            for (size_t f = 0; f < nf; ++f) {
                const float l = bus[busIdx(12, nf, f)];
                const float rOut = bus[busIdx(13, nf, f)];
                assert(isfinite(l) && isfinite(rOut));
                assert(fabsf(l) <= 5.0001f && fabsf(rOut) <= 5.0001f);
                const float d = fabsf(l - prevL);
                if (d > maxStepDiff)
                    maxStepDiff = d;
                prevL = l;
            }
        }
        // Tight continuity bound (old code produced >1.0 V jumps during rapid switching)
        assert(maxStepDiff < 0.15f);
    }

    testHeldGateGlideAndHalyardPitchBend(factory, ptrs, req);
    testVectorDetachedVsTiedGlide(factory, ptrs, req);
    testSameBlockMidiNoteOnOff(factory, ptrs, req);
    testMidiReleasePitchWithPitchCvTranspose(factory, ptrs, req);
    testAccentThresholdAcrossAllEngines(factory, ptrs, req);
    testEngineSwitchClickSafety(factory, ptrs, req);
    testEngineSwitchDelayTailScaling(factory, ptrs, req);
    testHeldNoteEngineSwitchSustainAndDecay(factory, ptrs, req);
    testSoftVsHardPanicWithCvGateAndMidi(factory, ptrs, req);
    testSustainPedalReleaseTailsAndLatch(factory, ptrs, req);
    testDetachedCvLateSettlingAndNoisyPitch(factory, ptrs, req);
    testLateAndSettlingAccentCvAllEngines(factory, ptrs, req);
    testBellFoundryLinearFmPitch(factory, ptrs, req);
    testStrataCvTieHoldAndEdgeCases(factory, ptrs, req);

    free(dram);
    free(sram);
    puts("plugin_integration_test: all tests passed");
    return 0;
}
