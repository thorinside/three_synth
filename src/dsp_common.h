#pragma once

#include <math.h>
#include <stdint.h>

namespace three {

static const float kPi = 3.14159265358979323846f;
static const float kTwoPi = 6.28318530717958647692f;

enum WaveShape {
    kWaveSaw = 0,
    kWavePulse = 1,
    kWaveTri = 2,
    kWaveSine = 3,
};

static inline float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float flushDenormal(float x) {
    return (fabsf(x) < 1.0e-20f) ? 0.0f : x;
}

// Fast C1 rational Pade [5/4] approximation of tanh(x), max error < 0.001, saturates cleanly to +-1.
static inline float fastTanh(float x) {
    if (x > 4.97f)
        return 1.0f;
    if (x < -4.97f)
        return -1.0f;
    const float x2 = x * x;
    const float num = x * (945.0f + x2 * (105.0f + x2));
    const float den = 945.0f + x2 * (420.0f + 15.0f * x2);
    return clampf(num / den, -1.0f, 1.0f);
}

// Fast single-precision sin(2*pi*phase) for phase in [0, 1), max error < 2e-6.
static inline float fastSine01(float phase) {
    float p = phase - floorf(phase);
    // Map [0, 1) to quadrant-symmetric [-0.25, 0.25]
    float x = p;
    if (x > 0.75f)
        x -= 1.0f;
    else if (x > 0.25f)
        x = 0.5f - x;
    const float t = x * kTwoPi;
    const float t2 = t * t;
    return t * (1.0f + t2 * (-0.16666667f
        + t2 * (0.0083333338f + t2 * (-0.00019841270f + 2.75573192e-6f * t2))));
}

static inline float fastCos01(float phase) {
    return fastSine01(phase + 0.25f);
}

// Classic 2nd-order PolyBLEP residual for phase t in [0, 1) and signed phase increment dt.
// Because the PolyBLEP kernel is time-symmetric, negative increments (through-zero linear FM)
// use |dt| directly.
static inline float polyBlep(float t, float dt) {
    const float adt = fabsf(dt);
    if (adt <= 0.0f)
        return 0.0f;
    if (t < adt) {
        const float u = t / adt;
        return u + u - u * u - 1.0f;
    }
    if (t > 1.0f - adt) {
        const float u = (t - 1.0f) / adt;
        return u * u + u + u + 1.0f;
    }
    return 0.0f;
}

static inline float renderWave(WaveShape shape, float phase, float dt, float pulseWidth) {
    switch (shape) {
    case kWaveSaw:
        return 2.0f * phase - 1.0f - polyBlep(phase, dt);
    case kWavePulse: {
        const float pw = clampf(pulseWidth, 0.05f, 0.95f);
        float y = (phase < pw) ? 1.0f : -1.0f;
        y += polyBlep(phase, dt);
        float shifted = phase - pw;
        if (shifted < 0.0f)
            shifted += 1.0f;
        y -= polyBlep(shifted, dt);
        return y;
    }
    case kWaveTri: {
        // Phase-aligned with Web Audio triangle: 0 -> +1 at 0.25 -> 0 at 0.5 -> -1 at 0.75.
        float p = phase + 0.25f;
        if (p >= 1.0f)
            p -= 1.0f;
        return 1.0f - 4.0f * fabsf(p - 0.5f);
    }
    case kWaveSine:
    default:
        return fastSine01(phase);
    }
}

static inline float centsToRatio(float cents) {
    return exp2f(clampf(cents, -9600.0f, 9600.0f) * (1.0f / 1200.0f));
}

static inline float midiToHz(float midiNote) {
    return 440.0f * exp2f((clampf(midiNote, -24.0f, 148.0f) - 69.0f) * (1.0f / 12.0f));
}

static inline float tauToCoeff(float tauSeconds, float sampleRate) {
    if (tauSeconds <= 0.0f || sampleRate <= 0.0f)
        return 1.0f;
    const float x = -1.0f / (tauSeconds * sampleRate);
    return 1.0f - expf(x);
}

static inline float logParamToValue(int raw, int maxRaw, float minVal, float maxVal) {
    const float n = clampf(static_cast<float>(raw) / static_cast<float>(maxRaw), 0.0f, 1.0f);
    return minVal * powf(maxVal / minVal, n);
}

static inline int valueToLogParam(float val, int maxRaw, float minVal, float maxVal) {
    const float clamped = clampf(val, minVal, maxVal);
    const float n = logf(clamped / minVal) / logf(maxVal / minVal);
    const int rounded = static_cast<int>(n * static_cast<float>(maxRaw) + 0.5f);
    if (rounded < 0)
        return 0;
    if (rounded > maxRaw)
        return maxRaw;
    return rounded;
}

struct Xorshift32 {
    uint32_t state;

    explicit Xorshift32(uint32_t seed = 0x12345678u) : state(seed != 0u ? seed : 0x12345678u) {}

    void seed(uint32_t s) {
        state = (s != 0u) ? s : 0x12345678u;
    }

    uint32_t nextU32() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    // Uniform float in [-1.0f, +1.0f].
    float nextBipolar() {
        // 24-bit mantissa precision in [-1, 1]
        const int32_t signedVal = static_cast<int32_t>(nextU32()) >> 8;
        return static_cast<float>(signedVal) * (1.0f / 8388608.0f);
    }
};

// 2x oversampled tanh waveshaper: evaluates f(k * x) at midpoint and current sample.
struct Saturator2x {
    float prev;

