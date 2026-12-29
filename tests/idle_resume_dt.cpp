#include "../src/motion_engine.h"

#include <cstdio>

namespace {

bool SettleToIdle(fc::MotionEngine& engine, fc::AppConfig& cfg, double& t,
                  fc::MotionSnapshot& snap) {
    // While the overlay is idle the main loop still calls StepInto at the idle
    // wake cadence, so reach a settled idle snapshot the same way.
    for (int i = 0; i < 20; ++i) {
        t += 0.15;
        snap = engine.Step(t, 1.0f, cfg, true);
    }
    if (!snap.isIdle) {
        std::printf("FAIL idle_resume_dt: did not reach an idle snapshot\n");
        return false;
    }
    return true;
}

bool TestSlowMoveAfterIdleKeepsFullDt() {
    fc::AppConfig cfg{};
    cfg.enableMorph = false; // slow move keeps morph_ == 0 on every step

    fc::MotionEngine engine;
    double t = 1.0;
    engine.Reset(100.0f, 100.0f, t, 1.0f);

    fc::MotionSnapshot snap{};
    if (!SettleToIdle(engine, cfg, t, snap)) return false;

    // Resume at 30 Hz. The shape transition advances by dt, so clamping every
    // moving frame to 1/60 s leaves the blend clearly behind real time.
    for (int i = 0; i < 5; ++i) {
        t += 1.0 / 30.0;
        engine.PushSample(100.0f + 2.0f * static_cast<float>(i + 1), 100.0f, t);
        snap = engine.Step(t, 1.0f, cfg, true, fc::CursorShape::IBeam);
    }

    if (snap.shapeBlend < 0.95f) {
        std::printf("FAIL idle_resume_dt: slow 30Hz move shapeBlend=%.3f after 5 frames\n",
                    snap.shapeBlend);
        return false;
    }
    std::printf("PASS idle_resume_dt: slow 30Hz move keeps full dt (shapeBlend=%.3f)\n",
                snap.shapeBlend);
    return true;
}

bool TestIdleResumeStillClampsFirstFrame() {
    fc::AppConfig cfg{};

    fc::MotionEngine engine;
    double t = 1.0;
    engine.Reset(100.0f, 100.0f, t, 1.0f);

    fc::MotionSnapshot snap{};
    if (!SettleToIdle(engine, cfg, t, snap)) return false;

    // One frame after a 150ms idle wake wait must still advance only 1/60 s.
    t += 0.15;
    engine.PushSample(102.0f, 100.0f, t);
    snap = engine.Step(t, 1.0f, cfg, true, fc::CursorShape::IBeam);

    if (snap.shapeBlend > 0.08f) {
        std::printf("FAIL idle_resume_dt: first idle-resume frame shapeBlend=%.3f (expected <= 0.08)\n",
                    snap.shapeBlend);
        return false;
    }
    std::printf("PASS idle_resume_dt: first frame after idle keeps the 1/60s clamp (shapeBlend=%.3f)\n",
                snap.shapeBlend);
    return true;
}

} // namespace

int main() {
    bool ok = true;
    ok &= TestSlowMoveAfterIdleKeepsFullDt();
    ok &= TestIdleResumeStillClampsFirstFrame();
    return ok ? 0 : 1;
}
