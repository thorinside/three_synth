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

extern "C" {

void testSetSampleRate(uint32_t sr);

int32_t NT_algorithmIndex(const _NT_algorithm*) {
    return 0;
}

void NT_updateParameterPages(uint32_t) {}

} // extern "C"

// Reads preset parameter vectors from stdin, one line per preset:
// "<name>|<v0>,<v1>,...,<v165>" (166 plugin values after Bypass).
// Validates every parameter lies strictly in [min, max], applies it to the
// real plugin, plays a MIDI note + release, and asserts finite bounded audio.
int main() {
    testSetSampleRate(48000u);
    const _NT_factory* factory = reinterpret_cast<const _NT_factory*>(
        pluginEntry(kNT_selector_factoryInfo, 0));
    assert(factory != nullptr);

    _NT_algorithmRequirements req = {};
    factory->calculateRequirements(req, nullptr);
    assert(req.numParameters == kNumParams);

    void* sram = calloc(1, req.sram);
    void* dram = calloc(1, req.dram);
    assert(sram != nullptr && dram != nullptr);
    const _NT_algorithmMemoryPtrs ptrs = {
        static_cast<uint8_t*>(sram),
        static_cast<uint8_t*>(dram),
        nullptr,
        nullptr,
    };

    char line[4096];
    int tested = 0;

    while (fgets(line, sizeof(line), stdin) != nullptr) {
        char* sep = strchr(line, '|');
        if (sep == nullptr)
            continue;
        *sep = '\0';
        const char* presetName = line;
        const char* p = sep + 1;

        std::vector<int16_t> vals;
        while (*p != '\0' && *p != '\n' && *p != '\r') {
            char* end = nullptr;
            const long v = strtol(p, &end, 10);
            assert(end != p);
            vals.push_back(static_cast<int16_t>(v));
            p = end;
            if (*p == ',')
                ++p;
        }
        assert(vals.size() == kNumParams);

        _NT_algorithm* alg = factory->construct(ptrs, req, nullptr);
        assert(alg != nullptr);
        alg->v = vals.data();
        alg->vIncludingCommon = vals.data();

        for (uint32_t i = 0; i < req.numParameters; ++i) {
            const _NT_parameter& def = alg->parameters[i];
            if (vals[i] < def.min || vals[i] > def.max) {
                fprintf(stderr, "FAIL: preset '%s' param %u (%s) = %d out of [%d, %d]\n",
                        presetName, i, def.name, vals[i], def.min, def.max);
                free(dram);
                free(sram);
                return 1;
            }
            factory->parameterChanged(alg, static_cast<int>(i));
        }

        // Play a MIDI note (D3 = MIDI 50, vel 115) for ~250 ms then release
        const size_t nf = 24;
        std::vector<float> bus(static_cast<size_t>(kNT_lastBus) * nf, 0.0f);
        factory->midiMessage(alg, 0x90, 50, 115);

        float peak = 0.0f;
        for (int b = 0; b < 500; ++b) {
            if (b == 250)
                factory->midiMessage(alg, 0x80, 50, 0);
            memset(bus.data(), 0, bus.size() * sizeof(float));
            factory->step(alg, bus.data(), static_cast<int>(nf / 4));
            for (size_t f = 0; f < nf; ++f) {
                const float l = bus[12 * nf + f];
                const float r = bus[13 * nf + f];
                assert(isfinite(l) && isfinite(r));
                assert(fabsf(l) <= 5.0001f && fabsf(r) <= 5.0001f);
                if (fabsf(l) > peak)
                    peak = fabsf(l);
                if (fabsf(r) > peak)
                    peak = fabsf(r);
            }
        }
        if (peak <= 0.02f) {
            fprintf(stderr, "FAIL: preset '%s' produced near-silent audio (peak=%.6f)\n",
                    presetName, static_cast<double>(peak));
            free(dram);
            free(sram);
            return 1;
        }
        ++tested;
    }

    assert(tested > 0);
    printf("preset_loader_test: validated %d presets cleanly\n", tested);
    free(dram);
    free(sram);
    return 0;
}
