#ifndef APP_RING_DETECTOR_FAST_H
#define APP_RING_DETECTOR_FAST_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ring_detector_fast {

constexpr int kMaxRois = 6;
constexpr int kMaxRings = 8;
constexpr int kMaxRoiH = 64;
constexpr int kMaxRoiW = 96;

struct RoadBoundsRow {
    int left = -1;
    int right = -1;
    bool observed = false;
};

struct RingCandidate {
    int16_t row = -1;
    int16_t col = -1;
    double score = -1.0;
};

struct RingDetectResult {
    int count = 0;
    RingCandidate rings[kMaxRings]{};
    int best_index = -1;
    int roi_count = 0;
};

struct RoiBox {
    int r0 = 0, r1 = 0;
    int c0 = 0, c1 = 0;
};

template <int Height, int Width, typename WhiteBlockRowT>
inline int FindCandidateRois(const uint8_t (&img)[Height][Width],
                             uint8_t binary_threshold,
                             const RoadBoundsRow (&bounds)[Height],
                             int search_rows,
                             const WhiteBlockRowT (&white_blocks)[Height],
                             RoiBox (&rois)[kMaxRois])
{
    const int max_row = std::min(search_rows - 1, Height - 2);
    if (max_row < 4) return 0;

    int row_dip_l[Height];
    int row_dip_r[Height];
    bool row_has_dip[Height];
    std::memset(row_has_dip, 0, sizeof(row_has_dip));

    for (int row = 1; row <= max_row; ++row) {
        if (!bounds[row].observed) continue;
        const int rl = bounds[row].left;
        const int rr = bounds[row].right;
        const int lane_w = rr - rl;
        if (lane_w < 12) continue;

        const int margin_l = rl + 3;
        const int margin_r = rr - 3;
        if (margin_l >= margin_r) continue;
        const double lane_mid = 0.5 * (rl + rr);

        int dip_l = Width;
        int dip_r = -1;

        // Fast path 1: Otsu white-block interior splits strictly inside road margins.
        const auto &wb = white_blocks[row];
        int prev_block = -1;
        for (int b = 0; b < wb.count; ++b) {
            if (wb.right[b] < rl || wb.left[b] > rr) continue;
            if (prev_block >= 0) {
                const int gl = wb.right[prev_block] + 1;
                const int gr = wb.left[b] - 1;
                if (gl >= margin_l && gr <= margin_r && gr >= gl) {
                    dip_l = std::min(dip_l, gl);
                    dip_r = std::max(dip_r, gr);
                }
            }
            prev_block = b;
        }

        // Fast path 2: Local-contrast dip check for thin/low-contrast or blurred rings
        // across the full searchable range where global Otsu leaves the shell above binary_threshold.
        if (dip_r < dip_l) {
            const int ref_l = static_cast<int>(img[row][margin_l]);
            const int ref_r = static_cast<int>(img[row][margin_r]);
            const int road_ref = std::max(static_cast<int>(binary_threshold) + 8, (ref_l + ref_r) / 2);
            const int dark_cut = road_ref - 16;
            if (dark_cut > 0) {
                for (int c = margin_l + 1; c < margin_r; ++c) {
                    if (static_cast<int>(img[row][c]) <= dark_cut) {
                        dip_l = std::min(dip_l, c);
                        dip_r = std::max(dip_r, c);
                    }
                }
            }
        }

        if (dip_r < dip_l) continue;
        const int span_w = dip_r - dip_l + 1;
        const double span_mid = 0.5 * (dip_l + dip_r);
        if (span_w >= 4 && span_w <= 65 &&
            span_w <= lane_w * 0.62 &&
            std::fabs(span_mid - lane_mid) <= lane_w * 0.40) {
            row_has_dip[row] = true;
            row_dip_l[row] = dip_l;
            row_dip_r[row] = dip_r;
        }
    }

    int roi_count = 0;
    for (int row = 1; row <= max_row && roi_count < kMaxRois;) {
        if (!row_has_dip[row]) {
            ++row;
            continue;
        }
        int r0 = row;
        int r1 = row;
        int c0 = row_dip_l[row];
        int c1 = row_dip_r[row];
        int gap = 0;
        for (int r = row + 1; r <= max_row; ++r) {
            if (row_has_dip[r]) {
                const bool overlaps = (row_dip_r[r] + 8 >= c0 && row_dip_l[r] - 8 <= c1);
                if (!overlaps) break;
                r1 = r;
                c0 = std::min(c0, row_dip_l[r]);
                c1 = std::max(c1, row_dip_r[r]);
                gap = 0;
            } else if (++gap > 2) {
                break;
            }
        }
        row = r1 + 1;
        if (r1 - r0 + 1 < 2) continue;

        RoiBox box;
        box.r0 = std::max(0, r0 - 6);
        box.r1 = std::min(Height - 1, r1 + 6);
        box.c0 = std::max(0, c0 - 8);
        box.c1 = std::min(Width - 1, c1 + 8);
        if (box.r1 - box.r0 + 1 > kMaxRoiH) {
            const int mid = (r0 + r1) / 2;
            box.r0 = std::max(0, mid - kMaxRoiH / 2);
            box.r1 = std::min(Height - 1, box.r0 + kMaxRoiH - 1);
        }
        if (box.c1 - box.c0 + 1 > kMaxRoiW) {
            const int mid = (c0 + c1) / 2;
            box.c0 = std::max(0, mid - kMaxRoiW / 2);
            box.c1 = std::min(Width - 1, box.c0 + kMaxRoiW - 1);
        }
        rois[roi_count++] = box;
    }
    return roi_count;
}