    Saturator2x() : prev(0.0f) {}

    void reset() { prev = 0.0f; }

    float process(float x, float k) {
        const float mid = 0.5f * (prev + x);
        prev = x;
        return 0.5f * (fastTanh(k * mid) + fastTanh(k * x));
    }
};

struct DcBlocker {
    float prevIn;
    float prevOut;
    float coeff;

    DcBlocker() : prevIn(0.0f), prevOut(0.0f), coeff(0.998f) {}

    void setCutoff(float cutoffHz, float sampleRate) {
        const float fc = clampf(cutoffHz, 1.0f, 0.25f * sampleRate);
        coeff = expf(-kTwoPi * fc / sampleRate);
    }

    void reset() {
        prevIn = 0.0f;
        prevOut = 0.0f;
    }

    float process(float x) {
        const float y = x - prevIn + coeff * prevOut;
        prevIn = x;
        prevOut = flushDenormal(y);
        return prevOut;
    }
};

struct OnePoleLP {
    float z;
    float a;

    OnePoleLP() : z(0.0f), a(0.5f) {}

    void setCutoff(float cutoffHz, float sampleRate) {
        const float fc = clampf(cutoffHz, 1.0f, 0.45f * sampleRate);
        a = 1.0f - expf(-kTwoPi * fc / sampleRate);
    }

    void reset(float value = 0.0f) { z = value; }

    float process(float x) {
        z += a * (x - z);
        z = flushDenormal(z);
        return z;
    }
};

// Transposed Direct Form II biquad with strictly safe/positive Q bounds.
struct BiquadFilter {
    float b0, b1, b2, a1, a2;
    float s1, s2;

    BiquadFilter()
        : b0(1.0f), b1(0.0f), b2(0.0f), a1(0.0f), a2(0.0f), s1(0.0f), s2(0.0f) {}

    void reset() {
        s1 = 0.0f;
        s2 = 0.0f;
    }

    void setLowpass(float cutoffHz, float q, float sampleRate) {
        const float fc = clampf(cutoffHz, 15.0f, 0.45f * sampleRate);
        const float safeQ = clampf(q, 0.5f, 22.0f);
        const float w0 = kTwoPi * fc / sampleRate;
        const float cs = cosf(w0);
        const float sn = sinf(w0);
        const float alpha = sn / (2.0f * safeQ);
        const float invA0 = 1.0f / (1.0f + alpha);
        const float oneMinusCos = 1.0f - cs;

        b0 = (0.5f * oneMinusCos) * invA0;
        b1 = oneMinusCos * invA0;
        b2 = b0;
        a1 = (-2.0f * cs) * invA0;
        a2 = (1.0f - alpha) * invA0;
    }

    void setHighShelf(float cutoffHz, float gainDb, float sampleRate) {
        const float fc = clampf(cutoffHz, 20.0f, 0.45f * sampleRate);
        const float A = powf(10.0f, gainDb * 0.025f);
        const float w0 = kTwoPi * fc / sampleRate;
        const float cs = cosf(w0);
        const float sn = sinf(w0);
        const float alpha = sn * 0.70710678f; // S = 1 -> Q = 1/sqrt(2)
        const float twoSqrtAAlpha = 2.0f * sqrtf(A) * alpha;
        const float a0 = (A + 1.0f) - (A - 1.0f) * cs + twoSqrtAAlpha;
        const float invA0 = 1.0f / a0;

        b0 = A * ((A + 1.0f) + (A - 1.0f) * cs + twoSqrtAAlpha) * invA0;
        b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cs) * invA0;
        b2 = A * ((A + 1.0f) + (A - 1.0f) * cs - twoSqrtAAlpha) * invA0;
        a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cs) * invA0;
        a2 = ((A + 1.0f) - (A - 1.0f) * cs - twoSqrtAAlpha) * invA0;
    }

    float process(float x) {
        const float y = b0 * x + s1;
        s1 = flushDenormal(b1 * x - a1 * y + s2);
        s2 = flushDenormal(b2 * x - a2 * y);
        return y;
    }
};

// Cytomic / TPT 2-pole zero-delay-feedback State Variable Filter.
// Unconditionally stable under fast cutoff/resonance modulation.
struct TptSvf {
    float g;
    float k;
    float a1, a2, a3;
    float ic1eq;
    float ic2eq;

    TptSvf()
        : g(0.1f), k(1.41421356f), a1(1.0f), a2(0.0f), a3(0.0f), ic1eq(0.0f), ic2eq(0.0f) {}

    void reset() {
        ic1eq = 0.0f;
        ic2eq = 0.0f;
    }

    void setParams(float cutoffHz, float q, float sampleRate) {
        const float fc = clampf(cutoffHz, 15.0f, 0.45f * sampleRate);
        const float safeQ = clampf(q, 0.5f, 24.0f);
        g = tanf(kPi * fc / sampleRate);
        k = 1.0f / safeQ;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void process(float v0, float& lp, float& bp, float& hp) {
        const float v3 = v0 - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = flushDenormal(2.0f * v1 - ic1eq);
        ic2eq = flushDenormal(2.0f * v2 - ic2eq);
        lp = v2;
        bp = v1;
        hp = v0 - k * v1 - v2;
    }

    float processLowpass(float v0) {
        float lp, bp, hp;
        process(v0, lp, bp, hp);
        return lp;
    }
};

} // namespace three
