#include "image_preprocess.h"
#include "ring_detector_fast.h"
#include "ring_tracker.h"
#include "zebra_detector_fast.h"
#include "zebra_finish.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int H = MAX_VIDEO_LINE;
constexpr int W = MAX_VIDEO_POINT;

void Require(bool ok, const char *msg)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::abort();
    }
}

void BuildRoadScene(uint8_t (&img)[H][W],
                    ring_detector_fast::RoadBoundsRow (&bounds)[H],
                    int center_shift_px,
                    double wave_amp)
{
    for (int r = 0; r < H; ++r) {
        const double wave = wave_amp * std::sin(r * 0.10);
        const int mid = static_cast<int>(std::lround(80.0 + center_shift_px + wave));
        const int half_w = std::max(14, static_cast<int>(std::lround(58.0 - 0.42 * r)));
        const int rl = std::max(0, mid - half_w);
        const int rr = std::min(W - 1, mid + half_w);
        bounds[r] = {rl, rr, true};
        for (int c = 0; c < W; ++c) {
            const bool on_road = (c >= rl && c <= rr);
            img[r][c] = on_road ? 215u : 30u;
        }
    }
}

void PaintEllipticalRing(uint8_t (&img)[H][W], int cy, int cx, double outer_ry, double outer_rx,
                         double inner_ry, double inner_rx, uint8_t shell_gray, uint8_t hole_gray)
{
    const int r0 = std::max(0, cy - static_cast<int>(std::ceil(outer_ry)) - 1);
    const int r1 = std::min(H - 1, cy + static_cast<int>(std::ceil(outer_ry)) + 1);
    const int c0 = std::max(0, cx - static_cast<int>(std::ceil(outer_rx)) - 1);
    const int c1 = std::min(W - 1, cx + static_cast<int>(std::ceil(outer_rx)) + 1);
    for (int r = r0; r <= r1; ++r) {
        for (int c = c0; c <= c1; ++c) {
            const double dy = r - cy;
            const double dx = c - cx;
            const double d_in = (dy * dy) / (inner_ry * inner_ry) + (dx * dx) / (inner_rx * inner_rx);
            const double d_out = (dy * dy) / (outer_ry * outer_ry) + (dx * dx) / (outer_rx * outer_rx);
            if (d_in <= 1.0) {
                img[r][c] = hole_gray;
            } else if (d_out <= 1.0) {
                img[r][c] = shell_gray;
            }
        }
    }
}

void ScanRows(const uint8_t (&img)[H][W], uint8_t th,
              image_preprocess::CachedWhiteBlockRow<MAX_WHITE_BLOCK_NUM, 3> (&wb)[H])
{
    for (int r = 0; r < H; ++r) {
        wb[r] = image_preprocess::ScanWhiteBlocks<MAX_WHITE_BLOCK_NUM, 3>(img[r], th);
    }
}

