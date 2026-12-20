#pragma once
// Motion of the Cleaner leaf (approved prototype, docs\hoja\propuesta-hoja.html): a pure function
// of time. The leaf never leaves the centre of the button; all motion is turn (psi), simulated 3D
// roll and pitch, and depth (scale). No UI or Direct2D here, so the selftest can run it.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace LeafMotion {

inline float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
inline float Smoother(float t) { t = Clamp01(t); return t * t * t * (t * (6 * t - 15) + 10); }

// CSS-style cubic-bezier easing.
struct Bezier {
    float ax, bx, cx, ay, by, cy;
    constexpr Bezier(float x1, float y1, float x2, float y2)
        : ax(1 - 3 * x1 - (3 * (x2 - x1) - 3 * x1)), bx(3 * (x2 - x1) - 3 * x1), cx(3 * x1),
          ay(1 - 3 * y1 - (3 * (y2 - y1) - 3 * y1)), by(3 * (y2 - y1) - 3 * y1), cy(3 * y1) {}
    float operator()(float x) const {
        if (x <= 0) return 0; if (x >= 1) return 1;
        float t = x;
        for (int i = 0; i < 6; ++i) {
            float d = (3 * ax * t + 2 * bx) * t + cx;
            if (std::fabs(d) < 1e-6f) break;
            t -= (((ax * t + bx) * t + cx) * t - x) / d;
        }
        t = Clamp01(t);
        return ((ay * t + by) * t + cy) * t;
    }
};
inline constexpr Bezier kAntic(.45f, 0, .2f, 1), kExit(.5f, 0, .85f, .4f), kEaseOut(.2f, .8f, .2f, 1);

struct Pose { float psi = 0, roll = 0, pitch = 0, s = 1, a = 1; };

enum class End { None, Ok, Error, Cancel };

struct Noise {   // smooth and never visibly repeating: three sines at unrelated rates
    float f[3], p[3];
    float operator()(float t) const { return 0.5f * std::sin(f[0] * t + p[0]) + 0.3f * std::sin(f[1] * t + p[1]) + 0.2f * std::sin(f[2] * t + p[2]); }
};

struct Particle { float x, y, ph, sp, sz; int i; };
constexpr int kParticles = 16;

class Run {
public:
    Run() = default;
    Run(double now, uint32_t seed) : t0_(now), lastT_(now), seed_(seed ? seed : 1) {
        nA_ = MakeNoise(); nB_ = MakeNoise(); nC_ = MakeNoise(); nD_ = MakeNoise();
        dir_ = Rnd() < 0.5f ? -1.f : 1.f;
        for (int i = 0; i < kParticles; ++i)
            parts_[i] = { Rnd() * 1.6f - 0.8f, Rnd() * 1.6f - 0.8f, Rnd() * 6.28f, 0.6f + 0.6f * Rnd(), 0.6f + 0.8f * Rnd(), i };
    }

    bool Active() const { return t0_ > 0; }
    bool Running() const { return Active() && end_ == End::None; }
    End Kind() const { return end_; }
    double EndTime() const { return endT_; }
    float Clock() const { return clock_; }
    const Particle* Particles() const { return parts_; }

    // Guaranteed minimum run: a result that arrives early waits until the leaf has lifted, let go
    // and glided at least kMinRun seconds; the glide itself is the loop (it never repeats or jumps),
    // so a long run simply keeps gliding. Only the user's stop ends it at once.
    static constexpr float kMinRun = 2.8f;
    void Finish(End kind, double now) {
        if (!Running()) return;
        endT_ = kind != End::Cancel && clock_ < kMinRun ? now + (kMinRun - clock_) : now;
        end_ = kind;
    }

    // Still moving (the caller keeps rendering frames while true).
    bool Busy(double now) const { return Active() && (end_ == End::None || now - endT_ < 2.4); }

