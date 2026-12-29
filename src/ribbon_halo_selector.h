#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

#ifndef NOMINMAX
#define NOMINMAX
#endif

// A point on the ribbon, with its interpolated surface attributes.
struct RibbonCandidate {
    float d;         // Signed distance to the (possibly modulated) surface.
    float alpha;     // Interpolated node opacity.
    float arc;       // Global normalized arc coordinate, [0, 1].
    float phase;     // Global iridescent phase.
};

// Prefer the surface nearest the sample. Only a sub-epsilon difference in
// signed distance can select the other branch; in that case interpolate, so
// even an exact tie is independent of the traversal order.
inline void SelectRibbonHalo(const RibbonCandidate& c, RibbonCandidate& best) {
    const float kTie = 1e-5f;
    const float delta = c.d - best.d;
    if (delta > kTie) return;
    if (delta < -kTie) {
        best = c;
        return;
    }
    const float w = 0.5f + delta / (2.0f * kTie);
    best.alpha += (c.alpha - best.alpha) * w;
    best.arc += (c.arc - best.arc) * w;
    best.phase += (c.phase - best.phase) * w;
    best.d += delta * 0.5f; // midpoint of the two candidates
}

inline float RibbonSmoothStep(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Halo attributes selected only over the segments assigned to the current
// tile/work item. Visibility is decided outside this helper, over the full
// ribbon, so an off-tile neighbor can still influence a shared node.
struct RibbonHalo {
    float d = std::numeric_limits<float>::infinity();
    float alpha = 0.0f;
    float arc = 0.0f;
    float phase = 0.0f;

    void Add(const RibbonCandidate& c) {
        RibbonCandidate best{ d, alpha, arc, phase };
        SelectRibbonHalo(c, best);
        d = best.d;
        alpha = best.alpha;
        arc = best.arc;
        phase = best.phase;
    }
    bool Hit() const { return d <= 0.0f; }
    float Coverage(float glowRadius) const {
        if (d >= glowRadius) return 0.0f;
        const float half = std::max(glowRadius * 0.48f, 1.0f);
        const float gCov = std::exp(-std::max(d, 0.0f) / half) *
                           (1.0f - RibbonSmoothStep(0.0f, glowRadius, d));
        return alpha * gCov;
    }
};
