#include <stdint.h>

extern "C" {

struct MockNtGlobals {
    uint32_t sampleRate;
    uint32_t maxFramesPerStep;
    float* workBuffer;
    uint32_t workBufferSizeBytes;
    uint32_t streamSizeBytes;
    uint32_t streamBufferSizeBytes;
};

MockNtGlobals NT_globals = { 48000u, 64u, nullptr, 0u, 0u, 0u };

void testSetSampleRate(uint32_t sr) {
    NT_globals.sampleRate = sr;
}

} // extern "C"
