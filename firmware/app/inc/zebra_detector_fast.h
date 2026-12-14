#ifndef APP_ZEBRA_DETECTOR_FAST_H
#define APP_ZEBRA_DETECTOR_FAST_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace zebra_detector_fast {

struct DecoupledZebraResult {
    bool detected = false;
    int16_t near_row = -1;
    int16_t far_row = -1;
    int16_t left_col = -1;
    int16_t right_col = -1;
    uint8_t stripe_count = 0;
};

/**
 * Decoupled stripe-periodicity zebra detector operating directly on visible white-block runs.
 * Unlike confirm_zebra_road_merges(), does NOT require an unclipped 6-row anchor (left>3, right<156),
 * so slightly off-center / clipped high-speed finish approaches are still reliably detected.
 */
template <int Height, int Width, typename WhiteBlockRowT>
inline DecoupledZebraResult DetectZebraDecoupled(const WhiteBlockRowT (&white_blocks)[Height])
{
    DecoupledZebraResult result{};
    bool strong[Height] = {};
    int row_left[Height] = {};
    int row_right[Height] = {};
    uint8_t row_stripes[Height] = {};

    for (int row = 0; row < Height; ++row) {
        const auto &wb = white_blocks[row];
        if (wb.count < 5) continue;

        // Collect dark gaps between adjacent white blocks in pixel coordinates.
        double centers[16] = {};
        double widths[16] = {};
        int raw_l[16] = {};
        int raw_r[16] = {};
        int gcount = 0;
        const int min_gap_w = (row >= 35) ? 1 : 2;
        for (int b = 0; b + 1 < wb.count && gcount < 16; ++b) {
            const int gl = wb.right[b] + 1;
            const int gr = wb.left[b + 1] - 1;
            const int gw = gr - gl + 1;
            if (gw < min_gap_w || gw > 22) continue;
            // Require surrounding white bars not to be giant outer background artifacts.
            const int wl = wb.right[b] - wb.left[b] + 1;
            const int wr = wb.right[b + 1] - wb.left[b + 1] + 1;
            if (wl > 35 && wr > 35) continue;
            centers[gcount] = 0.5 * (gl + gr);
            widths[gcount] = static_cast<double>(gw);
            raw_l[gcount] = gl;
            raw_r[gcount] = gr;
            ++gcount;
        }
        if (gcount < 4) continue;

        double sorted_w[16] = {};
        double periods[16] = {};
        for (int i = 0; i < gcount; ++i) sorted_w[i] = widths[i];
        std::sort(sorted_w, sorted_w + gcount);
        for (int i = 1; i < gcount; ++i) periods[i - 1] = centers[i] - centers[i - 1];
        std::sort(periods, periods + gcount - 1);

        const double med_p = periods[(gcount - 1) / 2];
        const double med_w = sorted_w[gcount / 2];
        if (med_p < 4.0 || med_p > 28.0) continue;
        if (med_w < 0.18 * med_p || med_w > 0.82 * med_p) continue;
        if (sorted_w[gcount - 1] > 2.2 * med_w || sorted_w[0] < 0.40 * med_w) continue;

        int missing = 0;
        bool regular = true;
        for (int i = 0; i < gcount - 1; ++i) {
            const double p = centers[i + 1] - centers[i];
            const int intervals = static_cast<int>(std::lround(p / med_p));
            if (intervals < 1 || intervals > 2 || std::fabs(p - intervals * med_p) > 0.38 * med_p) {
                regular = false;
                break;
            }
            missing += intervals - 1;
        }
        if (!regular || missing > 1) continue;

        strong[row] = true;
        row_left[row] = raw_l[0];
        row_right[row] = raw_r[gcount - 1];
        row_stripes[row] = static_cast<uint8_t>(gcount);
    }

    // Find nearest band of strong rows (allow 1-row internal glitch if flanked by strong rows).
    for (int start = 0; start < Height;) {
        if (!strong[start]) {
            ++start;
            continue;
        }
        int end = start;
        int strong_count = 0;
        int gap = 0;
        int left = Width;
        int right = -1;
        uint8_t max_stripes = 0;
        for (int r = start; r < Height; ++r) {
            if (strong[r]) {
                end = r + 1;
                ++strong_count;
                gap = 0;
                left = std::min(left, row_left[r]);
                right = std::max(right, row_right[r]);
                max_stripes = std::max(max_stripes, row_stripes[r]);
            } else if (++gap > 1) {
                break;
            }
        }
        const bool bottom_fast_exit = (start <= 6 && strong_count >= 2 && max_stripes >= 5);
        if ((strong_count >= 3 || bottom_fast_exit) && left <= right) {
            result.detected = true;
            result.near_row = static_cast<int16_t>(start);
            result.far_row = static_cast<int16_t>(end - 1);
            result.left_col = static_cast<int16_t>(left);
            result.right_col = static_cast<int16_t>(right);
            result.stripe_count = max_stripes;
            break;
        }
        start = std::max(start + 1, end);
    }
    return result;
}

/**
 * Conservative early-out gate before running the 7-stage cross cascade.
 * Returns true if the road geometry exhibits any cross-like signature (width jump,
 * dual-edge clip, outward edge jump, short track, or active cross phase).
 */
template <typename PointT>
inline bool CrossEarlyOutCandidate(const PointT *left,
                                   const PointT *right,
                                   int raw_count,
                                   int img_w,
                                   bool active_cross_phase)
{
    if (active_cross_phase) return true;
    if (left == nullptr || right == nullptr || raw_count < 20) return true;

    for (int r = 0; r < raw_count; ++r) {
        const int l = static_cast<int>(left[r].y);
        const int rr = static_cast<int>(right[r].y);
        // Dual-edge clip is a direct cross-interior signature.
        if (l <= 2 && rr >= img_w - 3) return true;
        if (r >= 4) {
            const int prev_l = static_cast<int>(left[r - 4].y);
            const int prev_r = static_cast<int>(right[r - 4].y);
            const int cur_w = rr - l;
            const int prev_w = prev_r - prev_l;
            // Normal road narrows with row; sudden widening >= 14 px over 4 rows signals cross/branch.
            if (cur_w - prev_w >= 14) return true;
        }
        if (r >= 3) {
            const int prev_l3 = static_cast<int>(left[r - 3].y);
            const int prev_r3 = static_cast<int>(right[r - 3].y);
            // Sharp outward edge flare (>= 10 px outward over 3 rows) signals straight/oblique/staggered cross.
            if ((prev_l3 - l >= 10 && prev_l3 > 4) || (rr - prev_r3 >= 10 && prev_r3 < img_w - 5)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace zebra_detector_fast

#endif /* APP_ZEBRA_DETECTOR_FAST_H */