template <int Height, int Width, typename WhiteBlockRowT>
inline RingDetectResult DetectTargetRingsFast(const uint8_t (&img)[Height][Width],
                                              uint8_t binary_threshold,
                                              const RoadBoundsRow (&bounds)[Height],
                                              int search_rows,
                                              const WhiteBlockRowT (&white_blocks)[Height])
{
    RingDetectResult result{};
    RoiBox rois[kMaxRois];
    result.roi_count = FindCandidateRois(img, binary_threshold, bounds, search_rows, white_blocks, rois);
    if (result.roi_count == 0) return result;

    // Stack-allocated buffers (0 heap allocations)
    int32_t sat[kMaxRoiH + 1][kMaxRoiW + 1];
    uint8_t local_white[kMaxRoiH][kMaxRoiW];
    uint8_t visited[kMaxRoiH][kMaxRoiW];
    uint16_t queue[kMaxRoiH * kMaxRoiW];

    for (int ri = 0; ri < result.roi_count; ++ri) {
        const RoiBox &roi = rois[ri];
        const int rh = roi.r1 - roi.r0 + 1;
        const int rw = roi.c1 - roi.c0 + 1;
        if (rh < 5 || rw < 7 || rh > kMaxRoiH || rw > kMaxRoiW) continue;

        // 1. Build integral image over ROI
        for (int x = 0; x <= rw; ++x) sat[0][x] = 0;
        for (int y = 0; y < rh; ++y) {
            int32_t row_sum = 0;
            sat[y + 1][0] = 0;
            const uint8_t *src = img[roi.r0 + y] + roi.c0;
            for (int x = 0; x < rw; ++x) {
                row_sum += src[x];
                sat[y + 1][x + 1] = sat[y][x + 1] + row_sum;
            }
        }

        // 2. 11x11 box adaptive threshold (C = 3): white if px > mean_11x11 - 3.
        // Larger window + tighter C prevent longitudinal motion-blurred top/bottom arcs from breaking open.
        constexpr int kRadius = 5;
        constexpr int kC = 3;
        for (int y = 0; y < rh; ++y) {
            const int y0 = std::max(0, y - kRadius);
            const int y1 = std::min(rh - 1, y + kRadius);
            const uint8_t *src = img[roi.r0 + y] + roi.c0;
            for (int x = 0; x < rw; ++x) {
                const int x0 = std::max(0, x - kRadius);
                const int x1 = std::min(rw - 1, x + kRadius);
                const int32_t area = (y1 - y0 + 1) * (x1 - x0 + 1);
                const int32_t sum = sat[y1 + 1][x1 + 1] - sat[y0][x1 + 1] - sat[y1 + 1][x0] + sat[y0][x0];
                local_white[y][x] = (static_cast<int32_t>(src[x]) * area > sum - kC * area) ? 1u : 0u;
                visited[y][x] = 0u;
            }
        }

        // 3. Find enclosed bright interior regions (bright hole inside dark ring shell)
        for (int sy = 1; sy < rh - 1; ++sy) {
            for (int sx = 1; sx < rw - 1; ++sx) {
                if (local_white[sy][sx] == 0u || visited[sy][sx] != 0u) continue;

                int qh = 0, qt = 0;
                queue[qt++] = static_cast<uint16_t>((sy << 8) | sx);
                visited[sy][sx] = 1u;

                bool touches_border = false;
                int min_y = sy, max_y = sy, min_x = sx, max_x = sx;
                int area = 0;
                int row_min_x[kMaxRoiH];
                int row_max_x[kMaxRoiH];
                int col_min_y[kMaxRoiW];
                int col_max_y[kMaxRoiW];
                for (int i = 0; i < rh; ++i) {
                    row_min_x[i] = rw;
                    row_max_x[i] = -1;
                }
                for (int j = 0; j < rw; ++j) {
                    col_min_y[j] = rh;
                    col_max_y[j] = -1;
                }

                while (qh < qt) {
                    const uint16_t packed = queue[qh++];
                    const int cy = packed >> 8;
                    const int cx = packed & 0xff;
                    ++area;
                    if (cy == 0 || cy == rh - 1 || cx == 0 || cx == rw - 1) touches_border = true;
                    min_y = std::min(min_y, cy);
                    max_y = std::max(max_y, cy);
                    min_x = std::min(min_x, cx);
                    max_x = std::max(max_x, cx);
                    row_min_x[cy] = std::min(row_min_x[cy], cx);
                    row_max_x[cy] = std::max(row_max_x[cy], cx);
                    col_min_y[cx] = std::min(col_min_y[cx], cy);
                    col_max_y[cx] = std::max(col_max_y[cx], cy);

                    const int dy[4] = {-1, 1, 0, 0};
                    const int dx[4] = {0, 0, -1, 1};
                    for (int d = 0; d < 4; ++d) {
                        const int ny = cy + dy[d];
                        const int nx = cx + dx[d];
                        if (ny >= 0 && ny < rh && nx >= 0 && nx < rw &&
                            local_white[ny][nx] != 0u && visited[ny][nx] == 0u) {
                            visited[ny][nx] = 1u;
                            queue[qt++] = static_cast<uint16_t>((ny << 8) | nx);
                        }
                    }
                }

                if (touches_border) continue;
                const int bw = max_x - min_x + 1;
                const int bh = max_y - min_y + 1;
                const int global_y0 = roi.r0 + min_y;
                const int global_y1 = roi.r0 + max_y;
                const int global_x0 = roi.c0 + min_x;
                const int global_x1 = roi.c0 + max_x;
                const int center_row = (global_y0 + global_y1) / 2;
                const int center_col = (global_x0 + global_x1) / 2;

                // Size & aspect gates: extend to far foreshortened rings (row >= 55: h>=2, w>=5)
                const bool far_ring = (center_row >= 55);
                const int min_bh = far_ring ? 2 : 3;
                const int min_bw = far_ring ? 5 : 6;
                if (bw < min_bw || bw > 55 || bh < min_bh || bh > 40) continue;
                if (!far_ring && bh == 3 && bw < 8) continue;
                if (bw < bh || bw > static_cast<int>(std::lround(3.6 * bh))) continue;
                if (area < static_cast<int>(0.42 * bw * bh)) continue;

                // Reject rectangular shapes (ends must narrow vs middle for height >= 4)
                if (bh >= 4) {
                    const int end_rows = std::max(1, bh / 4);
                    double end_w = 0.0, mid_w = 0.0;
                    int end_n = 0, mid_n = 0;
                    for (int off = 0; off < bh; ++off) {
                        const int ry = min_y + off;
                        if (row_max_x[ry] < row_min_x[ry]) continue;
                        const int w = row_max_x[ry] - row_min_x[ry] + 1;
                        if (off < end_rows || off >= bh - end_rows) {
                            end_w += w;
                            ++end_n;
                        }
                        if (off >= bh / 3 && off <= (2 * bh) / 3) {
                            mid_w += w;
                            ++mid_n;
                        }
                    }
                    if (end_n == 0 || mid_n == 0 || (end_w / end_n) >= 0.88 * (mid_w / mid_n)) continue;
                }

                // 4-directional ray verification: cast outward from the bright hole perimeter
                // so a 1px adaptive-threshold speck inside the bright interior cannot trip the ray early.
                const int seed_ly = (min_y + max_y) / 2;
                const int seed_lx = (min_x + max_x) / 2;
                int sample_ly = -1;
                int sample_lx = -1;
                if (local_white[seed_ly][seed_lx] != 0u) {
                    sample_ly = seed_ly;
                    sample_lx = seed_lx;
                } else {
                    const int dy[4] = {-1, 1, 0, 0};
                    const int dx[4] = {0, 0, -1, 1};
                    for (int d = 0; d < 4; ++d) {
                        const int ny = seed_ly + dy[d];
                        const int nx = seed_lx + dx[d];
                        if (ny >= min_y && ny <= max_y && nx >= min_x && nx <= max_x &&
                            local_white[ny][nx] != 0u) {
                            sample_ly = ny;
                            sample_lx = nx;
                            break;
                        }
                    }
                }
                if (sample_ly < 0) continue;

                auto cast_shell = [&](int dy, int dx, int start_y, int start_x,
                                      int max_inner, int max_shell, int &hit_y, int &hit_x) -> bool {
                    int y = start_y;
                    int x = start_x;
                    bool found_dark = false;
                    for (int s = 1; s <= max_inner + 2; ++s) {
                        y += dy;
                        x += dx;
                        if (y < 0 || y >= rh || x < 0 || x >= rw) return false;
                        if (local_white[y][x] == 0u) {
                            hit_y = y;
                            hit_x = x;
                            found_dark = true;
                            break;
                        }
                    }
                    if (!found_dark) return false;
                    // Confirm dark shell has finite thickness and exits back to genuine bright road (not dark floor)
                    for (int s = 1; s <= max_shell; ++s) {
                        y += dy;
                        x += dx;
                        if (y < 0 || y >= rh || x < 0 || x >= rw) return false;
                        if (local_white[y][x] != 0u &&
                            img[roi.r0 + y][roi.c0 + x] > binary_threshold) {
                            return true;
                        }
                    }
                    return false;
                };

                int uy = 0, ux = 0, ly = 0, lx = 0, left_y = 0, left_x = 0, right_y = 0, right_x = 0;
                const int max_shell_v = std::max(5, bh);
                const int max_shell_h = std::max(7, bw);
                const int start_up_y = (col_max_y[seed_lx] >= col_min_y[seed_lx]) ? col_max_y[seed_lx] : max_y;
                const int start_dn_y = (col_max_y[seed_lx] >= col_min_y[seed_lx]) ? col_min_y[seed_lx] : min_y;
                const int start_lt_x = (row_max_x[seed_ly] >= row_min_x[seed_ly]) ? row_min_x[seed_ly] : min_x;
                const int start_rt_x = (row_max_x[seed_ly] >= row_min_x[seed_ly]) ? row_max_x[seed_ly] : max_x;
                if (!cast_shell(1, 0, start_up_y, seed_lx, 2, max_shell_v, uy, ux) ||
                    !cast_shell(-1, 0, start_dn_y, seed_lx, 2, max_shell_v, ly, lx) ||
                    !cast_shell(0, -1, seed_ly, start_lt_x, 3, max_shell_h, left_y, left_x) ||
                    !cast_shell(0, 1, seed_ly, start_rt_x, 3, max_shell_h, right_y, right_x)) {
                    continue;
                }
                if (std::abs((right_x - left_x) - (bw + 1)) > 4 ||
                    std::abs((uy - ly) - (bh + 1)) > 4) {
                    continue;
                }

                // Grayscale contrast check matching original detector (image.cpp:296-301)
                const int g_seed = static_cast<int>(img[roi.r0 + sample_ly][roi.c0 + sample_lx]);
                const double ring_gray = 0.25 * (
                    static_cast<double>(img[roi.r0 + uy][roi.c0 + ux]) +
                    static_cast<double>(img[roi.r0 + ly][roi.c0 + lx]) +
                    static_cast<double>(img[roi.r0 + left_y][roi.c0 + left_x]) +
                    static_cast<double>(img[roi.r0 + right_y][roi.c0 + right_x]));
                if (!(g_seed > static_cast<int>(binary_threshold) + 6 &&
                      static_cast<double>(g_seed) - ring_gray >= 18.0)) {
                    continue;
                }

                // Road containment check
                const int shell_r0 = std::max(0, global_y0 - 1);
                const int shell_r1 = std::min(Height - 1, global_y1 + 1);
                if (shell_r0 < 1 || shell_r1 >= search_rows) continue;
                int obs_cnt = 0;
                bool inside = true;
                for (int r = shell_r0; r <= shell_r1; ++r) {
                    obs_cnt += bounds[r].observed ? 1 : 0;
                    if (global_x0 < bounds[r].left + 3 || global_x1 > bounds[r].right - 3) {
                        inside = false;
                        break;
                    }
                }
                const int shell_h = shell_r1 - shell_r0 + 1;
                if (!inside || obs_cnt * 5 < shell_h * 4) continue;
                const double lane_w = bounds[center_row].right - bounds[center_row].left;
                const double lane_mid = 0.5 * (bounds[center_row].left + bounds[center_row].right);
                if ((bw + 2) > lane_w * 0.58 || std::fabs(center_col - lane_mid) > lane_w * 0.38) continue;

                const int16_t out_row = static_cast<int16_t>(roi.r0 + (uy + ly) / 2);
                const int16_t out_col = static_cast<int16_t>(roi.c0 + (left_x + right_x) / 2);
                const double score = static_cast<double>(area) * (static_cast<double>(g_seed) - ring_gray);

                bool dup = false;
                for (int k = 0; k < result.count; ++k) {
                    if (std::abs(result.rings[k].row - out_row) <= 2 &&
                        std::abs(result.rings[k].col - out_col) <= 2) {
                        dup = true;
                        if (score > result.rings[k].score) {
                            result.rings[k] = {out_row, out_col, score};
                        }
                        break;
                    }
                }
                if (!dup && result.count < kMaxRings) {
                    result.rings[result.count++] = {out_row, out_col, score};
                }
            }
        }
    }

    double best_score = -1.0;
    for (int k = 0; k < result.count; ++k) {
        if (result.rings[k].score > best_score) {
            best_score = result.rings[k].score;
            result.best_index = k;
        }
    }
    return result;
}

} // namespace ring_detector_fast

#endif /* APP_RING_DETECTOR_FAST_H */
