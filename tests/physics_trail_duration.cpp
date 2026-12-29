#include "../src/motion_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

float MeasureExtent(float trailDurationMs, bool physics) {
    fc::AppConfig cfg{};
    cfg.physicsMotionBlur = physics;
    cfg.trailDurationMs = trailDurationMs;
    fc::MotionEngine engine;
    const float dpi = 1.0f;
    double t = 1.0;
    engine.Reset(100.0f, 300.0f, t, dpi);
    for (int i = 0; i < 10; ++i) { t += 0.01; engine.Step(t, dpi, cfg, true); }

    float x = 100.0f;
    const double dt = 1.0 / 120.0;
    float maxExtent = 0.0f;
    for (int i = 0; i < 60; ++i) {
        t += dt;
        x += 1000.0f * static_cast<float>(dt);
        engine.PushSample(x, 300.0f, t);
        auto snap = engine.Step(t, dpi, cfg, true);
        if (snap.trail.size() >= 2) {
            const float dx = snap.trail.front().x - snap.trail.back().x;
            const float dy = snap.trail.front().y - snap.trail.back().y;
            maxExtent = std::max(maxExtent, std::sqrt(dx * dx + dy * dy));
        }
    }
    return maxExtent;
}

float MeasureReleaseSeconds(float trailDurationMs) {
    fc::AppConfig cfg{};
    cfg.physicsMotionBlur = true;
    cfg.trailDurationMs = trailDurationMs;
    fc::MotionEngine engine;
    const float dpi = 1.0f;
    double t = 1.0;
    engine.Reset(100.0f, 300.0f, t, dpi);
    for (int i = 0; i < 10; ++i) { t += 0.01; engine.Step(t, dpi, cfg, true); }

    float x = 100.0f;
    const double dt = 1.0 / 120.0;
    for (int i = 0; i < 60; ++i) {
        t += dt;
        x += 1000.0f * static_cast<float>(dt);
        engine.PushSample(x, 300.0f, t);
        engine.Step(t, dpi, cfg, true);
    }
    int frames = 0;
    for (int i = 0; i < 600; ++i) {
        t += dt;
        auto snap = engine.Step(t, dpi, cfg, true);
        if (snap.trail.empty()) break;
        ++frames;
    }
    return frames * static_cast<float>(dt);
}

bool TestPhysicsTrailLengthMatchesDuration() {
    const float classic = MeasureExtent(145.0f, false);
    const float physics = MeasureExtent(145.0f, true);
    if (physics < 0.8f * classic) {
        std::printf("FAIL physics trail length: physics=%.1f classic=%.1f\n", physics, classic);
        return false;
    }
    const float shortDur = MeasureExtent(60.0f, true);
    const float longDur = MeasureExtent(300.0f, true);
    if (!(longDur > 1.6f * shortDur)) {
        std::printf("FAIL physics trail length does not scale with duration: 60ms=%.1f 300ms=%.1f\n",
                    shortDur, longDur);
        return false;
    }
    std::printf("PASS physics trail length follows trailDurationMs (physics=%.1f classic=%.1f; 60ms=%.1f 300ms=%.1f)\n",
                physics, classic, shortDur, longDur);
    return true;
}

bool TestPhysicsTrailReleaseUsesDuration() {
    const float released = MeasureReleaseSeconds(145.0f);
    if (released < 0.09f) {
        std::printf("FAIL physics trail release too fast: %.3fs after stop\n", released);
        return false;
    }
    std::printf("PASS physics trail release uses trail duration (%.3fs after stop)\n", released);
    return true;
}

} // namespace

int main() {
    bool ok = true;
    ok &= TestPhysicsTrailLengthMatchesDuration();
    ok &= TestPhysicsTrailReleaseUsesDuration();
    return ok ? 0 : 1;
}