void TestRingRecallNearMidFar()
{
    struct RingSpec {
        int row;
        int col;
        double outer_ry, outer_rx, inner_ry, inner_rx;
        uint8_t shell, hole;
        const char *label;
    };
    const RingSpec cases[] = {
        {20, 80, 7.5, 13.0, 3.8, 7.2, 40, 235, "near ring row 20"},
        {24, 84, 7.0, 12.0, 4.2, 7.6, 185, 215, "near faint red-like ring row 24"},
        {36, 108, 5.5, 10.0, 3.0, 6.2, 186, 214, "mid off-center faint ring row 36"},
        {45, 82, 5.2, 9.5, 2.5, 5.0, 45, 232, "mid ring row 45"},
        {68, 78, 3.4, 6.8, 1.5, 3.4, 55, 230, "far ring row 68"},
        {75, 80, 2.8, 5.8, 1.3, 3.0, 70, 228, "extreme far low-contrast ring row 75"},
    };

    uint8_t img[H][W];
    ring_detector_fast::RoadBoundsRow bounds[H];
    image_preprocess::CachedWhiteBlockRow<MAX_WHITE_BLOCK_NUM, 3> wb[H];

    for (const auto &spec : cases) {
        BuildRoadScene(img, bounds, 0, 0.0);
        PaintEllipticalRing(img, spec.row, spec.col,
                            spec.outer_ry, spec.outer_rx,
                            spec.inner_ry, spec.inner_rx,
                            spec.shell, spec.hole);
        uint32_t hist[256] = {};
        for (int r = 0; r < H; ++r)
            for (int c = 0; c < W; ++c)
                ++hist[img[r][c]];
        const uint8_t th = image_preprocess::ComputeOtsuThreshold(hist, H * W);
        ScanRows(img, th, wb);

        const auto res = ring_detector_fast::DetectTargetRingsFast<H, W>(img, th, bounds, 86, wb);
        bool matched = false;
        for (int i = 0; i < res.count; ++i) {
            if (std::abs(res.rings[i].row - spec.row) <= 2 &&
                std::abs(res.rings[i].col - spec.col) <= 2) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            std::fprintf(stderr, "Missed %s (detected count=%d, rois=%d)\n",
                         spec.label, res.count, res.roi_count);
            std::abort();
        }
        std::printf("PASS: recalled %s at (%d,%d)\n", spec.label,
                    res.rings[res.best_index].row, res.rings[res.best_index].col);
    }

    // Regression 1: longitudinal motion blur fades top/bottom arcs while side shells stay dark (Run 2 Ring 1)
    {
        BuildRoadScene(img, bounds, 0, 0.0);
        for (int r = 0; r < H; ++r) {
            for (int c = bounds[r].left + 1; c < bounds[r].right; ++c) img[r][c] = 185u;
        }
        const int cy = 34, cx = 92;
        for (int r = cy - 7; r <= cy + 7; ++r) {
            for (int c = cx - 13; c <= cx + 13; ++c) {
                const double dy = r - cy;
                const double dx = c - cx;
                const double d_in = (dy * dy) / (4.0 * 4.0) + (dx * dx) / (7.5 * 7.5);
                const double d_out = (dy * dy) / (6.8 * 6.8) + (dx * dx) / (12.0 * 12.0);
                if (d_in > 1.0 && d_out <= 1.0) {
                    const double vert_weight = std::fabs(dy) / 6.8;
                    img[r][c] = static_cast<uint8_t>(std::lround(35.0 + 125.0 * vert_weight * vert_weight));
                }
            }
        }
        uint32_t hist[256] = {};
        for (int r = 0; r < H; ++r)
            for (int c = 0; c < W; ++c)
                ++hist[img[r][c]];
        const uint8_t th = image_preprocess::ComputeOtsuThreshold(hist, H * W);
        ScanRows(img, th, wb);
        const auto res = ring_detector_fast::DetectTargetRingsFast<H, W>(img, th, bounds, 86, wb);
        bool matched = false;
        for (int i = 0; i < res.count; ++i) {
            if (std::abs(res.rings[i].row - cy) <= 2 && std::abs(res.rings[i].col - cx) <= 2) {
                matched = true;
                break;
            }
        }
        Require(matched, "recall ring with motion-blurred faint top/bottom arcs");
        std::puts("PASS: recalled motion-blurred faint top/bottom arc ring");
    }

    // Regression 2: 1px dark speck inside the bright interior must not abort raycast
    {
        BuildRoadScene(img, bounds, 0, 0.0);
        const int cy = 50, cx = 86;
        PaintEllipticalRing(img, cy, cx, 5.2, 10.5, 2.6, 6.2, 55, 225);
        img[cy][cx] = 110u;
        img[cy][cx + 2] = 105u;
        uint32_t hist[256] = {};
        for (int r = 0; r < H; ++r)
            for (int c = 0; c < W; ++c)
                ++hist[img[r][c]];
        const uint8_t th = image_preprocess::ComputeOtsuThreshold(hist, H * W);
        ScanRows(img, th, wb);
        const auto res = ring_detector_fast::DetectTargetRingsFast<H, W>(img, th, bounds, 86, wb);
        bool matched = false;
        for (int i = 0; i < res.count; ++i) {
            if (std::abs(res.rings[i].row - cy) <= 2 && std::abs(res.rings[i].col - cx) <= 2) {
                matched = true;
                break;
            }
        }
        Require(matched, "recall ring despite 1px dark speck inside bright hole");
        std::puts("PASS: recalled ring with interior 1px dark speck");
    }
}

