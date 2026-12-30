#include <distingnt/api.h>

#include <new>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace {

template <typename T, size_t N>
constexpr size_t arrayCount(const T (&)[N]) {
    return N;
}

enum {
    kParamEngine = 0,
    kParamOutputL,
    kParamOutputLMode,
    kParamOutputR,
    kParamOutputRMode,
    kNumParams
};

static char const * const kEngineStrings[] = {
    "Vector",
    "Halyard",
    "Strata",
    nullptr,
};

static const _NT_parameter kParameters[] = {
    { "Engine", 0, 2, 1, kNT_unitEnum, 0, kEngineStrings },
    NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE("Output L", 1, 13)
    NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE("Output R", 1, 14)
};

static const uint8_t kMainPage[] = {
    kParamEngine, kParamOutputL, kParamOutputLMode, kParamOutputR, kParamOutputRMode
};

static const _NT_parameterPage kPages[] = {
    { "Main", static_cast<uint8_t>(arrayCount(kMainPage)), 0, { 0, 0 }, kMainPage },
};

static const _NT_parameterPages kParameterPages = {
    static_cast<uint32_t>(arrayCount(kPages)),
    kPages,
};

struct ThreeAlgorithm : public _NT_algorithm {
    ThreeAlgorithm() {
        parameters = kParameters;
        parameterPages = &kParameterPages;
        vIncludingCommon = nullptr;
        v = nullptr;
    }
};

static void calculateRequirements(_NT_algorithmRequirements& req, const int32_t*) {
    req.numParameters = static_cast<uint32_t>(arrayCount(kParameters));
    req.sram = sizeof(ThreeAlgorithm);
    req.dram = 0;
    req.dtc = 0;
    req.itc = 0;
}

static _NT_algorithm* construct(const _NT_algorithmMemoryPtrs& ptrs,
                                const _NT_algorithmRequirements&,
                                const int32_t*) {
    return new (ptrs.sram) ThreeAlgorithm();
}

static void parameterChanged(_NT_algorithm*, int) {}

static void step(_NT_algorithm* self, float* busFrames, int numFramesBy4) {
    const int numFrames = numFramesBy4 * 4;
    const int outLBus = self->v[kParamOutputL];
    const int outRBus = self->v[kParamOutputR];
    const bool replaceL = self->v[kParamOutputLMode] != 0;
    const bool replaceR = self->v[kParamOutputRMode] != 0;

    float* outL = (outLBus > 0 && outLBus <= kNT_lastBus)
        ? busFrames + (outLBus - 1) * numFrames
        : nullptr;
    float* outR = (outRBus > 0 && outRBus <= kNT_lastBus)
        ? busFrames + (outRBus - 1) * numFrames
        : nullptr;

    if (outL != nullptr && replaceL)
        memset(outL, 0, static_cast<size_t>(numFrames) * sizeof(float));
    if (outR != nullptr && replaceR)
        memset(outR, 0, static_cast<size_t>(numFrames) * sizeof(float));
}

static const _NT_factory kFactory = {
    NT_MULTICHAR('T', 'h', 'r', 'e'),
    "Three",
    "Three-engine monosynth (Vector, Halyard, Strata)",
    0,
    nullptr,
    nullptr,
    nullptr,
    calculateRequirements,
    construct,
    parameterChanged,
    step,
    nullptr,
    nullptr,
    nullptr,
    kNT_tagInstrument,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

} // namespace

extern "C" uintptr_t pluginEntry(_NT_selector selector, uint32_t data) {
    switch (selector) {
    case kNT_selector_version:
        return kNT_apiVersionCurrent;
    case kNT_selector_numFactories:
        return 1;
    case kNT_selector_factoryInfo:
        return data == 0 ? reinterpret_cast<uintptr_t>(&kFactory) : 0;
    }
    return 0;
}
