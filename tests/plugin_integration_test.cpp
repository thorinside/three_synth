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

    // Auto CV/Gate test + Panic via realtime 0xFC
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

        // MIDI Stop (0xFC) hushes voice cleanly even while Gate CV remains 5V
        factory->midiRealtime(alg, 0xFC);
        float afterStopPeak = 0.0f;
        for (int b = 0; b < 2000; ++b) {
            memset(bus.data(), 0, bus.size() * sizeof(float));
            for (size_t f = 0; f < nf; ++f) {
                bus[busIdx(1, nf, f)] = 5.0f; // still high
            }
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            if (b >= 1980) {
                for (size_t f = 0; f < nf; ++f) {
                    const float v = fabsf(bus[busIdx(12, nf, f)]);
                    if (v > afterStopPeak)
                        afterStopPeak = v;
                }
            }
        }
        assert(afterStopPeak < 0.01f);

        // Disconnect CV buses back to MIDI mode
        vals[kParamPitchCv] = 0;
        vals[kParamGateCv] = 0;
        vals[kParamAccentCv] = 0;
        vals[kParamVelModCv] = 0;
    }

    // 10,000 engine switches stress test: bounded finite output, zero NaN/Inf/spikes
    {
        factory->midiMessage(alg, 0x90, 52, 100);
        const size_t nf = 4;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
        float prevL = 0.0f;
        float maxStepDiff = 0.0f;
        for (int sw = 0; sw < 10000; ++sw) {
            vals[kParamEngine] = static_cast<int16_t>(sw % 3);
            factory->parameterChanged(alg, kParamEngine);
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), 1);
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
        assert(maxStepDiff < 5.0f);
    }

    free(dram);
    free(sram);
    puts("plugin_integration_test: all tests passed");
    return 0;
}