void TestZeroFalsePositivesOn5000NonRingFrames()
{
    uint8_t img[H][W];
    ring_detector_fast::RoadBoundsRow bounds[H];
    image_preprocess::CachedWhiteBlockRow<MAX_WHITE_BLOCK_NUM, 3> wb[H];

    int fp_count = 0;
    const auto t0 = std::chrono::steady_clock::now();
    uint32_t rng = 0x12345678u;
    auto next_rand = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return rng;
    };

    for (int f = 0; f < 5000; ++f) {
        const int shift = (f % 31) - 15;
        const double wave = (f % 5 == 0) ? 10.0 : 0.0;
        BuildRoadScene(img, bounds, shift, wave);
        // Inject solid dark rectangular obstacles or random salt/pepper specs (NOT rings!)
        if (f % 4 == 1) {
            const int obs_r0 = 15 + (f % 35);
            const int obs_c0 = std::max(bounds[obs_r0].left + 4, 55);
            for (int r = obs_r0; r < obs_r0 + 8 && r < H; ++r) {
                for (int c = obs_c0; c < obs_c0 + 14 && c <= bounds[r].right - 4; ++c) {
                    img[r][c] = 35u; // Solid obstacle brick (no enclosed white hole)
                }
            }
        }
        if (f % 3 == 2) {
            for (int s = 0; s < 40; ++s) {
                const int r = static_cast<int>(next_rand() % H);
                const int c = static_cast<int>(next_rand() % W);
                img[r][c] = (s & 1) ? 240u : 20u;
            }
        }
        const uint8_t th = 120u;
        ScanRows(img, th, wb);
        const auto res = ring_detector_fast::DetectTargetRingsFast<H, W>(img, th, bounds, 84, wb);
        if (res.count > 0) ++fp_count;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double us_per_frame = std::chrono::duration<double, std::micro>(t1 - t0).count() / 5000.0;
    Require(fp_count == 0, "zero false positives across 5000 non-ring obstacle/noise frames");
    std::printf("PASS: 0/5000 false positives on non-ring frames (avg %.2f us/frame under ASan)\n", us_per_frame);

    // Regression: bright specular highlight inside a dark off-road patch (< binary_threshold) must not trigger FP
    BuildRoadScene(img, bounds, 0, 0.0);
    for (int r = 20; r <= 55; ++r) {
        for (int c = 55; c <= 105; ++c) {
            img[r][c] = 85u;
        }
    }
    PaintEllipticalRing(img, 36, 80, 6.0, 10.0, 2.5, 4.5, 45u, 225u);
    const uint8_t th_dark = 136u;
    ScanRows(img, th_dark, wb);
    const auto dark_res = ring_detector_fast::DetectTargetRingsFast<H, W>(img, th_dark, bounds, 84, wb);
    Require(dark_res.count == 0, "bright highlight inside dark background (< binary_threshold) must not trigger FP");
    std::puts("PASS: zero false positive on bright highlight inside dark background");
}