    // Advances the motion clock to `now` (call once per frame) and returns the pose.
    Pose Step(double now) {
        if (!Active()) return {};
        float dt = (float)std::min(0.05, std::max(0.0, now - lastT_));
        lastT_ = now;
        float rate = end_ == End::Cancel ? 1 - Smoother((float)(now - endT_) / 0.9f) : 1.f;   // a cancel slows the clock to rest
        clock_ += dt * rate;
        float c = clock_, g = Smoother((c - 0.45f) / 1.15f);
        float w = 2 * 3.14159265f / 2.1f * (1 + 0.18f * nA_(c));
        theta_ += dt * rate * w * (0.25f + 0.75f * g) * g;

        Pose p = Glide();
        if (end_ == End::None) return p;
        float u = (float)(now - endT_);
        if (end_ == End::Ok) {   // one full turn in place, then a fresh leaf forms
            float e = Clamp01(u / 1.25f), k = kExit(e);
            p.roll += 360 * Smoother(e); p.psi += dir_ * 40 * k; p.s *= 1 - 0.22f * k;
            p.a = 1 - Smoother((e - 0.5f) / 0.5f);
            if (u > 1.25f) { float f = Clamp01((u - 1.35f) / 0.75f); return { 0, 0, 0, 0.94f + 0.06f * kEaseOut(f), kEaseOut(f) }; }
            return p;
        }
        float r = end_ == End::Cancel ? Smoother((u - 0.45f) / 1.25f) : Smoother(u / 1.4f);
        Pose q{ p.psi * (1 - r), p.roll * (1 - r), p.pitch * (1 - r), p.s + (1 - p.s) * r, 1 };
        if (end_ == End::Error) {   // error: settles while giving a short, damped "no" shake
            float k = Clamp01(u / 1.1f);
            q.psi += 10 * std::sin(u * 6.2831853f * 2.6f) * std::sin(3.14159265f * k) * (1 - k);
        }
        return q;
    }

    // Weight of the seasonal particles: they appear once the leaf has let go and fade at the end.
    float AmbientWeight(double now) const {
        if (!Active()) return 0;
        float k = Smoother((clock_ - 0.6f) / 1.f);
        return end_ == End::None ? k : k * (1 - Smoother((float)(now - endT_) / 1.f));
    }

private:
    float Rnd() { seed_ = (seed_ * 1103515245u + 12345u) & 0x7fffffffu; return (float)seed_ / (float)0x7fffffff; }
    Noise MakeNoise() {
        Noise n{};
        const float base[3] = { 0.31f, 0.53f, 0.97f };
        for (int i = 0; i < 3; ++i) n.f[i] = base[i] * (0.85f + 0.3f * Rnd());
        for (int i = 0; i < 3; ++i) n.p[i] = Rnd() * 6.283f;
        return n;
    }
    Pose Glide() const {
        float c = clock_, th = theta_, d = dir_;
        float g = Smoother((c - 0.45f) / 1.15f);
        float lift = kAntic(Clamp01(c / 0.45f)) * (1 - Smoother((c - 0.45f) / 0.5f));
        float settle = Smoother((c - 2.6f) / 1.5f);   // calmer once it is waiting
        float A = 1 + 0.25f * nB_(c * 0.8f);
        Pose p;
        p.psi = -8 * lift + g * (-12 + d * 26 * A * std::cos(th) * (1 - 0.3f * settle) + 6 * nD_(c));
        p.roll = g * (52 * std::sin(th + 0.4f) + 14 * nB_(c * 1.3f)) * (1 - 0.25f * settle);
        p.pitch = g * 24 * std::cos(2 * th);
        p.s = 1 + 0.04f * lift + g * (-0.03f + 0.025f * std::cos(2 * th) + 0.015f * nC_(c * 0.6f));
        return p;
    }

    double t0_ = 0, lastT_ = 0, endT_ = 0;
    uint32_t seed_ = 1;
    End end_ = End::None;
    Noise nA_{}, nB_{}, nC_{}, nD_{};
    float dir_ = 1, theta_ = 0, clock_ = 0;
    Particle parts_[kParticles]{};
};

} // namespace LeafMotion
