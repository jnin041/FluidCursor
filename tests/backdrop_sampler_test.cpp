#include "../src/backdrop_sampler.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

void FillSolid(std::vector<uint8_t>& buf, int size, uint8_t r, uint8_t g, uint8_t b) {
    buf.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            buf[off + 0] = b;
            buf[off + 1] = g;
            buf[off + 2] = r;
            buf[off + 3] = 255;
        }
    }
}

void FillRectColor(std::vector<uint8_t>& buf, int size, int l, int t, int r, int b, uint8_t cr, uint8_t cg, uint8_t cb) {
    for (int y = std::max(0, t); y < std::min(size, b); ++y) {
        for (int x = std::max(0, l); x < std::min(size, r); ++x) {
            const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            buf[off + 0] = cb;
            buf[off + 1] = cg;
            buf[off + 2] = cr;
            buf[off + 3] = 255;
        }
    }
}

int ColorDiff(const std::vector<uint8_t>& buf, int size, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
    return std::abs(static_cast<int>(buf[off + 2]) - static_cast<int>(r)) +
           std::abs(static_cast<int>(buf[off + 1]) - static_cast<int>(g)) +
           std::abs(static_cast<int>(buf[off + 0]) - static_cast<int>(b));
}

} // namespace

int main() {
    using fc::BackdropSampler;
    using fc::BackdropSnapshot;

    constexpr int kSize = 128;

    // 1. Solid dark gray background with FluidCursor's blue glow inside headMask
    //    AND an adjacent bright blue UI pill ("v2.4") right next to the mask edge.
    //    Reconstructed pixels inside headMask must match dark gray (26,27,30), NOT smear blue
    //    (which when inverted would become a warm peach/orange stain!).
    {
        std::vector<uint8_t> raw;
        FillSolid(raw, kSize, 26, 27, 30);
        // Bright blue UI badge right next to the right edge of the cursor mask
        FillRectColor(raw, kSize, 88, 44, 124, 70, 95, 145, 255);
        // Self-captured blue glow/cursor blob inside the cursor mask
        FillRectColor(raw, kSize, 42, 42, 84, 84, 55, 130, 240);

        RECT headMask{ 1040, 1040, 1086, 1086 };
        std::vector<RECT> masks{ headMask };
        std::vector<uint8_t> out(raw.size(), 0);
        std::vector<uint8_t> cleanMask;

        BackdropSampler::ReconstructMaskedPatch(
            raw.data(), 1000, 1000, kSize,
            masks, headMask, nullptr, {},
            out.data(), cleanMask);

        int maxDiff = 0;
        for (int y = 40; y < 86; ++y) {
            for (int x = 40; x < 86; ++x) {
                const int d = ColorDiff(out, kSize, x, y, 26, 27, 30);
                if (d > maxDiff) maxDiff = d;
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(kSize) + static_cast<size_t>(x);
                Check(cleanMask[idx] == 0u, "unverified masked pixel must remain cleanMask == 0");
            }
        }
        Check(maxDiff == 0, "solid dark background with adjacent blue badge must reconstruct pure dark gray without peach/blue stain");
    }

    // 2. High-speed trail tiles present in overlayMasks must NEVER be marked cleanMask == 1,
    //    and once cursor settles over a previously clean pixel, verified clean history is preserved.
    {
        BackdropSnapshot prev{};
        prev.originX = 1000;
        prev.originY = 1000;
        prev.width = kSize;
        prev.height = kSize;
        FillSolid(prev.bgra, kSize, 28, 28, 31);
        // Put a real UI icon stripe on the clean background at x=60..64
        FillRectColor(prev.bgra, kSize, 60, 48, 64, 76, 200, 200, 205);
        std::vector<uint8_t> prevClean(static_cast<size_t>(kSize) * static_cast<size_t>(kSize), 1u);

        // Next frame: cursor + high-speed blue trail cover x=10..86
        std::vector<uint8_t> raw = prev.bgra;
        FillRectColor(raw, kSize, 12, 50, 45, 76, 40, 120, 255); // trail
        FillRectColor(raw, kSize, 45, 44, 84, 84, 50, 130, 255); // cursor + glow

        RECT trailTile{ 1010, 1048, 1048, 1078 };
        RECT headMask{ 1044, 1042, 1086, 1086 };
        std::vector<RECT> masks{ trailTile, headMask };
        std::vector<uint8_t> out(raw.size(), 0);
        std::vector<uint8_t> cleanMask;

        BackdropSampler::ReconstructMaskedPatch(
            raw.data(), 1000, 1000, kSize,
            masks, headMask, &prev, prevClean,
            out.data(), cleanMask);

        // The real UI stripe under the cursor must be preserved from prevClean, NOT replaced by blue glow
        Check(ColorDiff(out, kSize, 62, 60, 200, 200, 205) == 0,
              "verified clean background detail under cursor must be preserved");
        // Trail area must also be restored to clean dark gray, zero blue leak
        Check(ColorDiff(out, kSize, 24, 62, 28, 28, 31) == 0,
              "high-speed trail tile must be reconstructed cleanly without self-capture");
    }

    // 3. Abrupt scene shift (e.g. switching from dark app to light page underneath stationary cursor)
    //    must invalidate stale prevClean cache and immediately adopt the new light background.
    {
        BackdropSnapshot prev{};
        prev.originX = 1000;
        prev.originY = 1000;
        prev.width = kSize;
        prev.height = kSize;
        FillSolid(prev.bgra, kSize, 24, 24, 28);
        std::vector<uint8_t> prevClean(static_cast<size_t>(kSize) * static_cast<size_t>(kSize), 1u);

        std::vector<uint8_t> raw;
        FillSolid(raw, kSize, 242, 244, 248);
        // Dark overlay rendered over the light page
        FillRectColor(raw, kSize, 46, 46, 82, 82, 30, 35, 45);

        RECT headMask{ 1044, 1044, 1084, 1084 };
        std::vector<RECT> masks{ headMask };
        std::vector<uint8_t> out(raw.size(), 0);
        std::vector<uint8_t> cleanMask;

        BackdropSampler::ReconstructMaskedPatch(
            raw.data(), 1000, 1000, kSize,
            masks, headMask, &prev, prevClean,
            out.data(), cleanMask);

        Check(ColorDiff(out, kSize, 64, 64, 242, 244, 248) == 0,
              "scene switch under stationary cursor must invalidate dark cache and pick new light background");
        Check(cleanMask[static_cast<size_t>(64) * kSize + 64] == 0u,
              "reconstructed fallback after scene switch must stay cleanMask == 0 until uncovered");
    }

    if (g_failures == 0) {
        std::printf("backdrop_sampler_test: ALL PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "backdrop_sampler_test: %d FAILURES\n", g_failures);
    return 1;
}