void TestDecoupledClippedZebraAndBlurHysteresis()
{
    uint8_t img[H][W];
    ring_detector_fast::RoadBoundsRow bounds[H];
    image_preprocess::CachedWhiteBlockRow<MAX_WHITE_BLOCK_NUM, 3> wb[H];

    // Paint a finish zebra shifted left so left boundary clips at col 0 (no unclipped 6-row anchor).
    BuildRoadScene(img, bounds, -45, 0.0);
    for (int r = 10; r <= 18; ++r) {
        for (int c = 0; c <= 105; ++c) {
            const bool black_stripe = ((c / 8) % 2 == 1) && (c % 8 < 4);
            img[r][c] = black_stripe ? 25u : 220u;
        }
    }
    ScanRows(img, 120u, wb);
    const auto zres = zebra_detector_fast::DetectZebraDecoupled<H, W>(wb);
    Require(zres.detected && zres.near_row == 10 && zres.far_row == 18 && zres.stripe_count >= 5,
            "decoupled zebra detects clipped finish passage");

    // Verify 0 false triggers on normal/S-wave/cross scenes.
    BuildRoadScene(img, bounds, 0, 8.0);
    ScanRows(img, 120u, wb);
    Require(!zebra_detector_fast::DetectZebraDecoupled<H, W>(wb).detected, "no false zebra on S-wave");
    for (int r = 20; r < 50; ++r) {
        for (int c = 0; c < W; ++c) img[r][c] = 220u;
    }
    ScanRows(img, 120u, wb);
    Require(!zebra_detector_fast::DetectZebraDecoupled<H, W>(wb).detected, "no false zebra on cross");

    // Verify 1-frame motion-blur miss tolerance in ZebraFinishTracker
    ZebraFinishConfig zcfg;
    zcfg.stop_delay_ms = 0;
    ZebraFinishTracker z(zcfg);
    z.Start();
    z.PromoteStartIfWaiting(100);
    const ZebraFinishObservation hit{true, true, 10, 18, 8, 96, 6};
    const ZebraFinishObservation miss{true, false, -1, -1, -1, -1, 0};
    z.Update(hit, 3000);
    z.Update(hit, 3020);
    // Inject a 1-frame blurred miss before 3rd hit!
    z.Update(miss, 3037);
    z.Update(hit, 3055);
    Require(z.GetPhase() == ZebraFinishPhase::FINISH_APPROACH,
            "1-frame motion-blur miss preserves confirmation hits");
    z.Update(miss, 3072);
    z.Update(miss, 3100);
    Require(z.StopRequested(), "finish stop requested cleanly after leaving");

    // 2 consecutive misses in RUNNING still reset hits cleanly
    ZebraFinishTracker z2(zcfg);
    z2.Start();
    z2.PromoteStartIfWaiting(100);
    z2.Update(hit, 3000);
    z2.Update(miss, 3020);
    z2.Update(miss, 3040);
    z2.Update(hit, 3060);
    z2.Update(hit, 3080);
    Require(z2.GetPhase() == ZebraFinishPhase::RUNNING,
            "2 consecutive misses reset hits cleanly (no false confirm from sparse noise)");
    std::puts("PASS: decoupled clipped zebra and 1-frame blur miss hysteresis");
}

void TestCrossEarlyOutAndCooldown()
{
    ImagePoint left[H]{}, right[H]{};
    // Normal smoothly tapering straight/S-wave road
    for (int r = 0; r < 80; ++r) {
        const int half_w = 55 - r / 3;
        const int wave = static_cast<int>(std::lround(4.0 * std::sin(r * 0.1)));
        left[r] = {static_cast<int16_t>(r), static_cast<int16_t>(80 + wave - half_w)};
        right[r] = {static_cast<int16_t>(r), static_cast<int16_t>(80 + wave + half_w)};
    }
    Require(!zebra_detector_fast::CrossEarlyOutCandidate(left, right, 80, W, false),
            "clean straight/S-wave skips 7-stage cross cascade");

    // Active cross phase always passes
    Require(zebra_detector_fast::CrossEarlyOutCandidate(left, right, 80, W, true),
            "active cross phase passes gate");

    // Straight cross (sudden widening >= 14 px) passes
    right[34].y += 18;
    Require(zebra_detector_fast::CrossEarlyOutCandidate(left, right, 80, W, false),
            "sudden width jump passes gate");
    right[34].y -= 18;

    // Dual-clip cross passes
    left[25].y = 1;
    right[25].y = W - 2;
    Require(zebra_detector_fast::CrossEarlyOutCandidate(left, right, 80, W, false),
            "dual edge clip passes gate");
    left[25].y = 30;
    right[25].y = 130;

    // Single-side outward flare (oblique/staggered cross) passes
    left[40].y = left[37].y - 12;
    Require(zebra_detector_fast::CrossEarlyOutCandidate(left, right, 80, W, false),
            "single-side outward flare passes gate");

    // Verify RingStopTracker::IsInCooldown helper
    RingStopTracker rt;
    Require(!rt.IsInCooldown(100), "not in cooldown initially");
    auto s1 = rt.Update(true, {{45, 80}}, 100, true);
    Require(s1.event == RingStopEvent::RingStop && !rt.IsInCooldown(500), "holding is not cooldown");
    auto s2 = rt.Update(true, {}, 1100, true);
    Require(s2.event == RingStopEvent::RingResume && rt.IsInCooldown(1100) && rt.IsInCooldown(3599),
            "cooldown active for 2500ms after resume");
    Require(!rt.IsInCooldown(3600), "cooldown expires at 2500ms");
    std::puts("PASS: cross early-out gate and ring cooldown helper");
}

} // namespace

int main()
{
    TestRingRecallNearMidFar();
    TestZeroFalsePositivesOn5000NonRingFrames();
    TestDecoupledClippedZebraAndBlurHysteresis();
    TestCrossEarlyOutAndCooldown();
    return 0;
}
