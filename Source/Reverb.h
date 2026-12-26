#pragma once
#include <juce_dsp/juce_dsp.h>

struct Retardo {
    std::vector<float> b; int w = 0;
    void prepare (int n) { b.assign ((size_t) n + 4, 0.f); w = 0; }
    void clear() { std::fill (b.begin(), b.end(), 0.f); }
    void push (float x) { b[(size_t) w] = x; if (++w == (int) b.size()) w = 0; }
    float read (float d) const {           // d >= 1, interpolación lineal
        float p = (float) w - d; while (p < 0) p += (float) b.size();
        int i = (int) p; float f = p - (float) i; i %= (int) b.size();
        int j = (i + 1) % (int) b.size();
        return b[(size_t) i] + f * (b[(size_t) j] - b[(size_t) i]);
    }
    float allpass (float x, float d, float g) { float z = read (d), v = x + g * z; push (v); return z - g * v; }
};

// 0 Room, 1 Hall, 2 Plate, 3 Spring, 4 Reverse
class FelinoVerb {
    static constexpr int N = 8, T = 64;
    double sr = 44100; int mode = 1;
    Retardo fdn[N], diff[2][4], rev[2];
    float lp[N] {}, phase = 0, spx[2][60] {}, spy[2][60] {}, tapPos[2][T] {}, springLp[2] {};
public:
    void prepare (double s) {
        sr = s;
        for (auto& l : fdn) l.prepare ((int) (0.12 * s));
        for (auto& c : diff) for (auto& l : c) l.prepare ((int) (0.03 * s));
        for (auto& l : rev) l.prepare ((int) (3.1 * s));
        juce::Random r (1234);
        for (auto& c : tapPos) for (int i = 0; i < T; ++i) c[i] = ((float) i + r.nextFloat()) / (float) T;
        reset();
    }
    void setMode (int m) { mode = m; }
    void reset() {
        for (auto& l : fdn) l.clear();
        for (auto& c : diff) for (auto& l : c) l.clear();
        for (auto& l : rev) l.clear();
        std::fill (std::begin (lp), std::end (lp), 0.f);
        juce::zeromem (spx, sizeof (spx)); juce::zeromem (spy, sizeof (spy));
        springLp[0] = springLp[1] = 0;
    }
    void process (float inL, float inR, float decay, float& outL, float& outR) {
        const float ms = (float) sr * 0.001f;
        float in[2] { inL, inR };
        static constexpr float ap[4] { 4.7f, 3.6f, 12.7f, 9.3f };
        if (mode == 4) {   // reverse: ecos densos con volumen creciente
            const float len = juce::jlimit (0.2f, 3.0f, decay * 0.5f) * (float) sr;
            float o[2] {};
            for (int c = 0; c < 2; ++c) {
                rev[c].push (in[c]);
                for (int i = 0; i < T; ++i) {
                    const float t = tapPos[c][i];
                    o[c] += rev[c].read (1.f + t * len) * t * t * ((i & 1) ? -1.f : 1.f);
                }
                o[c] *= 0.22f;
                for (int k = 0; k < 4; ++k) o[c] = diff[c][k].allpass (o[c], (ap[k] + (float) c * 0.6f) * ms, 0.6f);
            }
            outL = o[0]; outR = o[1]; return;
        }
        for (int c = 0; c < 2; ++c) {
            if (mode == 3) {   // muelle: cadena dispersiva ("chirp")
                for (int k = 0; k < 60; ++k) {
                    const float y = -0.62f * in[c] + spx[c][k] + 0.62f * spy[c][k];
                    spx[c][k] = in[c]; spy[c][k] = y; in[c] = y;
                }
                springLp[c] += 0.4f * (in[c] - springLp[c]); in[c] = springLp[c];
            } else {
                const float g = mode == 2 ? 0.72f : mode == 1 ? 0.65f : 0.5f;
                for (int k = 0; k < 4; ++k) in[c] = diff[c][k].allpass (in[c], (ap[k] + (float) c * 0.6f) * ms, g);
            }
        }
        static constexpr float base[N] { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
        const float size = mode == 0 ? 0.45f : mode == 1 ? 1.35f : mode == 2 ? 0.75f : 1.0f;
        const float damp = mode == 0 ? 0.5f : mode == 1 ? 0.45f : mode == 2 ? 0.85f : 0.35f;
        phase += (float) (0.5 / sr); if (phase >= 1) phase -= 1;
        const float mod = std::sin (juce::MathConstants<float>::twoPi * phase) * (mode == 3 ? 0.05f : 0.25f) * ms;
        float d[N], sum = 0;
        for (int i = 0; i < N; ++i) {
            const float len = base[i] * size * ms;
            const float x = fdn[i].read (len + ((i & 1) ? mod : -mod));
            lp[i] += damp * (x - lp[i]);
            d[i] = lp[i] * std::pow (10.f, -3.f * len / (decay * (float) sr));
            sum += d[i];
        }
        for (int i = 0; i < N; ++i) fdn[i].push (d[i] - sum * (2.f / N) + in[i & 1] * 0.5f);
        outL = (d[0] - d[2] + d[4] - d[6]) * 0.6f;
        outR = (d[1] - d[3] + d[5] - d[7]) * 0.6f;
    }
};
