#include "image.h"
#include "image_preprocess.h"
#include "ring_detector_fast.h"
#include "zebra_detector_fast.h"
#include <string.h>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <vector>
#include <opencv2/imgproc.hpp>
#include <opencv2/core/version.hpp>
#if CV_VERSION_MAJOR >= 5
#include <opencv2/geometry/2d.hpp>
#endif
#include "board_config.h"
#include "camera_driver.h"
#ifdef SMARTCAR_OFFLINE
#include "camera.h" // 仅本机测试提供 grayFrame；板卡继续使用摄像头原图。
#endif

uint8_t g_VideoImageData[MAX_VIDEO_LINE][MAX_VIDEO_POINT]; // 灰度图像数组
uint8_t binary_threshold = 130; // OTSU 阈值


int edge_num_l = 0; // 左边沿点数
ImagePoint edge_l[MAX_EDGE_POINT_NUM]; // 左边沿点数组
int edge_num_r = 0; // 右边沿点数
ImagePoint edge_r[MAX_EDGE_POINT_NUM]; // 右边沿点数组
int mid_point_num = 0; // 中线点数
ImagePoint mid_points[MAX_MID_POINT_NUM]; // 中线点数组

int turning_center = IMAGE_CENTER_X; // 转向中心，默认在图像正中间
static float g_turning_center_f = static_cast<float>(IMAGE_CENTER_X);
static int g_straight_corridor_hold = 0;
static double g_last_corridor_c0 = IMAGE_CENTER_X;
static double g_last_corridor_k = 0.0;

static cv::Mat g_raw_frame; // 摄像头原始 BGR 图像
static cv::Mat g_roi_gray;
static cv::Mat g_gray_frame; // 灰度图
static cv::Mat g_binary_frame; // OTSU 二值化图像
static bool g_gray_frame_dirty = false;
static bool g_binary_frame_dirty = false;
static uint8_t g_frame_otsu_threshold = 0;
static cv::Mat g_overlay_display;
static cv::Mat g_overlay_frame; // 带算法标注的调试图
static int g_cross_first_row = -1;
static int g_cross_last_row = -1;
static int g_cross_exit_begin[2] = {-1, -1};
static int g_cross_exit_end[2] = {-1, -1};
static double g_previous_curve_correction[TURNING_CALC_HEIGHT + 1] = {};
static double g_curve_control_col[TURNING_CALC_HEIGHT + 1] = {};
static int g_curve_control_rows = 0;
static bool g_curve_correction_initialized = false;
static std::vector<ImagePoint> g_target_ring_centers;
static bool g_ring_detection_enabled = true;
static bool g_target_ring_detected = false;
static ImagePoint g_target_ring_center = {-1, -1};
static ImageZebraObservation g_zebra_observation;
static ImagePathDiagnostics g_path_diagnostics;
static int g_lost_line_frames = 0;

struct TargetSearchRow
{
    int left = -1;
    int right = -1;
    bool observed = false;
};
static TargetSearchRow g_target_search[MAX_VIDEO_LINE];
static int g_target_search_rows = 0;

// 为了代码简短的重命名宏定义
#define IMG                 g_VideoImageData        // 灰度图像数组
#define IMG_H               MAX_VIDEO_LINE          // 图像高度
#define IMG_W               MAX_VIDEO_POINT         // 图像宽度
#define MAX_WB_NUM          MAX_WHITE_BLOCK_NUM     // 每行最大白块数量
#define TURN_HEIGHT         TURNING_CALC_HEIGHT     // 转向中心计算高度

static_assert(CAMERA_ROI_HEIGHT == IMG_H && CAMERA_ROI_WIDTH == IMG_W,
              "Vision cache dimensions must match the camera ROI");

static constexpr int kCurveMinWhiteWidth = 3;
static image_preprocess::CachedWhiteBlockRow<MAX_WB_NUM, kCurveMinWhiteWidth> g_white_block_rows[IMG_H];

// 实用宏定义函数
#define IS_WHITE(x, y)      (IMG[(x)][(y)] > binary_threshold)
#ifndef MIN
#define MIN(a, b)           ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b)           ((a) > (b) ? (a) : (b))
#endif

static void reset_target_ring()
{
    g_target_ring_centers.clear();
    g_target_ring_detected = false;
    g_target_ring_center = {-1, -1};
    g_target_search_rows = 0;
    std::fill(g_target_search, g_target_search + IMG_H, TargetSearchRow{});
}

// 只检查局部边界方向，不要求左右候选属于同一个白块。
static bool target_edge_candidate(int row, int col, int inward)
{
    if(!IS_WHITE(row, col)) return false;
    for(int distance = 1; distance <= 2; ++distance)
    {
        const int inside = col + inward * distance;
        const int outside = col - inward * distance;
        if(inside >= 0 && inside < IMG_W && !IS_WHITE(row, inside)) return false;
        if(outside >= 0 && outside < IMG_W && IS_WHITE(row, outside)) return false;
    }
    return true;
}

static double predict_target_edge(int row, int side)
{
    double sum_row = 0, sum_col = 0, sum_row2 = 0, sum_product = 0;
    int count = 0, latest_row = -1;
    double latest_col = 0;
    for(int previous = row - 1; previous >= 0 && count < 6; --previous)
    {
        // 缺失行的预测不能递归充当真实观测。
        if(!g_target_search[previous].observed) continue;
        const double col = side == 0 ? g_target_search[previous].left : g_target_search[previous].right;
        if(latest_row < 0) { latest_row = previous; latest_col = col; }
        sum_row += previous; sum_col += col;
        sum_row2 += previous * previous; sum_product += previous * col;
        ++count;
    }
    if(count < 2) return latest_col;
    const double denominator = count * sum_row2 - sum_row * sum_row;
    const double slope = std::clamp((count * sum_product - sum_row * sum_col) / denominator, -3.0, 3.0);
    return latest_col + slope * (row - latest_row);
}

static void find_target_search_range()
{
    int missing = 0;
    for(int row = 0; row < IMG_H; ++row)
    {
        int candidates[2][IMG_W];
        int cand_count[2] = {0, 0};
        for(int col = 0; col < IMG_W; ++col)
        {
            if(target_edge_candidate(row, col, 1)) candidates[0][cand_count[0]++] = col;
            if(target_edge_candidate(row, col, -1)) candidates[1][cand_count[1]++] = col;
        }
        double predicted[2] = {};
        if(row == 0)
        {
            double best = 1e9;
            for(int left_index = 0; left_index < cand_count[0]; ++left_index)
            for(int right_index = 0; right_index < cand_count[1]; ++right_index)
            {
                const int left = candidates[0][left_index], right = candidates[1][right_index];
                if(left > IMAGE_CENTER_X || right < IMAGE_CENTER_X || right-left < IMG_W*0.4) continue;
                const double score = 3*std::abs((left+right)/2.0-IMAGE_CENTER_X) +
                                     std::abs(right-left-IMG_W*0.81);
                if(score < best) { best = score; predicted[0] = left; predicted[1] = right; }
            }
            if(best == 1e9) break;
        }
        else
        {
            predicted[0] = predict_target_edge(row, 0);
            predicted[1] = predict_target_edge(row, 1);
        }
        const double width = predicted[1]-predicted[0];
        if(width < 12) break;
        const double window = std::clamp(width*0.08, 5.0, 10.0);
        int selected[2] = {static_cast<int>(std::lround(predicted[0])),
                           static_cast<int>(std::lround(predicted[1]))};
        bool observed[2] = {};
        for(int side = 0; side < 2; ++side)
        {
            double best = window + 0.01;
            for(int index = 0; index < cand_count[side]; ++index)
            {
                const int col = candidates[side][index];
                const double distance = std::abs(col-predicted[side]);
                if(distance <= window && distance < best)
                { selected[side] = col; best = distance; observed[side] = true; }
            }
        }
        bool reliable = observed[0] && observed[1] &&
            std::abs(selected[1]-selected[0]-width) <= std::max(8.0,width*0.12);
        if(!reliable)
        {
            // 十字旁支或障碍遮挡时仅短距离外推，不跳到整行最外侧白点。
            selected[0] = static_cast<int>(std::lround(predicted[0]));
            selected[1] = static_cast<int>(std::lround(predicted[1]));
            if(++missing > 6) break;
        }
        else missing = 0;
        if(selected[0] < 0 || selected[1] >= IMG_W || selected[0] >= selected[1]) break;
        g_target_search[row] = {selected[0],selected[1],reliable};
        g_target_search_rows = row+1;
    }
    // 单行入口不足以确认主赛道。
    if(g_target_search_rows < 5) g_target_search_rows = 0;
}

void Image_SetRingDetectionEnabled(bool enabled)
{
    g_ring_detection_enabled = enabled;
}

static void detect_target_ring()
{
    reset_target_ring();
    if(!g_ring_detection_enabled) return;
    find_target_search_range();
    if(g_target_search_rows == 0) return;

    ring_detector_fast::RoadBoundsRow bounds[IMG_H];
    for(int r = 0; r < g_target_search_rows; ++r)
    {
        bounds[r] = {g_target_search[r].left, g_target_search[r].right, g_target_search[r].observed};
    }
    const auto fast = ring_detector_fast::DetectTargetRingsFast<IMG_H, IMG_W>(
        IMG, binary_threshold, bounds, g_target_search_rows, g_white_block_rows);
    for(int k = 0; k < fast.count; ++k)
    {
        g_target_ring_centers.push_back(ImagePoint{
            static_cast<int16_t>(fast.rings[k].row),
            static_cast<int16_t>(fast.rings[k].col)
        });
    }
    if(fast.best_index >= 0)
    {
        g_target_ring_detected = true;
        g_target_ring_center = ImagePoint{
            static_cast<int16_t>(fast.rings[fast.best_index].row),
            static_cast<int16_t>(fast.rings[fast.best_index].col)
        };
    }
}

/**
 * @brief 图像处理初始化，清空上一轮的遗留变量
 */
static void variable_init(void)
{
    edge_num_l = 0;
    edge_num_r = 0;
    mid_point_num = 0;
    g_cross_first_row = -1;
    g_cross_last_row = -1;
    std::fill(g_cross_exit_begin, g_cross_exit_begin + 2, -1);
    std::fill(g_cross_exit_end, g_cross_exit_end + 2, -1);
    g_curve_control_rows = 0;
}

// 用进入十字前的边沿点求 x(row) = slope * row + intercept。
static bool fit_edge_line(const ImagePoint *edge, int end_row, double &slope, double &intercept,
                          int first_row = -1, int min_count = 8)
{
    const int begin_row = first_row >= 0 ? first_row : MAX(0, end_row - 12);
    const int count = end_row - begin_row;
    if(count < min_count)
    {
        return false;
    }

    double sum_row = 0.0;
    double sum_col = 0.0;
    double sum_row2 = 0.0;
    double sum_product = 0.0;
    for(int row = begin_row; row < end_row; row++)
    {
        sum_row += row;
        sum_col += edge[row].y;
        sum_row2 += row * row;
        sum_product += row * edge[row].y;
    }
    const double denominator = count * sum_row2 - sum_row * sum_row;
    if(denominator == 0.0)
    {
        return false;
    }
    slope = (count * sum_product - sum_row * sum_col) / denominator;
    intercept = (sum_col - slope * sum_row) / count;
    return true;
}

static int fitted_col(double slope, double intercept, int row)
{
    return std::max(0, std::min(IMG_W - 1, static_cast<int>(std::lround(slope * row + intercept))));
}

// 正入十字会让两侧边沿在相近的行突然向外扩张。只在两侧都出现拐点时补线。
static void fill_straight_cross(void)
{
    const int count = MIN(edge_num_l, edge_num_r);
    for(int left_row = 8; left_row < count; left_row++)
    {
        if(edge_l[left_row - 1].y - edge_l[left_row].y < 12)
        {
            continue;
        }
        const int first_right = MAX(8, left_row - 6);
        const int last_right = MIN(count - 1, left_row + 6);
        for(int right_row = first_right; right_row <= last_right; right_row++)
        {
            if(edge_r[right_row].y - edge_r[right_row - 1].y < 12)
            {
                continue;
            }
            const int first_row = MIN(left_row, right_row);
            const int width_before = edge_r[first_row - 1].y - edge_l[first_row - 1].y;
            if(edge_l[first_row - 1].y <= 3 || edge_r[first_row - 1].y >= IMG_W - 4 ||
               width_before < 30 || width_before > 135)
            {
                continue;
            }

            int leftmost = IMG_W - 1;
            int rightmost = 0;
            for(int row = first_row; row <= MIN(count - 1, MAX(left_row, right_row) + 8); row++)
            {
                leftmost = MIN(leftmost, edge_l[row].y);
                rightmost = MAX(rightmost, edge_r[row].y);
            }
            if(leftmost > 3 || rightmost < IMG_W - 15)
            {
                continue;
            }

            double left_slope = 0.0;
            double left_intercept = 0.0;
            double right_slope = 0.0;
            double right_intercept = 0.0;
            if(!fit_edge_line(edge_l, first_row, left_slope, left_intercept) ||
               !fit_edge_line(edge_r, first_row, right_slope, right_intercept))
            {
                continue;
            }

            // 上方重新出现与预测边沿相符的连续赛道时，停止补线。
            int resume_row = count;
            for(int row = MAX(left_row, right_row) + 3; row + 2 < count; row++)
            {
                bool recovered = true;
                for(int offset = 0; offset < 3; offset++)
                {
                    const int current = row + offset;
                    recovered = recovered && edge_l[current].y > 3 && edge_r[current].y < IMG_W - 4 &&
                        std::abs(edge_l[current].y - fitted_col(left_slope, left_intercept, current)) <= 10 &&
                        std::abs(edge_r[current].y - fitted_col(right_slope, right_intercept, current)) <= 10;
                }
                if(recovered)
                {
                    resume_row = row;
                    break;
                }
            }

            int last_filled = first_row - 1;
            for(int row = first_row; row < resume_row; row++)
            {
                const int left = fitted_col(left_slope, left_intercept, row);
                const int right = fitted_col(right_slope, right_intercept, row);
                if(left + 5 >= right)
                {
                    break;
                }
                edge_l[row].y = left;
                edge_r[row].y = right;
                last_filled = row;
            }
            if(last_filled >= first_row)
            {
                g_cross_first_row = first_row;
                g_cross_last_row = last_filled;
            }
            return;
        }
    }
}

// 从十字出口上方的真实直线边沿向下补线；两端都可见时连接同侧的入口、出口边沿。
static void fill_cross_exit_from_straights(void)
{
    const int count = MIN(edge_num_l, edge_num_r);
    for(int left_row = 16; left_row <= MIN(75, count - 13); left_row++)
    {
        if(edge_l[left_row].y - edge_l[left_row - 1].y < 10) continue;
        for(int right_row = MAX(16, left_row - 12);
            right_row <= MIN(MIN(75, count - 13), left_row + 12); right_row++)
        {
            if(edge_r[right_row - 1].y - edge_r[right_row].y < 10) continue;
            const int first = MIN(left_row, right_row);
            const int last = MAX(left_row, right_row);
            int clipped = 0;
            int recovered = 0;
            for(int row = first - 12; row < first; row++)
                clipped += edge_l[row].y <= 3 && edge_r[row].y >= IMG_W - 5;
            for(int row = last + 2; row < last + 12; row++)
            {
                const int width = edge_r[row].y - edge_l[row].y;
                recovered += edge_l[row].y > 8 && edge_r[row].y < IMG_W - 10 &&
                    width >= 30 && width <= 135;
            }
            if(clipped < 9 || recovered < 8) continue;

            const ImagePoint *edges[2] = {edge_l, edge_r};
            const int corners[2] = {left_row, right_row};
            const int ends[2] = {left_row + 1, right_row + 1};
            int begins[2] = {};
            int proposed[2][IMG_H] = {};
            bool valid = true;
            for(int side = 0; side < 2 && valid; side++)
            {
                const ImagePoint *edge = edges[side];
                const int corner = corners[side];
                double slope = 0.0;
                double intercept = 0.0;
                valid = fit_edge_line(edge, corner + 13, slope, intercept);
                for(int row = corner + 1; row < corner + 13 && valid; row++)
                    valid = edge[row].y > 3 && edge[row].y < IMG_W - 4 &&
                        std::abs(edge[row].y - (slope * row + intercept)) <= 1.5;
                valid = valid && (side == 0 ? slope >= -0.15 && slope <= 1.5 :
                                              slope >= -1.5 && slope <= 0.15);
                if(!valid) break;

                // 横向白区里可能有孤立噪点；至少连续 8 行真实边沿才能作为下端点。
                int begin = 0;
                for(int end = corner - 1; end >= 7; end--)
                {
                    bool continuous = true;
                    for(int row = end - 7; row <= end && continuous; row++)
                    {
                        continuous = edge[row].y > 3 && edge[row].y < IMG_W - 4;
                        if(row > end - 7)
                            continuous = continuous && std::abs(edge[row].y - edge[row - 1].y) <= 2;
                    }
                    if(continuous)
                    {
                        begin = end + 1;
                        break;
                    }
                }
                begins[side] = begin;
                const int upper = ends[side];
                if(begin > 0)
                    slope = static_cast<double>(edge[upper].y - edge[begin - 1].y) /
                        (upper - begin + 1);
                valid = side == 0 ? slope >= -0.15 && slope <= 1.5 : slope >= -1.5 && slope <= 0.15;
                if(!valid) break;
                // 内收的第一行仍可能位于横向开口，连接其上方已进入直线段的点。
                intercept = edge[upper].y - slope * upper;
                for(int row = 0; row < count; row++)
                    proposed[side][row] = row >= begin && row < upper ?
                        static_cast<int>(std::lround(slope * row + intercept)) : edge[row].y;
            }
            if(!valid) continue;

            int off_road_edges = 0;
            for(int row = 0; row <= last && valid; row++)
            {
                const int center = (proposed[0][row] + proposed[1][row]) / 2;
                valid = proposed[1][row] - proposed[0][row] >= 10 &&
                    center >= 0 && center < IMG_W && IS_WHITE(row, center);
                for(int side = 0; side < 2; side++)
                {
                    const int col = proposed[side][row];
                    if(row >= begins[side] && row < ends[side] && col >= 1 && col < IMG_W - 1)
                        off_road_edges += !IS_WHITE(row, col - 1) && !IS_WHITE(row, col) &&
                            !IS_WHITE(row, col + 1);
                }
            }
            if(!valid || off_road_edges > 2) continue;

            for(int row = 0; row < count; row++)
            {
                // 保留画面外的虚拟边界坐标，避免裁到图像边缘后把中点拉偏。
                edge_l[row].y = static_cast<int16_t>(proposed[0][row]);
                edge_r[row].y = static_cast<int16_t>(proposed[1][row]);
            }
            std::copy(begins, begins + 2, g_cross_exit_begin);
            std::copy(ends, ends + 2, g_cross_exit_end);
            g_cross_first_row = MIN(begins[0], begins[1]);
            g_cross_last_row = last;
            return;
        }
    }
}


// 新增恢复分支的参数：行数/列数均为当前 160x97 图像像素，非距离或时间。
namespace cross_recovery {
constexpr int bottom_rows = 8;
constexpr int bottom_clipped_rows = 7;
constexpr int exit_support_rows = 12;
constexpr int exit_search_end_row = 45;
constexpr int corner_span_rows = 3;
constexpr int corner_lookback_rows = 5;
constexpr int corner_inward_cols = 16;
constexpr double fit_error_cols = 1.5;
constexpr double exit_slope_limit = 1.5; // 列/行
constexpr int bottom_min_width_cols = 60;
constexpr double bottom_max_width_ratio = 1.5;
constexpr int outside_edge_rows = 2;
constexpr int preferred_far_rows = 8;
constexpr int minimum_far_rows = 4; // 仅图像顶部裁切时缩短，仍要求入口及连接白区证据。
constexpr int clipped_width_cols = 6;
constexpr int clipped_tail_width_cols = 3;
constexpr double clipped_slope_limit = 3.5; // 单侧出画时真实边段允许的列/行变化。
}

// 出口一侧为突变、另一侧渐渐恢复时，逐点跳变阈值会漏掉十字。
// 要求近场双侧出画、真实出口连续且内收、至少一侧有角点，再向下补缺失段。
static void fill_clipped_cross_exit(void)
{
    using namespace cross_recovery;
    const int count = MIN(edge_num_l, edge_num_r);
    if(count < bottom_rows + exit_support_rows) return;
    int clipped = 0;
    for(int row = 0; row < bottom_rows; ++row)
        clipped += edge_l[row].y <= 3 && edge_r[row].y >= IMG_W - 4;
    if(clipped < bottom_clipped_rows) return;

    for(int upper = bottom_rows; upper + exit_support_rows < count &&
        upper < exit_search_end_row; ++upper)
    {
        double slopes[2] = {}, intercepts[2] = {};
        const ImagePoint *edges[2] = {edge_l, edge_r};
        bool valid = true;
        int corners = 0;
        for(int side = 0; side < 2 && valid; ++side)
        {
            valid = fit_edge_line(edges[side], upper + exit_support_rows,
                                  slopes[side], intercepts[side], upper);
            for(int row = upper; row < upper + exit_support_rows && valid; ++row)
                valid = edges[side][row].y > 3 && edges[side][row].y < IMG_W - 4 &&
                    std::abs(edges[side][row].y - slopes[side]*row - intercepts[side]) <= fit_error_cols;
            valid = valid && (side == 0 ? slopes[side] >= 0 && slopes[side] <= exit_slope_limit :
                                         slopes[side] >= -exit_slope_limit && slopes[side] <= 0.15);
            for(int row = MAX(corner_span_rows, upper - corner_lookback_rows); row <= upper; ++row)
                corners += side == 0 ? edges[side][row].y - edges[side][row-corner_span_rows].y >= corner_inward_cols :
                                       edges[side][row-corner_span_rows].y - edges[side][row].y >= corner_inward_cols;
        }
        const double bottom_width = intercepts[1] - intercepts[0];
        if(!valid || corners == 0 || bottom_width < bottom_min_width_cols ||
           bottom_width > IMG_W * bottom_max_width_ratio) continue;

        int proposed[2][IMG_H] = {};
        int outside = 0;
        for(int row = 0; row < upper && valid; ++row)
        {
            for(int side = 0; side < 2; ++side)
            {
                const int col = static_cast<int>(std::lround(slopes[side]*row + intercepts[side]));
                proposed[side][row] = col;
                if(col > 0 && col < IMG_W-1)
                    outside += !IS_WHITE(row,col-1) && !IS_WHITE(row,col) && !IS_WHITE(row,col+1);
            }
            const int center = (proposed[0][row] + proposed[1][row])/2;
            valid = proposed[1][row] - proposed[0][row] >= 10 &&
                    center >= 0 && center < IMG_W && IS_WHITE(row,center);
        }
        if(!valid || outside > outside_edge_rows) continue;
        for(int row = 0; row < upper; ++row)
        {
            // 虚拟边界不裁到画面边缘；裁切会改变中心位置。
            edge_l[row].y = static_cast<int16_t>(proposed[0][row]);
            edge_r[row].y = static_cast<int16_t>(proposed[1][row]);
        }
        g_cross_first_row = 0;
        g_cross_last_row = upper - 1;
        g_cross_exit_begin[0] = g_cross_exit_begin[1] = 0;
        g_cross_exit_end[0] = g_cross_exit_end[1] = upper;
        return;
    }
}

// 斜入时两侧入口角点可相差几十行；各自使用开口之前的直线，不能共用一个拟合窗口。
static void fill_staggered_cross(void)
{
    const int count = MIN(edge_num_l, edge_num_r);
    const ImagePoint *edges[2] = {edge_l, edge_r};
    for(int left = 12; left + 7 < count; left++)
    {
        if(edge_l[left - 1].y - edge_l[left + 3].y < 10) continue;
        for(int right = MAX(12, left - 35); right <= MIN(count - 8, left + 35); right++)
        {
            if(std::abs(right - left) <= 6 || edge_r[right + 3].y - edge_r[right - 1].y < 10) continue;
            const int corners[2] = {left, right};
            double slopes[2] = {}, intercepts[2] = {};
            int ends[2] = {count, count};
            bool valid = true;
            for(int side = 0; side < 2 && valid; side++)
            {
                const int corner = corners[side]; const ImagePoint *edge = edges[side];
                valid = fit_edge_line(edge, corner, slopes[side], intercepts[side]) &&
                    std::abs(slopes[side]) <= 1.8;
                for(int row = corner - 12; row < corner && valid; row++)
                    valid = edge[row].y > 3 && edge[row].y < IMG_W - 4 &&
                        std::abs(edge[row].y - slopes[side] * row - intercepts[side]) <= 1.5;
                int expanded = 0;
                for(int row = corner; row < MIN(count, corner + 8); row++)
                {
                    const double error = edge[row].y - slopes[side] * row - intercepts[side];
                    expanded += side == 0 ? error < -12 : error > 12;
                }
                valid = valid && expanded >= 3;
                for(int row = corner + 4; row + 2 < count; row++)
                {
                    bool recovered = true;
                    for(int r = row; r < row + 3; r++)
                        recovered = recovered && edge[r].y > 3 && edge[r].y < IMG_W - 4 &&
                            std::abs(edge[r].y - slopes[side] * r - intercepts[side]) <= 8;
                    if(recovered) { ends[side] = row; break; }
                }
            }
            if(!valid || slopes[1] - slopes[0] > 0.15) continue;
            int proposed[2][IMG_H] = {};
            for(int row = 0; row < count && valid; row++)
            {
                for(int side = 0; side < 2; side++)
                    proposed[side][row] = row >= corners[side] && row < ends[side] ?
                        static_cast<int>(std::lround(slopes[side] * row + intercepts[side])) : edges[side][row].y;
                const int center = (proposed[0][row] + proposed[1][row]) / 2;
                if(row >= MIN(left, right) && row < MAX(ends[0], ends[1]))
                {
                    valid = proposed[1][row] - proposed[0][row] >= 10 && center >= 0 && center < IMG_W &&
                        IS_WHITE(row, center);
                    for(int side = 0; side < 2 && valid; side++)
                    {
                        const int c = proposed[side][row];
                        if(row >= corners[side] && row < ends[side] && c >= 1 && c < IMG_W - 1)
                            valid = IS_WHITE(row,c-1) || IS_WHITE(row,c) || IS_WHITE(row,c+1);
                    }
                }
            }
            if(!valid) continue;
            for(int row = 0; row < count; row++)
            { edge_l[row].y = static_cast<int16_t>(proposed[0][row]);
              edge_r[row].y = static_cast<int16_t>(proposed[1][row]); }
            std::copy(corners, corners + 2, g_cross_exit_begin);
            std::copy(ends, ends + 2, g_cross_exit_end);
            g_cross_first_row = MIN(left, right); g_cross_last_row = MAX(ends[0], ends[1]) - 1;
            return;
        }
    }
}

// 先保留原完整出口检测；补充分支才允许顶端短边段或单侧出画。
// 裁切侧仅代表可见范围，不声称找到了画面外的真实边界；另一侧必须有入口角点支持。
// 两侧均出画不能确认出口。短边段仍需通过方向、独立候选和逐行白区校验。
static void fill_oblique_cross(bool supplemental = false)
{
    const int original_count = MIN(edge_num_l, edge_num_r);
    if(original_count < 45) return;
    for(int upper = 48; upper + (supplemental ? cross_recovery::minimum_far_rows - 1 : 9) < IMG_H; upper++)
    {
        const int support = supplemental ? MIN(cross_recovery::preferred_far_rows, IMG_H-upper) : 10;
        for(int col = supplemental ? 0 : 4; col < IMG_W - 4; col++)
        {
            if(!IS_WHITE(upper, col) || (col > 0 && IS_WHITE(upper, col - 1))) continue;
            ImagePoint lane[2][IMG_H] = {};
            int previous_left = col, previous_right = col;
            while(previous_right + 1 < IMG_W && IS_WHITE(upper, previous_right + 1)) previous_right++;
            if(!supplemental && previous_right >= IMG_W-4) continue;
            const bool clipped_left = col == 0;
            const bool clipped_right = previous_right == IMG_W - 1;
            const int min_width = clipped_left || clipped_right ? cross_recovery::clipped_width_cols : 20;
            if((clipped_left && clipped_right) || previous_right - col < min_width) continue;
            int independent = 0;
            bool valid = true;
            for(int row = upper; row < upper + support && valid; row++)
            {
                int best_left = -1, best_right = -1;
                for(int begin = 0; begin < IMG_W; )
                {
                    if(!IS_WHITE(row, begin)) { begin++; continue; }
                    int end = begin;
                    while(end + 1 < IMG_W && IS_WHITE(row, end + 1)) end++;
                    if((clipped_left ? begin == 0 : begin > 3) &&
                       (clipped_right ? end == IMG_W - 1 : end < IMG_W - 4) &&
                       end - begin >= min_width && end - begin <= 130 &&
                       std::abs(begin - previous_left) <= 3 && std::abs(end - previous_right) <= 3)
                    { best_left = begin; best_right = end; }
                    begin = end + 1;
                }
                valid = best_left >= 0;
                if(!valid) break;
                lane[0][row] = {static_cast<int16_t>(row), static_cast<int16_t>(best_left)};
                lane[1][row] = {static_cast<int16_t>(row), static_cast<int16_t>(best_right)};
                independent += row < original_count &&
                    (std::abs(best_left - edge_l[row].y) > 15 || std::abs(best_right - edge_r[row].y) > 15);
                previous_left = best_left; previous_right = best_right;
            }
            if(!valid || independent < 3) continue;
            double slopes[2] = {}, intercepts[2] = {};
            for(int side = 0; side < 2 && valid; side++)
            {
                valid = fit_edge_line(lane[side], upper + support, slopes[side], intercepts[side], upper, support);
                for(int row = upper; row < upper + support && valid; row++)
                    valid = std::abs(lane[side][row].y - slopes[side] * row - intercepts[side]) <= 1.5;
            }
            const double max_slope = clipped_left || clipped_right ? cross_recovery::clipped_slope_limit : 1.8;
            const double bottom_width = intercepts[1] - intercepts[0];
            const double bottom_center = (intercepts[0] + intercepts[1]) / 2.0;
            if(!valid || std::abs(slopes[0]) > max_slope || std::abs(slopes[1]) > max_slope ||
               slopes[1] - slopes[0] > 0.15 ||
               (!(clipped_left || clipped_right) && (bottom_width < 35 || bottom_width > 230 ||
               std::abs(bottom_center - (edge_l[0].y + edge_r[0].y) / 2.0) > 35))) continue;

            int begins[2] = {0, 0};
            int corners = 0;
            int proposed[2][IMG_H] = {};
            const ImagePoint *edges[2] = {edge_l, edge_r};
            for(int side = 0; side < 2; side++)
            {
                const ImagePoint *edge = edges[side];
                for(int row = 12; row < MIN(upper - 5, original_count - 4); row++)
                {
                    double lower_slope = 0.0, lower_intercept = 0.0;
                    if(!fit_edge_line(edge, row, lower_slope, lower_intercept)) continue;
                    bool reliable = std::abs(lower_slope) <= max_slope;
                    for(int r = row - 12; r < row && reliable; r++)
                        reliable = edge[r].y > 3 && edge[r].y < IMG_W - 4 &&
                            std::abs(edge[r].y - lower_slope * r - lower_intercept) <= 1.5;
                    if(!reliable) continue;
                    int departure = 0;
                    for(int r = row; r < row + 4; r++)
                    {
                        const double error = edge[r].y - lower_slope * r - lower_intercept;
                        departure += side == 0 ? error < -8 : error > 8;
                    }
                    if(departure >= 3)
                    { begins[side] = row; corners++; break; }
                }
                if(begins[side] > 0)
                {
                    slopes[side] = double(lane[side][upper].y - edge[begins[side] - 1].y) /
                        (upper - begins[side] + 1);
                    intercepts[side] = lane[side][upper].y - slopes[side] * upper;
                }
                for(int row = 0; row < upper; row++)
                    proposed[side][row] = row < begins[side] ? edge[row].y :
                        static_cast<int>(std::lround(slopes[side] * row + intercepts[side]));
            }
            if(corners == 0 || (clipped_left && begins[1]==0) || (clipped_right && begins[0]==0)) continue;
            int open_rows = 0;
            for(int row = MIN(begins[0], begins[1]); row < MIN(upper, original_count); row++)
                open_rows += edge_r[row].y - edge_l[row].y > proposed[1][row] - proposed[0][row] + 18;
            if(open_rows < 6) continue;

            int count = upper;
            previous_left = lane[0][upper].y; previous_right = lane[1][upper].y;
            for(int row = upper; row < IMG_H; row++)
            {
                int best_left = -1, best_right = -1;
                double best_score = 1e9;
                for(int begin = 0; begin < IMG_W; )
                {
                    if(!IS_WHITE(row, begin)) { begin++; continue; }
                    int end = begin;
                    while(end + 1 < IMG_W && IS_WHITE(row, end + 1)) end++;
                    const double score = std::abs(begin - previous_left) + std::abs(end - previous_right);
                    if(end - begin >= (clipped_left || clipped_right ? cross_recovery::clipped_tail_width_cols : 10) && score < best_score &&
                       MIN(end, previous_right) >= MAX(begin, previous_left))
                    { best_score = score; best_left = begin; best_right = end; }
                    begin = end + 1;
                }
                if(best_left < 0 || best_score > 20) break;
                proposed[0][row] = best_left; proposed[1][row] = best_right;
                previous_left = best_left; previous_right = best_right; count++;
            }
            int outside_edges = 0;
            for(int row = 0; row < count && valid; row++)
            {
                const int center = (proposed[0][row] + proposed[1][row]) / 2;
                valid = proposed[1][row] - proposed[0][row] >= (clipped_left || clipped_right ? cross_recovery::clipped_tail_width_cols : 10) && center >= 0 && center < IMG_W &&
                    IS_WHITE(row, center);
                for(int side = 0; side < 2; side++)
                {
                    const int c = proposed[side][row];
                    if(row >= begins[side] && row < upper && c >= 1 && c < IMG_W - 1)
                        outside_edges += !IS_WHITE(row, c-1) && !IS_WHITE(row,c) && !IS_WHITE(row,c+1);
                }
            }
            if(!valid || outside_edges > 2) continue;
            for(int row = 0; row < count; row++)
            {
                edge_l[row] = {static_cast<int16_t>(row), static_cast<int16_t>(proposed[0][row])};
                edge_r[row] = {static_cast<int16_t>(row), static_cast<int16_t>(proposed[1][row])};
            }
            edge_num_l = edge_num_r = count;
            std::copy(begins, begins + 2, g_cross_exit_begin);
            g_cross_exit_end[0] = g_cross_exit_end[1] = upper;
            g_cross_first_row = MIN(begins[0], begins[1]);
            g_cross_last_row = upper - 1;
            return;
        }
    }
}

// 只在十字补线后平滑中线；普通赛道仍使用最初版的逐行中点。
static double fit_cross_midpoint(int target_row, const int *centers, int count)
{
    const int first = MAX(0, target_row - 12);
    const int last = MIN(count - 1, target_row + 12);
    if(last - first < 2)
    {
        return centers[target_row];
    }

    double matrix[3][4] = {};
    for(int row = first; row <= last; row++)
    {
        const double x = row - target_row;
        const double x2 = x * x;
        const double basis[3] = {1.0, x, x2};
        for(int i = 0; i < 3; i++)
        {
            matrix[i][3] += basis[i] * centers[row];
            for(int j = 0; j < 3; j++)
            {
                matrix[i][j] += basis[i] * basis[j];
            }
        }
    }
    for(int col = 0; col < 3; col++)
    {
        int pivot = col;
        for(int row = col + 1; row < 3; row++)
        {
            if(std::abs(matrix[row][col]) > std::abs(matrix[pivot][col]))
            {
                pivot = row;
            }
        }
        if(std::abs(matrix[pivot][col]) < 1e-9)
        {
            return centers[target_row];
        }
        for(int j = col; j < 4; j++)
        {
            std::swap(matrix[col][j], matrix[pivot][j]);
        }
        const double divisor = matrix[col][col];
        for(int j = col; j < 4; j++)
        {
            matrix[col][j] /= divisor;
        }
        for(int row = 0; row < 3; row++)
        {
            if(row == col)
            {
                continue;
            }
            const double factor = matrix[row][col];
            for(int j = col; j < 4; j++)
            {
                matrix[row][j] -= factor * matrix[col][j];
            }
        }
    }
    return matrix[0][3];
}

// 主道可以跨越内部黑纹；只在外边界和白块证据均可靠时替换原来的单白块选择。
struct RoadSelectionRow {
    int left = -1, right = -1, blocks = 0;
    bool observed = false;
};
static RoadSelectionRow g_road_selection[IMG_H];
static bool g_road_merge_confirmed[IMG_H] = {};

static void reset_road_selection()
{
    std::fill(g_road_selection,g_road_selection+IMG_H,RoadSelectionRow{});
    std::fill(g_road_merge_confirmed,g_road_merge_confirmed+IMG_H,false);
}

static bool find_road_anchor_block(int row, int &left, int &right)
{
    const auto &blocks = g_white_block_rows[row];
    int best = -1;
    for(int i = 0; i < blocks.count; ++i)
    {
        const int width = blocks.right[i]-blocks.left[i];
        if(blocks.left[i] <= 3 || blocks.right[i] >= IMG_W-4 ||
           blocks.left[i] > IMAGE_CENTER_X || blocks.right[i] < IMAGE_CENTER_X ||
           width < IMG_W*0.4) continue;
        if(best < 0 || width > blocks.right[best]-blocks.left[best]) best = i;
    }
    if(best < 0) return false;
    left = blocks.left[best]; right = blocks.right[best];
    return true;
}

struct RowHistory {
    int rows[IMG_H];
    int count = 0;

    void push_back(int row) { rows[count++] = row; }
};

static double predict_road_edge(const RowHistory &history, int row, int side)
{
    const int begin = std::max(0,history.count-6);
    double sx=0,sy=0,sxx=0,sxy=0;
    int count = 0;
    for(int i=begin;i<history.count;++i)
    {
        const int r=history.rows[i];
        const int c=side == 0 ? g_road_selection[r].left : g_road_selection[r].right;
        sx+=r; sy+=c; sxx+=r*r; sxy+=r*c; ++count;
    }
    const int latest=history.rows[history.count-1];
    const double last=side == 0 ? g_road_selection[latest].left : g_road_selection[latest].right;
    const double denominator=count*sxx-sx*sx;
    const double slope=denominator > 0 ? std::clamp((count*sxy-sx*sy)/denominator,-3.0,3.0) : 0;
    return last+slope*(row-latest);
}

static bool choose_road_bounds(int row, double predicted_left, double predicted_right)
{
    const auto &blocks=g_white_block_rows[row];
    const double width=predicted_right-predicted_left;
    if(width < 12) return false;
    const double window=std::clamp(width*0.08,5.0,10.0);
    double best=1e9;
    RoadSelectionRow proposal;
    for(int first=0;first<blocks.count;++first)
        for(int last=first;last<blocks.count;++last)
        {
            const int left=blocks.left[first],right=blocks.right[last];
            if(blocks.right[first]-left < 2 || right-blocks.left[last] < 2 ||
               std::abs(left-predicted_left) > window ||
               std::abs(right-predicted_right) > window ||
               std::abs(right-left-width) > std::max(8.0,width*0.12)) continue;
            const double score=std::abs(left-predicted_left)+std::abs(right-predicted_right)+
                               0.5*std::abs(right-left-width);
            if(score < best)
            { best=score; proposal={left,right,last-first+1,true}; }
        }
    if(best == 1e9) return false;
    g_road_selection[row]=proposal;
    return true;
}

static void prepare_road_selection()
{
    reset_road_selection();
    for(int row=0;row<IMG_H;++row)
        g_white_block_rows[row] = image_preprocess::ScanWhiteBlocks<MAX_WB_NUM, kCurveMinWhiteWidth>(
            IMG[row], binary_threshold);
    int anchor=-1;
    // 用连续六行平稳、较宽且未贴边的主道建立种子，底行被切开时可从上方开始。
    for(int start=0;start+5<=std::min(55,IMG_H-1) && anchor<0;++start)
    {
        bool valid=true;
        for(int row=start;row<start+6 && valid;++row)
        {
            int left,right;
            valid=find_road_anchor_block(row,left,right);
            if(!valid) break;
            g_road_selection[row]={left,right,1,true};
            if(row>start)
            {
                const auto &previous=g_road_selection[row-1];
                valid=std::abs(left-previous.left)<=3 && std::abs(right-previous.right)<=3 &&
                      std::abs((right-left)-(previous.right-previous.left))<=4;
            }
        }
        if(valid)
        {
            RowHistory history;
            for(int row=start;row<start+6;++row) history.push_back(row);
            for(int side=0;side<2 && valid;++side)
                for(int row=start;row<start+6;++row)
                {
                    const int col=side == 0 ? g_road_selection[row].left : g_road_selection[row].right;
                    valid=valid && std::abs(col-predict_road_edge(history,row,side))<=1.5;
                }
        }
        if(valid) anchor=start;
        else std::fill(g_road_selection,g_road_selection+IMG_H,RoadSelectionRow{});
    }
    if(anchor<0) return;
    for(int direction : {1,-1})
    {
        RowHistory history;
        if(direction>0)
            for(int row=anchor;row<anchor+6;++row) history.push_back(row);
        else
            for(int row=anchor+5;row>=anchor;--row) history.push_back(row);
        int missing=0;
        for(int row=direction>0 ? anchor+6 : anchor-1;row>=0 && row<IMG_H;row+=direction)
        {
            const double left=predict_road_edge(history,row,0);
            const double right=predict_road_edge(history,row,1);
            if(choose_road_bounds(row,left,right)) { history.push_back(row); missing=0; }
            else if(++missing>3) break;
        }
    }
}


// 两侧外白块须足够宽且有连续行支持；亮内部证据用于拒绝实心障碍等分裂。
static void confirm_road_merges()
{
    std::fill(g_road_merge_confirmed,g_road_merge_confirmed+IMG_H,false);
    bool candidate[IMG_H] = {};
    for(int row=0;row<IMG_H;++row)
    {
        const auto &bounds=g_road_selection[row];
        if(!bounds.observed || bounds.blocks<2 || bounds.left<=3 || bounds.right>=IMG_W-4) continue;
        int first_width=0,last_width=0;
        for(int block=0;block<g_white_block_rows[row].count;++block)
        {
            if(g_white_block_rows[row].left[block]==bounds.left)
                first_width=g_white_block_rows[row].right[block]-bounds.left+1;
            if(g_white_block_rows[row].right[block]==bounds.right)
                last_width=bounds.right-g_white_block_rows[row].left[block]+1;
        }
        const double minimum=std::max(6.0,0.15*(bounds.right-bounds.left));
        candidate[row]=first_width>=minimum && last_width>=minimum;
    }
    for(int start=0;start<IMG_H;)
    {
        if(!candidate[start]) { ++start; continue; }
        int end=start+1;
        while(end<IMG_H && candidate[end]) ++end;
        // 底部裁切可只剩一两行极窄残纹，但仍须由上方六行真实主道确认边界。
        bool bright_interior=false;
        bool tiny_bottom=start==0 && end-start<=2;
        // 只检查原寻线白块，不依赖完整靶环的局部阈值、识别标志或画圆结果。
        for(int row=start;row<end;++row)
        {
            const auto &bounds=g_road_selection[row];
            int first=-1,last=-1,white_pixels=0;
            for(int block=0;block<g_white_block_rows[row].count;++block)
            {
                const int left=g_white_block_rows[row].left[block];
                const int right=g_white_block_rows[row].right[block];
                if(left>=bounds.left && right<=bounds.right)
                {
                    if(first<0) first=block;
                    last=block;
                    white_pixels+=right-left+1;
                }
            }
            for(int block=first+1;block<last;++block)
                bright_interior=bright_interior ||
                    g_white_block_rows[row].right[block]-g_white_block_rows[row].left[block]+1 >=
                    std::max(3.0,0.08*(bounds.right-bounds.left));
            const int dark_pixels=bounds.right-bounds.left+1-white_pixels;
            tiny_bottom=tiny_bottom && dark_pixels<=std::max(3.0,0.04*(bounds.right-bounds.left));
        }
        if((end-start>=3 || start==0) && (bright_interior || tiny_bottom))
            for(int row=start;row<end;++row) g_road_merge_confirmed[row]=true;
        start=end;
    }
}

// 斑马线的外侧白条也可能很窄，不能套用靶环的两侧宽白块条件。
// 用主道趋势限定范围，再用多个等距黑条和连续行确认，避免合并实心障碍。
static void confirm_zebra_road_merges()
{
    struct StripeRow {
        int count = 0, reliable_count = 0;
        double centers[MAX_WB_NUM] = {};
        double widths[MAX_WB_NUM] = {};
        double period = 0, width = 0;
        bool strong = false;
    } stripes[IMG_H];
    // 独立记录条纹证据，不能将圆环白块修复或弱延伸行当成检测种子。
    bool zebra_rows[IMG_H] = {};
    for(int row = 0; row < IMG_H; ++row)
    {
        const auto &bounds = g_road_selection[row];
        if(!bounds.observed || bounds.blocks < 2 || bounds.left <= 0 || bounds.right >= IMG_W-1)
            continue;
        const auto &blocks = g_white_block_rows[row];
        auto &stripe = stripes[row];
        int previous = -1;
        for(int block = 0; block < blocks.count; ++block)
        {
            if(blocks.left[block] < bounds.left || blocks.right[block] > bounds.right) continue;
            if(previous >= 0)
            {
                const int left = blocks.right[previous]+1, right = blocks.left[block]-1;
                stripe.centers[stripe.count] = ((left+right)*0.5-bounds.left)/(bounds.right-bounds.left);
                stripe.widths[stripe.count++] = double(right-left+1)/(bounds.right-bounds.left);
            }
            previous = block;
        }
        const double pixel = 1.0/(bounds.right-bounds.left);
        double centers[MAX_WB_NUM] = {}, periods[MAX_WB_NUM] = {}, widths[MAX_WB_NUM] = {};
        // 单像素碎点不能建立条纹证据，但已确认条纹带的末端允许仅剩一像素残纹。
        for(int i = 0; i < stripe.count; ++i)
            if(stripe.widths[i] >= 1.5*pixel)
            {
                centers[stripe.reliable_count] = stripe.centers[i];
                widths[stripe.reliable_count++] = stripe.widths[i];
            }
        const int count = stripe.reliable_count;
        if(count < 4) continue;
        std::sort(widths,widths+count);
        for(int i = 1; i < count; ++i) periods[i-1] = centers[i]-centers[i-1];
        std::sort(periods,periods+count-1);
        stripe.period = periods[(count-1)/2];
        const double width = stripe.width = widths[count/2];
        int missing = 0;
        bool regular = true;
        for(int i = 0; i < count-1; ++i)
        {
            const int intervals = static_cast<int>(std::lround(periods[i]/stripe.period));
            regular = regular && intervals >= 1 && intervals <= 2 &&
                std::abs(periods[i]-intervals*stripe.period) <= 0.35*stripe.period;
            missing += intervals-1;
        }
        stripe.strong = widths[count-1] <= 2.0*width &&
            widths[0] >= 0.45*width && width >= 0.2*stripe.period && width <= 0.8*stripe.period &&
            regular && missing <= 1;
    }
    for(int start = 0; start < IMG_H;)
    {
        if(!stripes[start].strong) { ++start; continue; }
        int end = start+1;
        while(end < IMG_H && stripes[end].strong) ++end;
        // 底边只剩少量条纹时，仍要求一整行含至少五条等距黑条。
        if(end-start < 3 && !(start == 0 && stripes[start].reliable_count >= 5)) { start = end; continue; }
        for(int row = start; row < end; ++row)
        {
            g_road_merge_confirmed[row] = true;
            zebra_rows[row] = true;
        }
        for(int direction : {-1,1})
        {
            const int reference = direction < 0 ? start : end-1;
            const auto &seed = stripes[reference];
            // 条纹带的斜切边缘可以只剩一两条；只短距离延伸且必须对应已确认的条纹位置。
            for(int step = 1; step <= 6; ++step)
            {
                const int row = reference+direction*step;
                if(row < 0 || row >= IMG_H || stripes[row].count == 0) break;
                const auto &stripe = stripes[row];
                bool matches = true;
                for(int i = 0; i < stripe.count && matches; ++i)
                {
                    double nearest = 1;
                    for(int j = 0; j < seed.count; ++j)
                    {
                        const double delta = stripe.centers[i]-seed.centers[j];
                        nearest = std::min(nearest,std::abs(delta-std::round(delta/seed.period)*seed.period));
                    }
                    matches = nearest <= 0.3*seed.period && stripe.widths[i] <= 1.8*seed.width;
                }
                if(!matches) break;
                g_road_merge_confirmed[row] = true;
                zebra_rows[row] = true;
            }
        }
        start = end;
    }

    // 相邻强证据和受限延伸行组成候选带；多条独立候选时取画面最近的一条。
    // 先汇总证据再合并，避免倾斜条纹被分成几个强片段而截断远端。
    for(int start = 0; start < IMG_H;)
    {
        if(!zebra_rows[start]) { ++start; continue; }
        int end = start+1;
        while(end < IMG_H && zebra_rows[end]) ++end;
        int left = IMG_W, right = -1, count = 0;
        for(int row = start; row < end; ++row)
        {
            count = std::max(count,stripes[row].reliable_count);
            const auto &bounds = g_road_selection[row];
            const auto &blocks = g_white_block_rows[row];
            int previous = -1;
            for(int block = 0; block < blocks.count; ++block)
            {
                if(blocks.left[block] < bounds.left || blocks.right[block] > bounds.right) continue;
                if(previous >= 0)
                {
                    left = std::min(left,blocks.right[previous]+1);
                    right = std::max(right,blocks.left[block]-1);
                }
                previous = block;
            }
        }
        if(left <= right)
        {
            g_zebra_observation.detected = true;
            g_zebra_observation.near_row = static_cast<int16_t>(start);
            g_zebra_observation.far_row = static_cast<int16_t>(end-1);
            g_zebra_observation.left_col = static_cast<int16_t>(left);
            g_zebra_observation.right_col = static_cast<int16_t>(right);
            g_zebra_observation.stripe_count = static_cast<uint8_t>(count);
            break;
        }
        start = end;
    }
}

static bool select_confirmed_road_bounds(int row, int &left, int &right)
{
    const auto &bounds=g_road_selection[row];
    if(!bounds.observed || bounds.blocks<2 || !g_road_merge_confirmed[row]) return false;
    left=bounds.left; right=bounds.right;
    return true;
}

// 十字初探沿用最近白块分支；普通寻线优先使用可靠的主道外边界。
// 分叉保留向前数行的证据，避免一遇到多白块就固定取最左块。
// 只在已有多候选时调用；靶环/斑马线确认过的外边界仍优先。
static double branch_score(int row, int left, int right, double expected, double slope, int old_width)
{
    double score = std::abs((left + right) * 0.5 - expected) +
        0.15 * std::abs(right - left - old_width);
    for(int step = 1; step <= 6 && row + step < IMG_H; ++step)
    {
        const auto &blocks = g_white_block_rows[row + step];
        int chosen = -1;
        double best = 1e9;
        for(int i = 0; i < blocks.count; ++i)
        {
            if(blocks.right[i] - blocks.left[i] < 3 ||
               MIN(right, blocks.right[i]) < MAX(left, blocks.left[i])) continue;
            const double error = std::abs((blocks.left[i] + blocks.right[i]) * 0.5 -
                                          (expected + slope * step));
            if(error < best) { best = error; chosen = i; }
        }
        if(chosen < 0) return score + 12.0 * (7 - step);
        score += 0.3 * best;
        left = blocks.left[chosen]; right = blocks.right[chosen];
    }
    return score;
}

static void find_edges(bool closest_block)
{
    /*
    运行到 Search() 时，新一帧图像已经被拷贝到 img 中。
    我们使用联通白块法逐行向上搜索。
    */
    int line = 0;   // 当前搜索行

    // 逐行向上搜索
    for(line = 0; line < IMG_H; line++)
    {
        // 与主道确认使用同一次逐行扫描，阈值和白块端点定义保持不变。
        const auto &white_blocks = g_white_block_rows[line];
        const int white_block_num = white_blocks.count;
        const int *wb_start = white_blocks.left;
        const int *wb_end = white_blocks.right;
        int road_left, road_right;
        if(!closest_block && select_confirmed_road_bounds(line,road_left,road_right))
        {
            edge_l[edge_num_l++]={static_cast<int16_t>(line),static_cast<int16_t>(road_left)};
            edge_r[edge_num_r++]={static_cast<int16_t>(line),static_cast<int16_t>(road_right)};
            continue;
        }

        // 单独处理第一行，这一行选择的白块是后续找联通白块的基础
        if(line == 0)
        {
            int base_block = 0; // 第一行白块下标
            if(white_block_num == 0)
            {
                // 如果第一行没有白块，则可以判定为出界
                return;
            }
            // 找最长的白块作为第一行白块
            int wb_width = wb_end[0] - wb_start[0]; // 最长白块宽度
            for(int i = 1; i < white_block_num; i++)
            {
                int temp = wb_end[i] - wb_start[i]; // 当前白块宽度
                if(temp > wb_width)
                {
                    wb_width = temp;
                    base_block = i;
                }
            }

            // 给第一行白块赋值
            edge_l[0].x = line;
            edge_l[0].y = wb_start[base_block];
            edge_num_l = 1;

            edge_r[0].x = line;
            edge_r[0].y = wb_end[base_block];
            edge_num_r = 1;
        }
        else
        {
            // 如果这一行没有白块，可能已经到头了，结束搜线
            if(white_block_num == 0)
            {
                break;
            }

            /*
            选择这一行白块的方法：由于图像白色区域是联通的，所以选择与上一行已选白块（边沿之间的部分）重叠覆盖的白块
            */

            int cover_length = 0; // 覆盖部分长度
            int cover_num = 0; // 覆盖白块段数
            static int cover_wb[MAX_WB_NUM] = {}; // 覆盖白块下标数组
            // 遍历当前行的白块，统计与上一行有覆盖的
            for(int i = 0; i < white_block_num; i++)
            {
                // 计算这一段白块的覆盖长度
                cover_length = MIN(wb_end[i], edge_r[edge_num_r - 1].y) - MAX(wb_start[i], edge_l[edge_num_l - 1].y) + 1;
                // 如果存在覆盖，则保存这段白块的下标
                if(cover_length > 0)
                {
                    cover_wb[cover_num] = i;
                    cover_num++;
                }
            }
            // 情况一：只有一个重叠白块，那这一行的边沿就用它
            if(cover_num == 1)
            {
                edge_l[edge_num_l].x = line;
                edge_l[edge_num_l].y = wb_start[cover_wb[0]];
                edge_num_l++;
                edge_r[edge_num_r].x = line;
                edge_r[edge_num_r].y = wb_end[cover_wb[0]];
                edge_num_r++;
            }
            // 情况二：没有重叠白块，说明已经找到头了，结束搜线
            else if(cover_num == 0)
            {
                break;
            }
            // 情况三：有多段重叠白块，需要取舍
            else
            {
                int selected = cover_wb[0];
                // 保留既有十字检测所依赖的预扫描；普通寻线回退时按方向和远端支持选支。
                {
                    const int last = edge_num_l - 1;
                    const double previous_center = (edge_l[last].y + edge_r[last].y) * 0.5;
                    const int first = MAX(0, last - 5);
                    const double slope = last > first ? std::clamp((previous_center -
                        (edge_l[first].y + edge_r[first].y) * 0.5) / (last - first), -3.0, 3.0) : 0;
                    double best_distance = 1e9;
                    for(int i = 0; i < cover_num; i++)
                    {
                        const int block = cover_wb[i];
                        const double distance = closest_block ?
                            std::abs((wb_start[block]+wb_end[block])/2-static_cast<int>(previous_center)) :
                            branch_score(line, wb_start[block], wb_end[block], previous_center+slope,
                                         slope, edge_r[last].y-edge_l[last].y);
                        if(distance < best_distance)
                        {
                            best_distance = distance;
                            selected = block;
                        }
                    }
                }
                edge_l[edge_num_l].x = line;
                edge_l[edge_num_l].y = wb_start[selected];
                edge_num_l++;
                edge_r[edge_num_r].x = line;
                edge_r[edge_num_r].y = wb_end[selected];
                edge_num_r++;
            }
        }
    }
}

struct CurvePoint
{
    double col;
    double row;
};

struct CurvePath
{
    CurvePoint points[320];
    int count = 0;
    int straight_count = 0;
};

enum class CurveMode { None, Near, Far };

static CurvePath g_previous_curve_path;
static CurveMode g_previous_curve_mode = CurveMode::None;
static bool g_curve_frame_initialized = false;
static int g_curve_missing_frames = 0;
static double g_previous_curve_base = IMAGE_CENTER_X;

static void reset_curve_tracking(void)
{
    g_previous_curve_path.count = 0;
    g_previous_curve_mode = CurveMode::None;
    g_curve_frame_initialized = false;
    g_curve_missing_frames = 0;
    g_curve_control_rows = 0;
    g_curve_correction_initialized = false;
    std::fill(g_previous_curve_correction, g_previous_curve_correction + TURN_HEIGHT + 1, 0.0);
    g_straight_corridor_hold = 0;
    g_last_corridor_c0 = IMAGE_CENTER_X;
    g_last_corridor_k = 0.0;
}

static double curve_center(const ImagePoint *left, const ImagePoint *right, int row)
{
    return (left[row].y + right[row].y) / 2.0;
}

static bool curve_is_white(int row, int col, bool mirrored)
{
    return IS_WHITE(row, mirrored ? IMG_W - 1 - col : col);
}

// 普通赛道的弯道边线追踪：确认的分裂行取主道外边界，其余行保持中心与宽度连续。
// 十字识别仍使用原有 find_edges()，不经过此函数。
static int track_curve_edges(ImagePoint *left, ImagePoint *right)
{
    int count = 0;
    for(int row = 0; row < IMG_H; row++)
    {
        // 弯道保留过滤短白块的行为，与普通寻线共用扫描和主道选取规则。
        const auto white_blocks = image_preprocess::FilterWhiteBlocks(g_white_block_rows[row]);
        const int *starts = white_blocks.left;
        const int *ends = white_blocks.right;
        const int blocks = white_blocks.count;
        if(blocks == 0)
        {
            break;
        }

        int road_left, road_right;
        if(select_confirmed_road_bounds(row,road_left,road_right))
        {
            left[count]={static_cast<int16_t>(row),static_cast<int16_t>(road_left)};
            right[count]={static_cast<int16_t>(row),static_cast<int16_t>(road_right)};
            ++count;
            continue;
        }

        int selected = -1;
        if(row == 0)
        {
            selected = 0;
            for(int i = 1; i < blocks; i++)
            {
                if(ends[i] - starts[i] > ends[selected] - starts[selected])
                {
                    selected = i;
                }
            }
        }
        else
        {
            const double previous_center = curve_center(left, right, count - 1);
            double predicted_center = previous_center;
            if(count >= 4)
            {
                predicted_center += (previous_center - curve_center(left, right, count - 4)) / 3.0;
            }
            const int previous_width = right[count - 1].y - left[count - 1].y;
            double best_score = 1e9;
            for(int i = 0; i < blocks; i++)
            {
                if(MIN(ends[i], right[count - 1].y) < MAX(starts[i], left[count - 1].y))
                {
                    continue;
                }
                const double score = branch_score(row,starts[i],ends[i],predicted_center,
                                                   predicted_center-previous_center,previous_width);
                if(score < best_score)
                {
                    best_score = score;
                    selected = i;
                }
            }
            if(selected < 0)
            {
                break;
            }
        }
        left[count] = {static_cast<int16_t>(row), static_cast<int16_t>(starts[selected])};
        right[count] = {static_cast<int16_t>(row), static_cast<int16_t>(ends[selected])};
        count++;
    }
    return count;
}

static void append_bezier(CurvePath &path, CurvePoint start, CurvePoint end,
                          CurvePoint tangent_start, CurvePoint tangent_end,
                          double strength_start, double strength_end, int samples, bool omit_first)
{
    const double length_start = std::hypot(tangent_start.col, tangent_start.row);
    const double length_end = std::hypot(tangent_end.col, tangent_end.row);
    if(length_start < 1e-6 || length_end < 1e-6)
    {
        return;
    }
    const CurvePoint control_start = {start.col + strength_start * tangent_start.col / length_start,
                                      start.row + strength_start * tangent_start.row / length_start};
    const CurvePoint control_end = {end.col - strength_end * tangent_end.col / length_end,
                                    end.row - strength_end * tangent_end.row / length_end};
    for(int i = omit_first ? 1 : 0; i < samples && path.count < 320; i++)
    {
        const double t = static_cast<double>(i) / (samples - 1);
        const double q = 1.0 - t;
        const double a = q * q * q;
        const double b = 3.0 * q * q * t;
        const double c = 3.0 * q * t * t;
        const double d = t * t * t;
        path.points[path.count++] = {a * start.col + b * control_start.col + c * control_end.col + d * end.col,
                                     a * start.row + b * control_start.row + c * control_end.row + d * end.row};
    }
}

static bool curve_path_is_valid(const CurvePath &path, bool check_spacing, bool mirrored, bool strict = false)
{
    int in_bounds = 0;
    int inside = 0;
    for(int i = 0; i < path.count; i++)
    {
        const int col = static_cast<int>(std::lround(path.points[i].col));
        const int row = static_cast<int>(std::lround(path.points[i].row));
        if(col >= 0 && col < IMG_W && row >= 0 && row < IMG_H)
        {
            in_bounds++;
            if(curve_is_white(row, col, mirrored))
            {
                inside++;
            }
            else if(strict) return false;
        }
        if(check_spacing && i > 0 &&
           std::hypot(path.points[i].col - path.points[i - 1].col,
                      path.points[i].row - path.points[i - 1].row) > 5.0)
        {
            return false;
        }
        if(strict && i > 0)
        {
            // 检查线段内的亚像素位置，防止重新采样、取整后落入内侧黑区。
            const int samples = 2 * static_cast<int>(std::ceil(std::hypot(
                path.points[i].col-path.points[i-1].col,path.points[i].row-path.points[i-1].row)));
            for(int j=1;j<samples;j++)
            {
                const double t=double(j)/samples;
                const int r=static_cast<int>(std::lround((1-t)*path.points[i-1].row+t*path.points[i].row));
                const int c=static_cast<int>(std::lround((1-t)*path.points[i-1].col+t*path.points[i].col));
                if(r<0 || r>=IMG_H || c<0 || c>=IMG_W || !curve_is_white(r,c,mirrored)) return false;
            }
        }
    }
    return path.count > 0 && in_bounds >= 0.95 * path.count && inside >= 0.98 * in_bounds;
}

static int scan_upper_band(CurvePoint *band, int min_row, bool mirrored, int max_width=24)
{
    int count = 0;
    for(int col = 0; col < IMG_W; col++)
    {
        int best_begin = -1;
        int best_end = -1;
        for(int row = 0; row < IMG_H; )
        {
            if(!curve_is_white(row, col, mirrored))
            {
                row++;
                continue;
            }
            const int begin = row;
            do { row++; } while(row < IMG_H && curve_is_white(row, col, mirrored));
            const int end = row - 1;
            const int width = end - begin + 1;
            if(begin >= min_row && width >= 6 && width <= max_width && end < 95 &&
               width > best_end - best_begin + 1)
            {
                best_begin = begin;
                best_end = end;
            }
        }
        if(best_begin >= 0)
        {
            band[count++] = {static_cast<double>(col), (best_begin + best_end) / 2.0};
        }
    }
    return count;
}

// 出口两条边均可见时，用图像侧边白带的中点及邻近列的走向约束末端。
// 只有一侧可见时保留原来的行高估计，但仍把末端准确放到画面边缘。
static CurvePoint near_curve_exit(int last, bool mirrored, CurvePoint &tangent)
{
    CurvePoint result = {IMG_W - 1.0, last - std::max(9.0, 0.27 * last)};
    tangent = {1.0, 0.18};
    double rows[12] = {}; int samples = 0;
    for(int col = IMG_W - 12; col < IMG_W; col++)
    {
        double best_error = 18.0; double best_row = -1;
        for(int row = 0; row < IMG_H; )
        {
            if(!curve_is_white(row, col, mirrored)) { row++; continue; }
            const int begin = row;
            do { row++; } while(row < IMG_H && curve_is_white(row,col,mirrored));
            const int end = row - 1;
            const double center = (begin + end) / 2.0;
            if(begin > 3 && end < IMG_H - 2 && end - begin >= 5 && end - begin <= 50 &&
               std::abs(center - result.row) < best_error)
            { best_error = std::abs(center-result.row); best_row = center; }
        }
        rows[col - (IMG_W - 12)] = best_row;
        samples += best_row >= 0;
    }
    if(samples >= 9 && rows[11] >= 0)
    {
        double sx=0, sy=0, sxx=0, sxy=0;
        for(int i=0;i<12;i++) if(rows[i]>=0)
        { sx+=i; sy+=rows[i]; sxx+=i*i; sxy+=i*rows[i]; }
        const double slope = (samples*sxy-sx*sy)/(samples*sxx-sx*sx);
        const double intercept = (sy-slope*sx)/samples;
        double residual=0;
        for(int i=0;i<12;i++) if(rows[i]>=0)
            residual = MAX(residual,std::abs(rows[i]-slope*i-intercept));
        if(residual <= 2.0 && std::abs(slope) <= 0.6)
        { result.row = slope*11+intercept; tangent.row = slope; }
    }
    return result;
}

static CurveMode reconstruct_curve(const ImagePoint *left, const ImagePoint *right,
                                   int count, CurvePath &path, bool mirrored, int cross_exit_row = -1)
{
    if(count < 15)
    {
        return CurveMode::None;
    }
    int clipped = 0;
    int first_clip = -1;
    int downward_jumps = 0;
    for(int row = 0; row < count; row++)
    {
        if(row >= cross_exit_row && right[row].y >= IMG_W - 2)
        {
            clipped++;
            if(first_clip < 0) first_clip = row;
        }
        if(row > 0 && left[row].y - left[row - 1].y < -3)
        {
            downward_jumps++;
        }
    }
    const double clip_fraction = static_cast<double>(clipped) / count;
    const int outer_shift = count > 35 ? left[35].y - left[0].y : 0;
    const bool usual_near = count >= 55 && count <= 82 && clip_fraction >= 0.15 &&
        outer_shift > 20 && downward_jumps <= 2;
    // 较浅的弯道可能跟踪到更多行。只在裁边持续、外侧边界连续时放宽行数。
    const bool long_clipped_near = count >= 83 && count <= 92 && first_clip >= 0 &&
        first_clip <= 5 && clip_fraction >= 0.45 && outer_shift > 18 && downward_jumps <= 2;
    bool short_upper_gap = false;
    if(count >= 83 && count <= 90 && first_clip >= 40 && first_clip <= 65 &&
       clip_fraction >= 0.30 && outer_shift > 20 && downward_jumps <= 2)
    {
        double low_min = IMG_W;
        double low_max = 0.0;
        for(int row = 0; row < 50; row++)
        {
            const double center = curve_center(left, right, row);
            low_min = MIN(low_min, center);
            low_max = MAX(low_max, center);
        }
        short_upper_gap = low_max - low_min > 10.0;
    }

    if(cross_exit_row < 0 && (usual_near || long_clipped_near || short_upper_gap))
    {
        const int last = count - 1;
        const CurvePoint start = {curve_center(left, right, 0), 0.0};
        CurvePoint end_tangent;
        const CurvePoint end = near_curve_exit(last, mirrored, end_tangent);
        const double start_slope = (curve_center(left, right, 12) - start.col) / 12.0;
        append_bezier(path, start, end, {start_slope, 1.0}, end_tangent,
                      26.0, 27.0, 100, false);
        const double blend = std::sqrt(clip_fraction);
        for(int i = 0; i < path.count; i++)
        {
            const double row = std::clamp(path.points[i].row, 0.0, static_cast<double>(last));
            const int lower = static_cast<int>(row);
            const int upper = MIN(last, lower + 1);
            const double position = row - lower;
            const double baseline = (1.0 - position) * curve_center(left, right, lower) +
                position * curve_center(left, right, upper);
            // 前半段沿用已认可的混合形状；末端逐渐由真实出口约束接管，避免被裁边中点拉回。
            const double t = double(i) / (path.count - 1);
            const double tail = std::clamp((t - 0.55) / 0.45, 0.0, 1.0);
            const double weight = blend + (1.0 - blend) * tail * tail * (3.0 - 2.0 * tail);
            path.points[i].col = (1.0 - weight) * baseline + weight * path.points[i].col;
        }
        if(curve_path_is_valid(path, false, mirrored))
        {
            return CurveMode::Near;
        }
        path.count = 0;
    }

    if(first_clip < 48 || first_clip > (cross_exit_row >= 0 ? IMG_H - 6 : 86) ||
       count < first_clip + 5)
    {
        return CurveMode::None;
    }
    double min_center = IMG_W;
    double max_center = 0;
    for(int row = 0; row < MIN(50, count); row++)
    {
        const double center = curve_center(left, right, row);
        min_center = MIN(min_center, center);
        max_center = MAX(max_center, center);
    }
    // 十字直线延长后的中线允许整体倾斜；普通远弯仍保留原有判定。
    if(cross_exit_row < 0 && max_center - min_center > 6.0)
    {
        return CurveMode::None;
    }
    for(int row = 1; row < first_clip + 5; row++)
    {
        const int change = left[row].y - left[row - 1].y;
        if(change < -3 || std::abs(change) > 25)
        {
            return CurveMode::None;
        }
    }

    const int start_row = first_clip - 8;
    CurvePoint all_band[IMG_W] = {};
    const int band_count = scan_upper_band(all_band, start_row + 3, mirrored);
    CurvePoint band[IMG_W] = {};
    int selected = 0;
    for(int i = 0; i < band_count; i++)
    {
        if(all_band[i].col >= curve_center(left, right, start_row) + 13 &&
           all_band[i].col < IMG_W - 1)
        {
            if(selected > 0 && all_band[i].col - band[selected - 1].col > 2)
            {
                return CurveMode::None;
            }
            band[selected++] = all_band[i];
        }
    }
    if(selected < 15)
    {
        return CurveMode::None;
    }
    for(int row = 0; row <= start_row; row++)
    {
        path.points[path.count++] = {curve_center(left, right, row), static_cast<double>(row)};
    }
    path.straight_count = path.count;
    const CurvePoint start = path.points[path.count - 1];
    const CurvePoint end = band[0];
    const CurvePoint previous = path.points[MAX(0, path.count - 8)];
    const CurvePoint next = band[MIN(7, selected - 1)];
    append_bezier(path, start, end,
                  {start.col - previous.col, start.row - previous.row},
                  {next.col - end.col, next.row - end.row},
                  13.0, 13.0, 60, true);
    for(int i = 1; i < selected && path.count < 320; i++)
    {
        path.points[path.count++] = band[i];
    }
    if(curve_path_is_valid(path, true, mirrored))
    {
        return CurveMode::Far;
    }
    path.count = 0;
    return CurveMode::None;
}

// A row scan can jump across the inside of a bend when its two visible arms
// join. Connect the reliable approach to the independently observed upper band.
// This is image geometry only; no physical lane width is assumed.
static CurveMode reconstruct_joined_bend(const ImagePoint *left, const ImagePoint *right,
                                        int count, CurvePath &path, bool mirrored)
{
    // A continuing forward lane at the top can be a cross exit. This fallback
    // is only for a bend whose row scan actually ends below the image top.
    if(count < 45 || count > IMG_H-8) return CurveMode::None;
    int corner=-1;
    for(int row=35;row<count;++row)
        if(curve_center(left,right,row)-curve_center(left,right,row-1)>12 &&
           right[row].y-right[row-1].y>20 && left[row].y-left[row-1].y<8)
        { corner=row; break; }
    if(corner<0) return CurveMode::None;
    const int start_row=corner-12;
    if(curve_center(left,right,start_row)-curve_center(left,right,0)<5)
        return CurveMode::None;
    // A bend must have a long, gradual approach. A cross opening jumps on the
    // outside as well, and must be handled by the cross exit matcher instead.
    for(int row=1;row<=start_row;++row)
        if(std::abs(curve_center(left,right,row)-curve_center(left,right,row-1))>3)
            return CurveMode::None;
    CurvePoint band_all[IMG_W]={},band[IMG_W]={};
    const int total=scan_upper_band(band_all,start_row-8,mirrored,36);
    int n=0;
    for(int i=0;i<total;++i)
        if(band_all[i].col>=curve_center(left,right,start_row)+20)
        {
            if(n && (band_all[i].col-band[n-1].col>2 ||
                     std::abs(band_all[i].row-band[n-1].row)>2)) return CurveMode::None;
            band[n++]=band_all[i];
        }
    if(n<25 || band[n-1].col<IMG_W-8 || band[0].row<start_row+3)
        return CurveMode::None;
    path=CurvePath{};
    for(int row=0;row<=start_row;++row)
        path.points[path.count++]={curve_center(left,right,row),double(row)};
    path.straight_count=path.count;
    const auto start=path.points[path.count-1],previous=path.points[path.count-9];
    const auto end=band[0],next=band[8];
    append_bezier(path,start,end,{start.col-previous.col,start.row-previous.row},
                  {next.col-end.col,next.row-end.row},16,12,50,true);
    for(int i=1;i<n && path.count<320;++i) path.points[path.count++]=band[i];
    if(curve_path_is_valid(path,true,mirrored,true)) return CurveMode::Near;
    path=CurvePath{};
    return CurveMode::None;
}

static double curve_col_at_row(const CurvePath &path, int row)
{
    for(int i = 1; i < path.count; i++)
    {
        if(path.points[i].row >= row)
        {
            const double lower = path.points[i - 1].row;
            const double upper = path.points[i].row;
            const double t = upper > lower ? (row - lower) / (upper - lower) : 1.0;
            return (1.0 - t) * path.points[i - 1].col + t * path.points[i].col;
        }
    }
    return path.points[path.count - 1].col;
}

static int resample_curve_path(const CurvePath &path, int fixed_rows = 0, ImagePoint *samples = mid_points)
{
    double distance[320] = {};
    for(int i = 1; i < path.count; i++)
    {
        distance[i] = distance[i - 1] + std::hypot(path.points[i].col - path.points[i - 1].col,
                                                   path.points[i].row - path.points[i - 1].row);
    }
    const int count = MIN(path.count, MAX_MID_POINT_NUM);
    if(samples == mid_points) mid_point_num = count;
    fixed_rows = MIN(fixed_rows, count);
    for(int row = 0; row < fixed_rows; row++)
    {
        samples[row].x = row;
        samples[row].y = (edge_l[row].y + edge_r[row].y) / 2;
    }
    int segment = 1;
    for(int i = fixed_rows; i < count; i++)
    {
        const double base = fixed_rows > 0 ? distance[fixed_rows - 1] : 0.0;
        const double target = fixed_rows > 0 ? base + (distance[path.count - 1] - base) *
            (i - fixed_rows + 1) / (count - fixed_rows) :
            (count > 1 ? distance[path.count - 1] * i / (count - 1) : 0);
        while(segment + 1 < path.count && distance[segment] < target)
        {
            segment++;
        }
        const int previous = MAX(0, segment - 1);
        const double length = distance[segment] - distance[previous];
        const double t = length > 0 ? std::clamp((target - distance[previous]) / length, 0.0, 1.0) : 0.0;
        samples[i].x = static_cast<int16_t>(std::lround((1.0 - t) * path.points[previous].row +
                                                          t * path.points[segment].row));
        samples[i].y = static_cast<int16_t>(std::lround((1.0 - t) * path.points[previous].col +
                                                          t * path.points[segment].col));
    }
    return count;
}

static bool curve_samples_are_white(const CurvePath &path)
{
    ImagePoint samples[MAX_MID_POINT_NUM] = {};
    const int count = resample_curve_path(path,0,samples);
    for(int i=0;i<count;i++)
    {
        const int row=samples[i].x, col=samples[i].y;
        if(row<0 || row>=IMG_H || col<0 || col>=IMG_W || !IS_WHITE(row,col)) return false;
    }
    return count>0;
}

static CurvePoint curve_point_at_distance(const CurvePath &path, const double *distance, double target)
{
    int i = 1;
    while(i + 1 < path.count && distance[i] < target) i++;
    const double length = distance[i] - distance[i - 1];
    const double t = length > 0 ? std::clamp((target-distance[i-1])/length,0.0,1.0) : 0.0;
    return {(1-t)*path.points[i-1].col+t*path.points[i].col,
            (1-t)*path.points[i-1].row+t*path.points[i].row};
}

// 只在连续场景内稳定曲线，末端在本帧白带范围内缓动；十字、换图和初始化时清空历史。
static void stabilize_curve_path(CurveMode &mode, CurvePath &path,
                                 const ImagePoint *left, const ImagePoint *right, int count,
                                 int changed)
{
    const double base = count > 0 ? curve_center(left,right,0) : IMAGE_CENTER_X;
    const bool same_scene = g_curve_frame_initialized && changed < 0.22 * IMG_H * IMG_W && count >= 15 &&
        std::abs(base-g_previous_curve_base) < 10;
    const bool continuous = same_scene && g_previous_curve_path.count >= 2;
    g_curve_frame_initialized = true;
    g_previous_curve_base = base;
    if(!continuous)
    {
        g_previous_curve_mode = CurveMode::None;
        g_previous_curve_path.count = 0;
        g_curve_missing_frames = 0;
    }
    if(!same_scene) g_curve_correction_initialized = false;
    bool held_path = false;
    if(mode == CurveMode::None && continuous && g_previous_curve_mode == CurveMode::Near &&
       g_curve_missing_frames < 2 && count >= 55)
    {
        const bool mirrored = g_previous_curve_path.points[g_previous_curve_path.count-1].col < IMG_W/2;
        int clips = 0, reversals = 0;
        const int shift = mirrored ? right[0].y-right[35].y : left[35].y-left[0].y;
        for(int row=0;row<count;row++)
        {
            clips += mirrored ? left[row].y <= 1 : right[row].y >= IMG_W-2;
            if(row>0) reversals += mirrored ? right[row].y-right[row-1].y > 3 : left[row].y-left[row-1].y < -3;
        }
        if(shift > 18 && clips >= 0.25*count && reversals <= 2)
        {
            CurvePath held = g_previous_curve_path;
            const double delta = curve_center(left,right,0)-held.points[0].col;
            for(int i=0;i<held.count;i++)
                held.points[i].col += delta*(1.0-double(i)/(held.count-1));
            const double confidence = g_curve_missing_frames == 0 ? 0.65 : 0.35;
            for(int i=1;i+1<held.count;i++)
            {
                const double row=std::clamp(held.points[i].row,0.0,double(count-1));
                const int low=static_cast<int>(row), high=MIN(count-1,low+1);
                const double center=(1-row+low)*curve_center(left,right,low)+(row-low)*curve_center(left,right,high);
                const double taper=std::sin(3.141592653589793*double(i)/(held.count-1));
                held.points[i].col+=(1-confidence)*taper*(center-held.points[i].col);
            }
            if(curve_path_is_valid(held,true,false,true) && curve_samples_are_white(held))
            { path=held; mode=CurveMode::Near; g_curve_missing_frames++; held_path=true; }
        }
    }
    else if(mode != CurveMode::None) g_curve_missing_frames = 0;

    if(mode != CurveMode::None && !held_path && continuous && mode == g_previous_curve_mode &&
       (path.points[path.count-1].col-path.points[0].col)*
       (g_previous_curve_path.points[g_previous_curve_path.count-1].col-g_previous_curve_path.points[0].col) > 0)
    {
        double old_distance[320] = {}, distance[320] = {};
        for(int i=1;i<g_previous_curve_path.count;i++)
            old_distance[i]=old_distance[i-1]+std::hypot(g_previous_curve_path.points[i].col-g_previous_curve_path.points[i-1].col,
                g_previous_curve_path.points[i].row-g_previous_curve_path.points[i-1].row);
        for(int i=1;i<path.count;i++)
            distance[i]=distance[i-1]+std::hypot(path.points[i].col-path.points[i-1].col,path.points[i].row-path.points[i-1].row);
        const CurvePoint start_delta={path.points[0].col-g_previous_curve_path.points[0].col,
                                     path.points[0].row-g_previous_curve_path.points[0].row};
        CurvePath stable=path;
        if(mode == CurveMode::Near)
        {
            const CurvePoint last = path.points[path.count-1];
            const double end_change = std::clamp(0.45*(g_previous_curve_path.points[g_previous_curve_path.count-1].row-last.row),-3.0,3.0);
            const int end_row = static_cast<int>(std::lround(last.row+end_change));
            const int end_col = static_cast<int>(std::lround(last.col));
            if(end_row >= 2 && end_row < IMG_H-2 && IS_WHITE(end_row,end_col) &&
               IS_WHITE(end_row-2,end_col) && IS_WHITE(end_row+2,end_col))
                for(int i=1;i<path.count;i++) stable.points[i].row+=end_change*distance[i]/distance[path.count-1];
        }
        for(int i=1;i+1<path.count;i++)
        {
            const double t=distance[i]/distance[path.count-1];
            CurvePoint previous=curve_point_at_distance(g_previous_curve_path,old_distance,
                t*old_distance[g_previous_curve_path.count-1]);
            previous.col+=(1-t)*start_delta.col;
            previous.row+=(1-t)*start_delta.row;
            const double taper=std::sin(3.141592653589793*t);
            stable.points[i].col+=taper*std::clamp(0.65*(previous.col-path.points[i].col),-6.0,6.0);
            stable.points[i].row+=taper*std::clamp(0.65*(previous.row-path.points[i].row),-6.0,6.0);
        }
        for(double factor=1.0;factor>=0.125;factor*=0.5)
        {
            CurvePath candidate=path;
            for(int i=0;i<path.count;i++)
            {
                candidate.points[i].col+=factor*(stable.points[i].col-path.points[i].col);
                candidate.points[i].row+=factor*(stable.points[i].row-path.points[i].row);
            }
            if(curve_path_is_valid(candidate,true,false) && curve_samples_are_white(candidate))
            { path=candidate; break; }
        }
    }
    g_previous_curve_mode=mode;
    g_previous_curve_path=path;
    if(mode==CurveMode::None) { g_previous_curve_path.count=0; g_curve_missing_frames=0; }
}

// 按行限制新增的曲线修正，避免场景切换时控制中心瞬间跃迁。
static void apply_curve_correction(CurveMode mode, const CurvePath &path)
{
    const int rows = MIN(edge_num_l, TURN_HEIGHT + 1);
    if(rows == 0)
    {
        return;
    }
    double raw_correction[TURNING_CALC_HEIGHT + 1] = {};
    double applied_correction[TURNING_CALC_HEIGHT + 1] = {};
    if(mode == CurveMode::Near)
    {
        // 末端位于小数行时，绘制点会四舍五入到上一行；该行仍应使用曲线修正。
        const int last_curve_row = static_cast<int>(std::ceil(path.points[path.count - 1].row));
        for(int row = 0; row < rows && row <= last_curve_row; row++)
        {
            raw_correction[row] = curve_col_at_row(path, row) - curve_center(edge_l, edge_r, row);
        }
    }
    bool any_correction = false;
    for(int row = 0; row <= TURN_HEIGHT; row++)
    {
        if(!g_curve_correction_initialized)
        {
            applied_correction[row] = raw_correction[row];
        }
        else
        {
            applied_correction[row] = g_previous_curve_correction[row] +
                std::clamp(raw_correction[row] - g_previous_curve_correction[row], -4.0, 4.0);
        }
        g_previous_curve_correction[row] = applied_correction[row];
        any_correction = any_correction || std::abs(applied_correction[row]) > 0.01;
        if(row < rows)
        {
            g_curve_control_col[row] = std::clamp(curve_center(edge_l, edge_r, row) +
                                                  applied_correction[row], 0.0, IMG_W - 1.0);
        }
    }
    g_curve_correction_initialized = true;
    g_curve_control_rows = (mode != CurveMode::None || any_correction) ? rows : 0;
}

namespace obstacle {
// Ratios refer to the observed road width in the same image row.
// Replace the trial footprint (including tracking margin) after measuring the car.
constexpr double footprint = 0.50;
constexpr int release_frames = 6;
struct Observation {
    int side = 0, near_row = 0, far_row = 0;
    double free_fraction = 1.0;
    double left = 0, right = 0, left_slope = 0, right_slope = 0;
};
struct Track {
    Observation last;
    int confirmations = 0, misses = 0;
};
static Track track;

static int block_at(int row, int col)
{
    const auto &blocks = g_white_block_rows[row];
    for(int i = 0; i < blocks.count; ++i)
        if(blocks.left[i] <= col && col <= blocks.right[i]) return i;
    return -1;
}

// Start on an intact stretch beyond the brick. Project both road edges back
// toward the camera; a localized dark bite must leave the opposite edge intact.
static Observation observe()
{
    for(int cap = 5; cap + 6 < std::min({edge_num_l,edge_num_r,80}); ++cap)
    {
        const int center = (edge_l[cap].y + edge_r[cap].y) / 2;
        const auto &base = g_white_block_rows[cap];
        const int i = block_at(cap,center);
        const auto &far = g_white_block_rows[cap+6];
        const int j = block_at(cap+6,center);
        if(i < 0 || j < 0) continue;
        const int left = base.left[i], right = base.right[i], width = right-left;
        const double dl = (far.left[j]-left)/6.0, dr = (far.right[j]-right)/6.0;
        if(width < 23 || left < 2 || right >= IMG_W-2 ||
           dl < 0 || dl > 1.6 || dr > 0 || dr < -1.6 || dl-dr < 0.45) continue;
        Observation best;
        for(int side : {-1,1})
        {
            Observation candidate{side,cap,cap,1.0,double(left),double(right),dl,dr};
            for(int r = cap-2; r >= 0; --r)
            {
                const double lo = left+(r-cap)*dl, hi = right+(r-cap)*dr;
                const double span = hi-lo;
                const int sample = static_cast<int>(std::lround(side < 0 ? lo+span*0.20 : hi-span*0.20));
                const int k = block_at(r,sample);
                if(k < 0) break;
                const auto &row = g_white_block_rows[r];
                const double outer = side < 0 ? row.left[k] : row.right[k];
                const double inner = side < 0 ? row.right[k] : row.left[k];
                if(std::abs(outer-(side < 0 ? lo : hi)) > std::max(3.0,span*0.06)) break;
                const double free = std::abs(inner-outer)/span;
                if(free < 0.22 || free > 0.88) break;
                // A solid patch inside the inferred road excludes thin lines.
                const int depth = std::max(4,static_cast<int>(span*0.12));
                const int end = static_cast<int>(inner)-side*depth;
                if(end < 0 || end >= IMG_W) break;
                bool solid = true;
                for(int x = static_cast<int>(inner)-side; x != end-side; x -= side)
                    if(IS_WHITE(r,x)) { solid = false; break; }
                if(!solid) break;
                candidate.near_row = r;
                candidate.free_fraction = std::min(candidate.free_fraction,free);
            }
            if(cap-candidate.near_row >= 6 && (!best.side || candidate.free_fraction > best.free_fraction))
                best = candidate;
        }
        if(best.side) return best;
    }
    return {};
}

static void apply()
{
    if(g_cross_first_row >= 0 || g_zebra_observation.detected || g_target_ring_detected ||
       mid_point_num < 8) { track = {}; return; }
    const Observation seen = observe();
    if(seen.side && (track.confirmations < 2 || seen.side == track.last.side))
    {
        if(seen.side != track.last.side) track.confirmations = 0;
        const bool passing = track.confirmations == 2 && seen.side == track.last.side &&
                             seen.near_row < 12 && track.last.near_row < 18;
        const double previous_free = track.last.free_fraction;
        track.last = seen;
        if(passing) track.last.free_fraction = std::min(previous_free,seen.free_fraction);
        track.confirmations = std::min(2,track.confirmations+1);
        track.misses = 0;
    }
    else if(track.confirmations < 2 || ++track.misses > release_frames ||
            track.last.near_row > 16) { track = {}; return; }
    if(track.confirmations < 2) return;

    const auto &brick = track.last;
    g_path_diagnostics.obstacle_slow = brick.free_fraction < footprint+0.08;
    g_path_diagnostics.obstacle_near_row = track.misses ? -1 : brick.near_row;
    if(brick.free_fraction < footprint) return;
    const double offset = std::clamp(1.6*(0.5 + footprint/2 - brick.free_fraction),
                                     0.0,(1.0-brick.free_fraction)/2);
    if(offset == 0) return;
    g_path_diagnostics.obstacle_pass_side = static_cast<int8_t>(brick.side);
    const double release = std::min(1.0,(release_frames+1-track.misses)/4.0);
    const int previous_rows = g_curve_control_rows;
    const int rows = std::min({edge_num_l,edge_num_r,mid_point_num,TURN_HEIGHT+1});
    // Choose points inside the currently visible white corridor. The same
    // control samples feed the servo and the cyan overlay, including on bends.
    for(int r = 0; r < rows; ++r)
    {
        const double original = r < previous_rows ? g_curve_control_col[r] : mid_points[r].y;
        g_curve_control_col[r] = original;
        const bool alongside = !track.misses && r >= brick.near_row && r < brick.far_row;
        const double outer_l = brick.left+(r-brick.far_row)*brick.left_slope;
        const double outer_r = brick.right+(r-brick.far_row)*brick.right_slope;
        const double probe = brick.side < 0 ? outer_l+0.2*(outer_r-outer_l) : outer_r-0.2*(outer_r-outer_l);
        const int k = block_at(r,static_cast<int>(std::lround(alongside ? probe : original)));
        if(k < 0) continue;
        const auto &row = g_white_block_rows[r];
        const int lo = row.left[k], hi = row.right[k];
        const double blend = std::clamp((r-brick.near_row+40)/32.0,0.0,1.0) *
                             (brick.near_row < 12 ? 1.0 : std::clamp((brick.far_row+18-r)/16.0,0.0,1.0))*release;
        const double middle = (lo+hi)*0.5;
        const double target = alongside ? middle : middle+brick.side*offset*(hi-lo);
        const double shift = std::max(0.0,brick.side*(target-original));
        g_curve_control_col[r] = std::clamp(original + brick.side*blend*shift,double(lo),double(hi));
    }
    g_curve_control_rows = rows;
}
} // namespace obstacle

namespace path_recovery {
// 下列长度均为160x97 ROI像素，期限为成功处理帧；不是物理距离或标定参数。
constexpr int width_lifetime = 12;
constexpr int cross_lifetime = 8;
constexpr int far_support = 8;
constexpr int width_support = 16;
struct WidthModel {
    double intercept = 0, slope = 0;
    int age = width_lifetime + 1;
};
struct CrossMemory {
    ImageCrossPhase phase = ImageCrossPhase::None;
    ImagePoint left[IMG_H] = {}, right[IMG_H] = {};
    int count = 0, age = 0, exits = 0;
};
static WidthModel width;
static CrossMemory cross;
static uint8_t mask[IMG_H][IMG_W] = {};
static bool initialized = false;

static void reset()
{
    obstacle::track = {};
    width = WidthModel{}; cross = CrossMemory{};
    initialized = false;
    g_path_diagnostics = ImagePathDiagnostics{};
}

// 边缘上的白点没有外侧黑点证据，不能学习成路边。
static bool observed(int row, int col, int inward)
{
    if(row < 0 || row >= IMG_H || col < 2 || col >= IMG_W - 2) return false;
    return IS_WHITE(row,col) && IS_WHITE(row,col+inward) &&
           !IS_WHITE(row,col-inward) && !IS_WHITE(row,col-2*inward);
}

static int begin_frame()
{
    int changed = 0, whites = 0;
    for(int r = 0; r < IMG_H; ++r) for(int c = 0; c < IMG_W; ++c)
    {
        const uint8_t value = IS_WHITE(r,c);
        changed += mask[r][c] != value; whites += value;
        mask[r][c] = value;
    }
    if((initialized && changed > IMG_H * IMG_W / 4) || whites < 20) reset();
    initialized = true;
    width.age = MIN(width.age + 1, width_lifetime + 1);
    if(cross.phase != ImageCrossPhase::None && ++cross.age > cross_lifetime)
        cross = CrossMemory{};
    g_path_diagnostics = ImagePathDiagnostics{};
    return changed;
}

// 仅从本帧连续、双边可见、平稳收窄的普通路段学习行宽。
// 这是图像行宽近似，不等价于标定后的道路法向宽度。
static void learn_width()
{
    const int count = MIN(edge_num_l, edge_num_r);
    int begin = -1, best_begin = -1, best_end = -1;
    for(int row = 0; row <= MIN(count, 75); ++row)
    {
        bool good = row < count && row < 75 && observed(row,edge_l[row].y,1) &&
            observed(row,edge_r[row].y,-1) && edge_r[row].y-edge_l[row].y >= 18;
        if(good && begin >= 0 && row > begin)
            good = std::abs(edge_l[row].y-edge_l[row-1].y) <= 2 &&
                   std::abs(edge_r[row].y-edge_r[row-1].y) <= 2;
        if(good && begin < 0) begin = row;
        if(!good && begin >= 0)
        {
            if(row-begin > best_end-best_begin) { best_begin=begin; best_end=row; }
            begin = -1;
        }
    }
    if(best_begin < 0 || best_end-best_begin < width_support) return;
    double ls=0,li=0,rs=0,ri=0;
    if(!fit_edge_line(edge_l,best_end,ls,li,best_begin,width_support) ||
       !fit_edge_line(edge_r,best_end,rs,ri,best_begin,width_support)) return;
    const double slope=rs-ls, intercept=ri-li;
    if(slope < -2.0 || slope > 0.1 || intercept < 30 || intercept > 260 ||
       std::abs((ls+rs)*0.5) > 0.8) return;
    for(int row=best_begin; row<best_end; ++row)
        if(std::abs(edge_l[row].y-(li+ls*row)) > 2.5 ||
           std::abs(edge_r[row].y-(ri+rs*row)) > 2.5) return;
    width = {intercept,slope,0};
}

static bool repair_clipped_center()
{
    if(width.age > width_lifetime || mid_point_num < 12) return false;
    int corrected = 0;
    double proposed[IMG_H] = {};
    for(int row=0; row<mid_point_num; ++row)
    {
        proposed[row] = mid_points[row].y;
        const bool left_clip=edge_l[row].y <= 1, right_clip=edge_r[row].y >= IMG_W-2;
        if(left_clip == right_clip) continue;
        const ImagePoint *visible = left_clip ? edge_r : edge_l;
        const int inward = left_clip ? -1 : 1;
        const int first=MAX(0,row-4), last=MIN(mid_point_num-1,row+4);
        bool reliable = last-first >= 4;
        for(int r=first; r<=last && reliable; ++r)
            reliable = observed(r,visible[r].y,inward) &&
                (r==first || std::abs(visible[r].y-visible[r-1].y)<=3);
        if(!reliable) continue;
        const double expected_width = width.intercept + width.slope*row;
        const int visible_width=edge_r[row].y-edge_l[row].y;
        // 只有模型推断缺失的边界确在画外时才修正；拒绝任意扩大白块。
        if(expected_width < visible_width+4 || expected_width > 240) continue;
        const double center=visible[row].y+inward*expected_width*0.5;
        const int c=static_cast<int>(std::lround(center));
        if(c<3 || c>=IMG_W-3 || c<edge_l[row].y+2 || c>edge_r[row].y-2) continue;
        bool white=true;
        const int old=mid_points[row].y;
        for(int col=MIN(c,old)-2; col<=MAX(c,old)+2 && white; ++col)
            white=col>=0 && col<IMG_W && IS_WHITE(row,col);
        if(!white) continue;
        // 旧观测最后四帧逐渐失去权重，避免到期一帧突然跳回裁切中点。
        const double confidence=std::clamp((width_lifetime-width.age+1)/4.0,0.0,1.0);
        proposed[row]=old+confidence*(center-old);
        ++corrected;
    }
    if(corrected < 6) return false;
    // 拒绝不连续的预测，不能靠对输出限速掩盖路宽模型错误。
    for(int row=1; row<mid_point_num; ++row)
        if(std::abs(proposed[row]-proposed[row-1]) > 6.0) return false;
    for(int row=0; row<mid_point_num; ++row)
        mid_points[row].y=static_cast<int16_t>(std::lround(proposed[row]));
    g_path_diagnostics.clipped_center_rows=static_cast<uint8_t>(corrected);
    g_curve_control_rows=MIN(mid_point_num,TURN_HEIGHT+1);
    for(int row=0; row<g_curve_control_rows; ++row) g_curve_control_col[row]=mid_points[row].y;
    g_curve_correction_initialized=false;
    std::fill(g_previous_curve_correction,g_previous_curve_correction+TURN_HEIGHT+1,0.0);
    return true;
}

// Match each entry shoulder independently to a real far lane. Oblique crosses
// can have one clipped shoulder, or a gradual opening spread across many rows.
// No history is needed to acquire this geometry; all proposals are checked
// against the current frame before replacing a missed/partial old detection.
static bool observe_cross_exit(const ImagePoint *raw_left,const ImagePoint *raw_right,int raw_count)
{
    constexpr int exit_support=6; // real far-edge rows, separate from history recovery
    if(raw_count<45 || g_zebra_observation.detected) return false;
    // Confirmed exterior bounds across internal paint already identify the
    // lane; those internal gaps must never become cross entry shoulders.
    for(int row=0;row<MIN(raw_count,75);++row)
        if(g_road_merge_confirmed[row]) return false;
    const ImagePoint *raw[2]={raw_left,raw_right};
    double best=1e9;
    ImagePoint selected[2][IMG_H]={};
    int selected_count=0,selected_begin=0,selected_upper=0;
    for(int upper=35;upper+exit_support<=IMG_H;++upper)
        for(int block=0;block<g_white_block_rows[upper].count;++block)
        {
            int l=g_white_block_rows[upper].left[block],r=g_white_block_rows[upper].right[block];
            if(r-l<14 || r-l>110) continue;
            ImagePoint lane[2][IMG_H]={};
            bool valid=true;
            for(int row=upper;row<upper+exit_support && valid;++row)
            {
                int chosen=-1,score=10000;
                const auto &blocks=g_white_block_rows[row];
                for(int k=0;k<blocks.count;++k)
                    if(observed(row,blocks.left[k],1) && observed(row,blocks.right[k],-1) &&
                       std::abs(blocks.left[k]-l)<=3 && std::abs(blocks.right[k]-r)<=3)
                    {
                        const int delta=std::abs(blocks.left[k]-l)+std::abs(blocks.right[k]-r);
                        if(delta<score) { score=delta; chosen=k; }
                    }
                if(chosen<0) { valid=false; break; }
                l=blocks.left[chosen]; r=blocks.right[chosen];
                lane[0][row]={static_cast<int16_t>(row),static_cast<int16_t>(l)};
                lane[1][row]={static_cast<int16_t>(row),static_cast<int16_t>(r)};
            }
            double slope[2]={},intercept[2]={};
            for(int s=0;s<2 && valid;++s)
            {
                valid=fit_edge_line(lane[s],upper+exit_support,slope[s],intercept[s],upper,exit_support) &&
                    std::abs(slope[s])<=2.5;
                for(int row=upper;row<upper+exit_support && valid;++row)
                    valid=std::abs(lane[s][row].y-slope[s]*row-intercept[s])<=2.0;
            }
            if(!valid || slope[1]-slope[0]>0.2 || slope[1]-slope[0]<-3.0) continue;
            int anchors[2]={},corners=0;
            for(int s=0;s<2;++s)
                for(int end=8;end<MIN(upper-6,raw_count-5);++end)
                {
                    double ns=0,ni=0;
                    if(!fit_edge_line(raw[s],end,ns,ni,end-8,8) || std::abs(ns)>2) continue;
                    bool good=true;
                    for(int row=end-8;row<end && good;++row)
                        good=observed(row,raw[s][row].y,s==0?1:-1) &&
                            std::abs(raw[s][row].y-ns*row-ni)<=1.5;
                    int departures=0;
                    for(int row=end;row<end+5;++row)
                        departures+=(s==0?-1:1)*(raw[s][row].y-ns*row-ni)>8;
                    if(good && departures>=3) { anchors[s]=end; ++corners; break; }
                }
            int both_open=0;
            for(int row=0;row<MIN(upper,raw_count);++row)
                both_open+=raw_left[row].y<=3 && raw_right[row].y>=IMG_W-4;
            // Without an entry shoulder, require a wide opening and a clear
            // contraction into the far lane on at least one side.
            const int back=MAX(0,upper-8);
            const bool contraction=back<raw_count &&
                (lane[0][upper].y-raw_left[back].y>20 || raw_right[back].y-lane[1][upper].y>20);
            if(!corners && (both_open<12 || !contraction)) continue;
            const int anchor=MAX(anchors[0],anchors[1]);
            const int near=anchor>0?anchor-1:0;
            const double near_center=(raw_left[near].y+raw_right[near].y)*0.5;
            const double far_center=(lane[0][upper].y+lane[1][upper].y)*0.5;
            if(std::abs(far_center-near_center)>45) continue;
            const int begin=corners?MIN(anchors[0],anchors[1]):0;
            if(g_cross_first_row>=0 && g_cross_first_row<=begin+8) continue;
            int opened=0,side_open[2]={};
            for(int row=0;row<upper && valid;++row)
            {
                for(int s=0;s<2;++s)
                {
                    double col=slope[s]*row+intercept[s];
                    if(anchors[s])
                    {
                        const int a=anchors[s]-1;
                        col=row<=a?raw[s][row].y:raw[s][a].y+
                            double(row-a)/(upper-a)*(lane[s][upper].y-raw[s][a].y);
                    }
                    // If only one entry edge is visible, keep the unknown side
                    // at the visible bound. It is never used as a width sample.
                    else if(corners && (s==0?raw[s][0].y<=1:raw[s][0].y>=IMG_W-2))
                        col=std::clamp(col,0.0,double(IMG_W-1));
                    lane[s][row]={static_cast<int16_t>(row),static_cast<int16_t>(std::lround(col))};
                }
                if(corners==1 && anchor>0)
                {
                    const int missing=anchors[0]?1:0;
                    const bool clipped_entry=missing==0?raw_left[0].y<=1:raw_right[0].y>=IMG_W-2;
                    if(clipped_entry)
                    {
                        // Preserve the existing visible near route, not a
                        // claimed physical center of the partially seen lane.
                        // The missing boundary remains a prediction and is not
                        // fed to width learning while the cross is active.
                        const double center=row<=near?(raw_left[row].y+raw_right[row].y)*0.5:
                            near_center+(far_center-near_center)*double(row-near)/(upper-near);
                        lane[missing][row].y=static_cast<int16_t>(std::lround(2*center-lane[1-missing][row].y));
                    }
                }
                if(row<raw_count)
                    for(int s=0;s<2;++s)
                        side_open[s]+=(s==0?-1:1)*(raw[s][row].y-lane[s][row].y)>12;
                const int center=(lane[0][row].y+lane[1][row].y)/2;
                const int width=lane[1][row].y-lane[0][row].y;
                valid=width>=12 && center>=3 && center<IMG_W-3;
                // Before the first observed opening, a far extrapolation must
                // not move the near path across an otherwise unchanged lane.
                if(corners && row<near && row<raw_count && (!anchors[0] || !anchors[1]))
                    valid=valid && std::abs(center-(raw_left[row].y+raw_right[row].y)*0.5)<=8;
                for(int c=center-3;c<=center+3 && valid;++c) valid=IS_WHITE(row,c);
                if(row<raw_count) opened+=raw_right[row].y-raw_left[row].y>width+16;
            }
            if(!valid || opened<6 || (side_open[0]<4 && side_open[1]<4)) continue;
            // A lone opening must have a real entry shoulder on that side;
            // otherwise a bend or broad straight could look like a crossing.
            int clipped[2]={};
            for(int row=0;row<MIN(upper,raw_count);++row)
            { clipped[0]+=raw_left[row].y<=1; clipped[1]+=raw_right[row].y>=IMG_W-2; }
            if((side_open[0]<4 && (!anchors[1] || clipped[0]<8)) ||
               (side_open[1]<4 && (!anchors[0] || clipped[1]<8))) continue;
            int count=upper+exit_support;
            for(int row=count;row<IMG_H;++row)
            {
                const auto &blocks=g_white_block_rows[row];
                int chosen=-1,score=10000;
                for(int k=0;k<blocks.count;++k)
                {
                    const int dl=std::abs(blocks.left[k]-lane[0][row-1].y);
                    const int dr=std::abs(blocks.right[k]-lane[1][row-1].y);
                    if(dl<=3 && dr<=3 && blocks.right[k]-blocks.left[k]>=10 && dl+dr<score)
                    { chosen=k; score=dl+dr; }
                }
                if(chosen<0) break;
                lane[0][row]={static_cast<int16_t>(row),static_cast<int16_t>(blocks.left[chosen])};
                lane[1][row]={static_cast<int16_t>(row),static_cast<int16_t>(blocks.right[chosen])};
                ++count;
            }
            for(int row=1;row<count && valid;++row)
                valid=std::abs((lane[0][row].y+lane[1][row].y-lane[0][row-1].y-lane[1][row-1].y)*0.5)<=3;
            if(!valid) continue;
            const double score=std::abs(far_center-near_center)+0.15*upper;
            if(score>=best) continue;
            best=score; selected_count=count; selected_begin=begin; selected_upper=upper;
            for(int s=0;s<2;++s) std::copy(lane[s],lane[s]+count,selected[s]);
        }
    if(!selected_count) return false;
    std::copy(selected[0],selected[0]+selected_count,edge_l);
    std::copy(selected[1],selected[1]+selected_count,edge_r);
    edge_num_l=edge_num_r=selected_count;
    g_cross_first_row=selected_begin; g_cross_last_row=selected_upper-1;
    for(int s=0;s<2;++s) { g_cross_exit_begin[s]=selected_begin; g_cross_exit_end[s]=selected_upper; }
    return true;
}

static bool recover_cross(const ImagePoint *raw_left, const ImagePoint *raw_right, int raw_count)
{
    if(cross.count < 40 || g_zebra_observation.detected) return false;
    double best_score=1e9;
    ImagePoint best_left[IMG_H]={}, best_right[IMG_H]={};
    int best_count=0, best_upper=-1, best_begin=-1;
    // 使用本帧独立远端边界重新拟合；历史只限定出口身份，不搬用旧像素。
    for(int upper=25; upper+far_support<=MIN(cross.count,IMG_H); ++upper)
    {
        const auto &blocks=g_white_block_rows[upper];
        for(int k=0; k<blocks.count; ++k)
        {
            int l=blocks.left[k],r=blocks.right[k];
            if(r-l<12 || r-l>110 || !observed(upper,l,1) || !observed(upper,r,-1)) continue;
            const double old_center=(cross.left[upper].y+cross.right[upper].y)*0.5;
            const double old_width=cross.right[upper].y-cross.left[upper].y;
            if(old_width<10 || std::abs((l+r)*0.5-old_center)>24 ||
               r-l<0.60*old_width || r-l>1.55*old_width) continue;
            ImagePoint lane_l[IMG_H]={},lane_r[IMG_H]={};
            bool valid=true;
            for(int row=upper; row<upper+far_support && valid; ++row)
            {
                const auto &next=g_white_block_rows[row];
                int chosen=-1; double nearest=1e9;
                for(int j=0; j<next.count; ++j)
                {
                    if(!observed(row,next.left[j],1) || !observed(row,next.right[j],-1) ||
                       std::abs(next.left[j]-l)>3 || std::abs(next.right[j]-r)>3) continue;
                    const double error=std::abs(next.left[j]-l)+std::abs(next.right[j]-r);
                    if(error<nearest) { chosen=j; nearest=error; }
                }
                if(chosen<0) { valid=false; break; }
                l=next.left[chosen]; r=next.right[chosen];
                lane_l[row]={static_cast<int16_t>(row),static_cast<int16_t>(l)};
                lane_r[row]={static_cast<int16_t>(row),static_cast<int16_t>(r)};
            }
            double ls=0,li=0,rs=0,ri=0;
            if(!valid || !fit_edge_line(lane_l,upper+far_support,ls,li,upper,far_support) ||
               !fit_edge_line(lane_r,upper+far_support,rs,ri,upper,far_support)) continue;
            if(std::abs(ls)>2.0 || std::abs(rs)>2.0 || rs-ls>0.2 ||
               ri-li<25 || ri-li>260 || std::abs((li+ri)*0.5-
               (cross.left[0].y+cross.right[0].y)*0.5)>25) continue;
            for(int row=upper;row<upper+far_support && valid;++row)
                valid=std::abs(lane_l[row].y-(li+ls*row))<=2 &&
                      std::abs(lane_r[row].y-(ri+rs*row))<=2;
            int openings=0, begin=upper;
            for(int row=0;row<upper && valid;++row)
            {
                const int pl=static_cast<int>(std::lround(li+ls*row));
                const int pr=static_cast<int>(std::lround(ri+rs*row));
                const int center=(pl+pr)/2;
                if(pr-pl<10 || center<3 || center>=IMG_W-3) { valid=false; break; }
                // 整段路径需要本帧白色走廊支持，中心及两侧采样都不能跨黑区。
                const int margin=std::min({5,(pr-pl)/4,center,IMG_W-1-center});
                for(int c=center-margin;c<=center+margin && valid;++c) valid=IS_WHITE(row,c);
                if(row<raw_count)
                {
                    const int raw_width=raw_right[row].y-raw_left[row].y;
                    const bool open=raw_width>pr-pl+12;
                    openings+=open;
                    if(open) begin=MIN(begin,row);
                    if(!open && observed(row,raw_left[row].y,1) && observed(row,raw_right[row].y,-1) &&
                       (std::abs(pl-raw_left[row].y)>10 || std::abs(pr-raw_right[row].y)>10)) valid=false;
                }
                lane_l[row]={static_cast<int16_t>(row),static_cast<int16_t>(pl)};
                lane_r[row]={static_cast<int16_t>(row),static_cast<int16_t>(pr)};
            }
            if(!valid || openings<4) continue;
            // 同时检查近远方向，禁止仅因出口落在历史位置附近就接受横向支路。
            const int previous=MAX(0,upper-8);
            const double old_slope=((cross.left[upper].y+cross.right[upper].y)-
                (cross.left[previous].y+cross.right[previous].y))*0.5/(upper-previous);
            if(std::abs((ls+rs)*0.5-old_slope)>0.7) continue;
            const double score=std::abs((li+ri)*0.5-(cross.left[0].y+cross.right[0].y)*0.5)+
                std::abs((lane_l[upper].y+lane_r[upper].y)*0.5-old_center)+
                12*std::abs((ls+rs)*0.5-old_slope)+0.05*upper;
            if(score>=best_score) continue;
            int near_count=0;
            while(near_count<MIN(begin,raw_count) &&
                  observed(near_count,raw_left[near_count].y,1) &&
                  observed(near_count,raw_right[near_count].y,-1)) ++near_count;
            // 入口真实边段与当前出口连接；裁切的0/159不能作连接锚点。
            for(int row=0;row<near_count;++row)
            { lane_l[row]=raw_left[row]; lane_r[row]=raw_right[row]; }
            if(near_count>0)
                for(int row=near_count;row<upper;++row)
                {
                    const double t=double(row-near_count+1)/(upper-near_count+1);
                    lane_l[row].y=static_cast<int16_t>(std::lround((1-t)*raw_left[near_count-1].y+t*lane_l[upper].y));
                    lane_r[row].y=static_cast<int16_t>(std::lround((1-t)*raw_right[near_count-1].y+t*lane_r[upper].y));
                }
            int count=upper+far_support;
            for(int row=count;row<IMG_H;++row)
            {
                const auto &next=g_white_block_rows[row];
                int chosen=-1; double nearest=1e9;
                for(int j=0;j<next.count;++j)
                {
                    const double error=std::abs(next.left[j]-lane_l[row-1].y)+
                                       std::abs(next.right[j]-lane_r[row-1].y);
                    if(next.right[j]-next.left[j]>=8 && error<=12 && error<nearest)
                    { chosen=j; nearest=error; }
                }
                if(chosen<0) break;
                lane_l[row]={static_cast<int16_t>(row),static_cast<int16_t>(next.left[chosen])};
                lane_r[row]={static_cast<int16_t>(row),static_cast<int16_t>(next.right[chosen])};
                count++;
            }
            for(int row=0;row<count && valid;++row)
            {
                const int center=(lane_l[row].y+lane_r[row].y)/2;
                valid=center>=0 && center<IMG_W && IS_WHITE(row,center);
                if(row>0) valid=valid && std::abs(center-(lane_l[row-1].y+lane_r[row-1].y)/2)<=4;
                if(row>=near_count && row<upper && valid)
                    for(int c=MAX(0,center-3);c<=MIN(IMG_W-1,center+3) && valid;++c) valid=IS_WHITE(row,c);
            }
            if(!valid) continue;
            best_score=score; best_count=count; best_upper=upper; best_begin=near_count;
            std::copy(lane_l,lane_l+count,best_left); std::copy(lane_r,lane_r+count,best_right);
        }
    }
    if(best_count==0) return false;
    for(int row=0;row<best_count;++row)
    {
        const int center=(best_left[row].y+best_right[row].y)/2;
        if(center<0 || center>=IMG_W || !IS_WHITE(row,center)) return false;
        if(row>0 && std::abs(center-(best_left[row-1].y+best_right[row-1].y)/2)>4) return false;
    }
    std::copy(best_left,best_left+best_count,edge_l);
    std::copy(best_right,best_right+best_count,edge_r);
    edge_num_l=edge_num_r=best_count;
    g_cross_first_row=best_begin; g_cross_last_row=best_upper-1;
    for(int side=0;side<2;++side)
    { g_cross_exit_begin[side]=best_begin; g_cross_exit_end[side]=best_upper; }
    return true;
}

static void update_cross(const ImagePoint *raw_left, const ImagePoint *raw_right, int raw_count)
{
    g_path_diagnostics.cross_observed=g_cross_first_row>=0;
    if(g_cross_first_row>=0)
    {
        cross.age=0; cross.exits=0;
        cross.phase=cross.phase==ImageCrossPhase::Inside || g_cross_first_row<=18 ?
            ImageCrossPhase::Inside : ImageCrossPhase::Approach;
    }
    else if(cross.phase!=ImageCrossPhase::None)
    {
        int continuous=0;
        for(int row=0;row<MIN(raw_count,55);++row)
        {
            const bool good=observed(row,raw_left[row].y,1) && observed(row,raw_right[row].y,-1) &&
                (row==0 || (std::abs(raw_left[row].y-raw_left[row-1].y)<=3 &&
                            std::abs(raw_right[row].y-raw_right[row-1].y)<=3));
            if(!good) break;
            ++continuous;
        }
        if(continuous>=45)
        {
            cross.phase=ImageCrossPhase::Exit;
            if(++cross.exits>=3) cross=CrossMemory{};
        }
        else if(recover_cross(raw_left,raw_right,raw_count))
        {
            cross.phase=ImageCrossPhase::Inside; cross.exits=0;
            g_path_diagnostics.cross_recovered=true;
        }
        else
        {
            // 没有本帧几何支撑时不画旧线；短暂丢失后撤销身份记忆。
            cross.exits=0;
            if(cross.age>=3) cross=CrossMemory{};
        }
    }
    if(g_cross_first_row>=0)
    {
        cross.count=MIN(edge_num_l,IMG_H);
        std::copy(edge_l,edge_l+cross.count,cross.left);
        std::copy(edge_r,edge_r+cross.count,cross.right);
    }
    g_path_diagnostics.cross_phase=cross.phase;
}
} // namespace path_recovery

/**
 * @brief 图像处理主函数。
 */
static void search_road()
{
    const int mask_changed = path_recovery::begin_frame();
    g_zebra_observation = ImageZebraObservation{};
    g_zebra_observation.frame_valid = true; // Search 的调用者已提供本帧像素。
    prepare_road_selection();
    detect_target_ring();
    confirm_road_merges();
    confirm_zebra_road_merges();
    if(!g_zebra_observation.detected)
    {
        const auto decoupled = zebra_detector_fast::DetectZebraDecoupled<IMG_H, IMG_W>(g_white_block_rows);
        if(decoupled.detected)
        {
            g_zebra_observation.detected = true;
            g_zebra_observation.near_row = decoupled.near_row;
            g_zebra_observation.far_row = decoupled.far_row;
            g_zebra_observation.left_col = decoupled.left_col;
            g_zebra_observation.right_col = decoupled.right_col;
            g_zebra_observation.stripe_count = decoupled.stripe_count;
        }
    }
    variable_init();
    find_edges(true);
    ImagePoint raw_left[IMG_H]={},raw_right[IMG_H]={};
    const int raw_count=MIN(edge_num_l,IMG_H);
    std::copy(edge_l,edge_l+raw_count,raw_left);
    std::copy(edge_r,edge_r+raw_count,raw_right);
    if(zebra_detector_fast::CrossEarlyOutCandidate(raw_left, raw_right, raw_count, IMG_W,
            path_recovery::cross.phase != ImageCrossPhase::None))
    {
        fill_straight_cross();
        if(g_cross_first_row < 0)
            fill_cross_exit_from_straights();
        if(g_cross_first_row < 0)
            fill_clipped_cross_exit();
        if(g_cross_first_row < 0)
            fill_staggered_cross();
        if(g_cross_first_row < 0)
            fill_oblique_cross();
        if(g_cross_first_row < 0)
            fill_oblique_cross(true);
    }
    path_recovery::observe_cross_exit(raw_left,raw_right,raw_count);
    path_recovery::update_cross(raw_left,raw_right,raw_count);
    if(g_cross_first_row >= 0) reset_curve_tracking();
    CurveMode curve_mode = CurveMode::None;
    CurvePath curve_path;
    if(g_cross_exit_end[0] >= 0)
    {
        const int count = MIN(edge_num_l, edge_num_r);
        const int exit_row = MAX(g_cross_exit_end[0], g_cross_exit_end[1]);
        // 原有远弯算法接在补好的直道之后，虚拟边界在画面外不算弯道贴边。
        curve_mode = reconstruct_curve(edge_l, edge_r, count, curve_path, false, exit_row);
        if(curve_mode == CurveMode::None)
        {
            ImagePoint mirrored_left[IMG_H] = {};
            ImagePoint mirrored_right[IMG_H] = {};
            for(int row = 0; row < count; row++)
            {
                mirrored_left[row] = {static_cast<int16_t>(row),
                                      static_cast<int16_t>(IMG_W - 1 - edge_r[row].y)};
                mirrored_right[row] = {static_cast<int16_t>(row),
                                       static_cast<int16_t>(IMG_W - 1 - edge_l[row].y)};
            }
            curve_mode = reconstruct_curve(mirrored_left, mirrored_right, count,
                                           curve_path, true, exit_row);
            if(curve_mode != CurveMode::None)
                for(int i = 0; i < curve_path.count; i++)
                    curve_path.points[i].col = IMG_W - 1 - curve_path.points[i].col;
        }
        if(curve_mode != CurveMode::None)
            resample_curve_path(curve_path, curve_path.straight_count);
    }
    else if(g_cross_first_row < 0)
    {
        // 十字探测完成后，普通图像先保留原始搜索结果作为安全回退。
        variable_init();
        find_edges(false);
        ImagePoint tracked_left[IMG_H] = {};
        ImagePoint tracked_right[IMG_H] = {};
        const int tracked_count = track_curve_edges(tracked_left, tracked_right);
        curve_mode = reconstruct_curve(tracked_left, tracked_right, tracked_count, curve_path, false);
        if(curve_mode == CurveMode::None)
            curve_mode = reconstruct_joined_bend(tracked_left,tracked_right,tracked_count,curve_path,false);
        if(curve_mode == CurveMode::None && tracked_count > 0)
        {
            // 左弯镜像为右弯，复用同一组形状约束和拟合规则，再把曲线转回原坐标。
            ImagePoint mirrored_left[IMG_H] = {};
            ImagePoint mirrored_right[IMG_H] = {};
            for(int row = 0; row < tracked_count; row++)
            {
                mirrored_left[row] = {static_cast<int16_t>(row),
                                      static_cast<int16_t>(IMG_W - 1 - tracked_right[row].y)};
                mirrored_right[row] = {static_cast<int16_t>(row),
                                       static_cast<int16_t>(IMG_W - 1 - tracked_left[row].y)};
            }
            curve_mode = reconstruct_curve(mirrored_left, mirrored_right,
                                           tracked_count, curve_path, true);
            if(curve_mode == CurveMode::None)
                curve_mode = reconstruct_joined_bend(mirrored_left,mirrored_right,tracked_count,curve_path,true);
            if(curve_mode != CurveMode::None)
            {
                for(int i = 0; i < curve_path.count; i++)
                {
                    curve_path.points[i].col = IMG_W - 1 - curve_path.points[i].col;
                }
            }
        }
        stabilize_curve_path(curve_mode, curve_path, tracked_left, tracked_right, tracked_count, mask_changed);
        if(curve_mode != CurveMode::None)
        {
            edge_num_l = tracked_count;
            edge_num_r = tracked_count;
            std::copy(tracked_left, tracked_left + tracked_count, edge_l);
            std::copy(tracked_right, tracked_right + tracked_count, edge_r);
            resample_curve_path(curve_path);
        }
    }
    // 斑马线观测已在 confirm_zebra_road_merges() 独立生成，不在此改变寻线路径。
    // 提示: 白块段

    // 赛道中线计算
    if(curve_mode == CurveMode::None)
    {
        mid_point_num = edge_num_l;
        for(int i = 0; i < mid_point_num; i++)
        {
            mid_points[i].x = edge_l[i].x;
            mid_points[i].y = (edge_l[i].y + edge_r[i].y) / 2;
        }
    }
    bool clipped_corrected=false;
    if(g_cross_first_row < 0 && path_recovery::cross.phase==ImageCrossPhase::None)
    {
        path_recovery::learn_width();
        if(curve_mode==CurveMode::None) clipped_corrected=path_recovery::repair_clipped_center();
    }
    g_path_diagnostics.width_age_frames=static_cast<uint8_t>(path_recovery::width.age);
    if(g_cross_first_row >= 0)
    {
        std::fill(g_previous_curve_correction,
                  g_previous_curve_correction + TURNING_CALC_HEIGHT + 1, 0.0);
        g_curve_correction_initialized = true;
        if(g_cross_exit_end[0] >= 0)
            return; // 直线段已逐行取补线中点，弯曲段使用原有远弯路径。
        int centers[IMG_H] = {};
        for(int i = 0; i < mid_point_num; i++)
        {
            centers[i] = mid_points[i].y;
        }
        for(int i = 0; i < mid_point_num; i++)
        {
            const int fitted = static_cast<int>(std::lround(fit_cross_midpoint(i, centers, mid_point_num)));
            mid_points[i].y = std::max(0, std::min(IMG_W - 1, fitted));
        }
    }
    else if(!clipped_corrected)
    {
        apply_curve_correction(curve_mode, curve_path);
    }
}

void Search()
{
    search_road();
    obstacle::apply();
}

// Weight the final control samples by look-ahead row.
void calcTurningCenter(void)
{
    g_path_diagnostics.straight_corridor = false;
    g_path_diagnostics.far_curve_error = 0.0f;
    g_path_diagnostics.corridor_state = CorridorState::Off;
    g_path_diagnostics.corridor_reject = CorridorReject::Ok;
    g_path_diagnostics.corridor_obs_rows = 0;
    g_path_diagnostics.corridor_far_rows = 0;
    g_path_diagnostics.corridor_raw_center = g_turning_center_f;
    g_path_diagnostics.corridor_target_col = -1.0f;
    g_path_diagnostics.corridor_out_center = g_turning_center_f;
    g_path_diagnostics.corridor_slope = 0.0f;
    g_path_diagnostics.corridor_far_res = -1.0f;
    g_path_diagnostics.corridor_min_clr = -1.0f;

    if(mid_point_num == 0)
    {
        ++g_lost_line_frames;
        g_straight_corridor_hold = 0;
        g_path_diagnostics.corridor_reject = CorridorReject::NoLine;
        // 急弯瞬间丢线（上一帧已是大打角）时前 15 帧保持原转向救弯，避免瞬间回正 1600 沿切线冲出
        if(std::abs(turning_center - IMAGE_CENTER_X) >= 25 && g_lost_line_frames <= 15)
        {
            g_path_diagnostics.corridor_raw_center = g_turning_center_f;
            g_path_diagnostics.corridor_out_center = g_turning_center_f;
            return;
        }
        g_turning_center_f = static_cast<float>(IMAGE_CENTER_X);
        turning_center = IMAGE_CENTER_X;
        g_path_diagnostics.corridor_raw_center = g_turning_center_f;
        g_path_diagnostics.corridor_out_center = g_turning_center_f;
        return;
    }
    g_lost_line_frames = 0;

    if(g_curve_control_rows > 0)
    {
        double weighted_sum = 0.0;
        int weight_sum = 0;
        for(int row = 0; row < g_curve_control_rows; row++)
        {
            const int weight = row + 1;
            weighted_sum += weight * g_curve_control_col[row];
            weight_sum += weight;
        }
        if(weight_sum > 0)
        {
            g_turning_center_f = static_cast<float>(weighted_sum / weight_sum);
            turning_center = static_cast<int>(std::lround(g_turning_center_f));
        }
    }
    else
    {
        double weight_sum = 0.0;
        double weighted_sum = 0.0;

        for(int i = 0; i < mid_point_num; i++)
        {
            // 限制计算行数
            if(mid_points[i].x > TURN_HEIGHT)
            {
                break;
            }
            // 以高度为权重，加一是为了在只有一个点时仍能求出有效转向中心
            const double weight = static_cast<double>(mid_points[i].x + 1);
            weight_sum += weight;
            weighted_sum += weight * static_cast<double>(mid_points[i].y);
        }
        // 防止除 0
        if(weight_sum > 0.0)
        {
            g_turning_center_f = static_cast<float>(weighted_sum / weight_sum);
            turning_center = static_cast<int>(std::lround(g_turning_center_f));
        }
    }
    const float raw_turning_center = g_turning_center_f;
    g_path_diagnostics.corridor_raw_center = raw_turning_center;
    g_path_diagnostics.corridor_out_center = raw_turning_center;

    // 远端速度前瞻（row 52~76）：提前感知直道尽头的大弯道，不影响当前舵机转向
    int far_count = 0;
    double far_col_sum = 0.0;
    for(int i = 0; i < mid_point_num; i++)
    {
        if(mid_points[i].x >= 52 && mid_points[i].x <= 76)
        {
            far_col_sum += mid_points[i].y;
            ++far_count;
        }
    }
    g_path_diagnostics.corridor_far_rows = static_cast<uint8_t>(std::min(far_count, 255));
    const bool has_far_mid = (far_count >= 5);
    const double far_col_avg = has_far_mid ? (far_col_sum / far_count) : IMAGE_CENTER_X;
    if(has_far_mid)
    {
        g_path_diagnostics.far_curve_error = static_cast<float>(std::fabs(far_col_avg - IMAGE_CENTER_X));
    }

    // W5 可行域最大净空直线走廊 S 弯拉直（Claude+GPT 共识算法）：
    // 1) 单侧触边只解除该侧约束，不再整行丢弃；
    // 2) row 6..76 近远端统一作为直线 x(r) = a + b*(r-40) 约束，自然区分连续 S 弯与真急弯；
    // 3) 连续 2 帧可行才进入，1 帧不可行或远端不足立即退出（无盲区保持）。
    const bool plain_road = (g_path_diagnostics.obstacle_pass_side == 0) &&
                            !g_path_diagnostics.obstacle_slow &&
                            (g_path_diagnostics.cross_phase == ImageCrossPhase::None) &&
                            !g_target_ring_detected &&
                            !g_zebra_observation.detected;
    if(!plain_road)
    {
        g_straight_corridor_hold = 0;
        g_path_diagnostics.corridor_reject = CorridorReject::NotPlainRoad;
    }
    else if(edge_num_l >= 30 && edge_num_r >= 30)
    {
        int left_col[IMG_H];
        int right_col[IMG_H];
        std::fill(left_col, left_col + IMG_H, -1);
        std::fill(right_col, right_col + IMG_H, -1);
        for(int i = 0; i < edge_num_l; ++i)
        {
            const int r = edge_l[i].x;
            if(r >= 0 && r < IMG_H) left_col[r] = edge_l[i].y;
        }
        for(int i = 0; i < edge_num_r; ++i)
        {
            const int r = edge_r[i].x;
            if(r >= 0 && r < IMG_H) right_col[r] = edge_r[i].y;
        }
        struct CorridorRow {
            int row;
            int l;
            int r;
            bool l_obs;
            bool r_obs;
            double margin;
        };
        CorridorRow rows[72];
        int total_rows = 0;
        int near_cnt = 0;
        int far_cnt = 0;
        for(int row = 6; row <= 76 && row < IMG_H; ++row)
        {
            const int l = left_col[row];
            const int r = right_col[row];
            if(l < 0 || r < 0 || r <= l) continue;
            const bool l_obs = (l > 2);
            const bool r_obs = (r < IMG_W - 3);
            if(!l_obs && !r_obs) continue;
            const int est_w = (l_obs && r_obs)
                ? (r - l)
                : std::clamp(std::max(r - l, static_cast<int>(std::lround(115.0 - 0.9 * static_cast<double>(row)))),
                             36, 130);
            const double margin = (row <= TURNING_CALC_HEIGHT)
                ? std::max(5.0, 0.16 * static_cast<double>(est_w))
                : std::max(3.0, 0.11 * static_cast<double>(est_w));
            rows[total_rows++] = {row, l, r, l_obs, r_obs, margin};
            if(row <= TURNING_CALC_HEIGHT) ++near_cnt;
            else ++far_cnt;
        }
        g_path_diagnostics.corridor_obs_rows = static_cast<uint8_t>(std::min(near_cnt, 255));
        g_path_diagnostics.corridor_far_rows = static_cast<uint8_t>(std::min(far_cnt, 255));

        if(near_cnt < 26)
        {
            g_straight_corridor_hold = 0;
            g_path_diagnostics.corridor_reject = CorridorReject::ObsOrFarLow;
        }
        else if(far_cnt < 14)
        {
            g_straight_corridor_hold = 0;
            g_path_diagnostics.corridor_reject = CorridorReject::FarCountLow;
        }
        else
        {
            const bool prev_active = (g_straight_corridor_hold >= 2);
            bool found_any = false;
            bool found_safe = false;
            double max_raw_clr = -1.0;
            double best_score = -1e9;
            double best_a = IMAGE_CENTER_X;
            double best_b = 0.0;
            double best_clr = -1.0;
            // 扫描候选斜率 b in [-0.48, +0.48]，步长 0.04（25 组），基准行 r0 = 40
            for(int bi = -12; bi <= 12; ++bi)
            {
                const double b = static_cast<double>(bi) * 0.04;
                double lo = 0.0;
                double hi = static_cast<double>(IMG_W - 1);
                for(int idx = 0; idx < total_rows; ++idx)
                {
                    const auto &c = rows[idx];
                    const double t = static_cast<double>(c.row) - 40.0;
                    if(c.l_obs)
                    {
                        const double v = static_cast<double>(c.l) + c.margin - b * t;
                        if(v > lo) lo = v;
                    }
                    if(c.r_obs)
                    {
                        const double v = static_cast<double>(c.r) - c.margin - b * t;
                        if(v < hi) hi = v;
                    }
                    if(lo > hi) break;
                }
                if(lo > hi) continue;
                const double clr = 0.5 * (hi - lo);
                const double a_pick = 0.5 * (lo + hi);
                const double x_near = a_pick - 34.0 * b;
                // 近端可达性约束与目标行有效范围校验（不扭曲走廊几何中点 a_pick）
                if(x_near < 25.0 || x_near > 135.0 || a_pick < 45.0 || a_pick > 115.0) continue;
                found_any = true;
                if(clr > max_raw_clr) max_raw_clr = clr;
                if(clr < 2.0) continue;

                const double score = prev_active
                    ? (clr - 14.0 * std::fabs(b - g_last_corridor_k) - 0.08 * std::fabs(a_pick - g_last_corridor_c0))
                    : (clr - 6.0 * std::fabs(b) - 0.08 * std::fabs(a_pick - static_cast<double>(IMAGE_CENTER_X)));
                if(score > best_score)
                {
                    best_score = score;
                    found_safe = true;
                    best_a = a_pick;
                    best_b = b;
                    best_clr = clr;
                }
            }
            if(!found_safe)
            {
                g_straight_corridor_hold = 0;
                g_path_diagnostics.corridor_min_clr = static_cast<float>(max_raw_clr);
                g_path_diagnostics.corridor_reject = found_any ? CorridorReject::ClearanceLow : CorridorReject::HardOutside;
            }
            else
            {
                if(g_straight_corridor_hold < 100) ++g_straight_corridor_hold;
                g_path_diagnostics.corridor_min_clr = static_cast<float>(best_clr);
                if(g_straight_corridor_hold >= 2)
                {
                    const bool smooth_track = prev_active && (std::fabs(best_a - g_last_corridor_c0) <= 12.0);
                    const double a_out = smooth_track ? (0.40 * best_a + 0.60 * g_last_corridor_c0) : best_a;
                    const double b_out = smooth_track ? (0.40 * best_b + 0.60 * g_last_corridor_k) : best_b;
                    g_last_corridor_c0 = a_out;
                    g_last_corridor_k = b_out;
                    g_path_diagnostics.straight_corridor = true;
                    g_path_diagnostics.far_curve_error = 0.0f;
                    g_path_diagnostics.corridor_state = CorridorState::Fresh;
                    g_path_diagnostics.corridor_reject = CorridorReject::Ok;
                    g_path_diagnostics.corridor_slope = static_cast<float>(b_out);
                    g_path_diagnostics.corridor_target_col = static_cast<float>(a_out);
                    g_turning_center_f = static_cast<float>(a_out);
                    turning_center = static_cast<int>(std::lround(g_turning_center_f));
                    g_path_diagnostics.corridor_out_center = g_turning_center_f;
                }
                else
                {
                    g_last_corridor_c0 = best_a;
                    g_last_corridor_k = best_b;
                    g_path_diagnostics.corridor_slope = static_cast<float>(best_b);
                    g_path_diagnostics.corridor_target_col = static_cast<float>(best_a);
                    g_path_diagnostics.corridor_reject = CorridorReject::Confirming;
                }
            }
        }
    }
    else
    {
        g_straight_corridor_hold = 0;
        g_path_diagnostics.corridor_reject = CorridorReject::EdgeNumLow;
    }
}

/**
 * @brief 绘制图像算法运行信息。
 * @note 应在 Search() 和 calcTurningCenter() 之后调用。
 */
void Image_DrawOverlay(void)
{
    auto &display = g_overlay_display;
    #if defined(DEBUG) || defined(SMARTCAR_OFFLINE)
    // cv::cvtColor(binaryFrame, display, cv::COLOR_GRAY2BGR); // 在二值化图像上绘制
    cv::cvtColor(grayFrame, display, cv::COLOR_GRAY2BGR); // 在灰度图上绘制
    #else
    cv::cvtColor(*Image_GetGrayFrame(), display, cv::COLOR_GRAY2BGR); // 在灰度图上绘制
    #endif

    const cv::Scalar red(0, 0, 255);
    const cv::Scalar green(0, 255, 0);
    const cv::Scalar blue(255, 0, 0);
    const cv::Scalar yellow(0, 255, 255);

    // 绘制左边沿
    for(int i = 0; i < edge_num_l; i++)
    {
        const int px = edge_l[i].y;
        const int py = MAX_VIDEO_LINE - 1 - edge_l[i].x;

        if(px >= 0 && px < display.cols && py >= 0 && py < display.rows)
        {
            const bool filled = g_cross_exit_end[0] >= 0 ?
                i >= g_cross_exit_begin[0] && i < g_cross_exit_end[0] :
                i >= g_cross_first_row && i <= g_cross_last_row;
            cv::circle(display, cv::Point(px, py), 1, filled ? yellow : red, -1);
        }
    }

    // 绘制右边沿
    for(int i = 0; i < edge_num_r; i++)
    {
        const int px = edge_r[i].y;
        const int py = MAX_VIDEO_LINE - 1 - edge_r[i].x;

        if(px >= 0 && px < display.cols && py >= 0 && py < display.rows)
        {
            const bool filled = g_cross_exit_end[1] >= 0 ?
                i >= g_cross_exit_begin[1] && i < g_cross_exit_end[1] :
                i >= g_cross_first_row && i <= g_cross_last_row;
            cv::circle(display, cv::Point(px, py), 1, filled ? yellow : green, -1);
        }
    }

    // 绘制中线
    for(int i = 0; i < mid_point_num; i++)
    {
        const int px = mid_points[i].y;
        const int py = MAX_VIDEO_LINE - 1 - mid_points[i].x;

        if(px >= 0 && px < display.cols && py >= 0 && py < display.rows)
        {
            cv::circle(display, cv::Point(px, py), 1, blue, -1);
        }
    }

    if(g_cross_first_row >= 0)
    {
        cv::putText(display, "CROSS", cv::Point(3, 12), cv::FONT_HERSHEY_SIMPLEX,
                    0.35, yellow, 1, cv::LINE_AA);
    }

    // 青色点是实际送入加权转向的采样（弯道修正时可能与蓝色几何中线不同）。
    const cv::Scalar cyan(255,255,0), orange(0,165,255);
    if(g_curve_control_rows>0)
        for(int row=0;row<g_curve_control_rows;row+=4)
            cv::circle(display,{static_cast<int>(std::lround(g_curve_control_col[row])),IMG_H-1-row},0,cyan,-1);
    if(g_path_diagnostics.straight_corridor)
    {
        for(int row = 8; row <= 76; row += 4)
        {
            const int cx = std::clamp(static_cast<int>(std::lround(g_last_corridor_c0 + g_last_corridor_k * (row - 40.0))), 0, IMG_W - 1);
            cv::circle(display, {cx, IMG_H - 1 - row}, 0, cyan, -1);
        }
    }
    cv::line(display,{std::clamp(turning_center,0,IMG_W-1),IMG_H-5},
                     {std::clamp(turning_center,0,IMG_W-1),IMG_H-1},cyan,1);
    if(g_path_diagnostics.obstacle_pass_side || g_path_diagnostics.obstacle_slow)
        cv::putText(display,g_path_diagnostics.obstacle_pass_side < 0 ? "PASS L" :
                    g_path_diagnostics.obstacle_pass_side > 0 ? "PASS R" : "NARROW",
                    {4,25},cv::FONT_HERSHEY_SIMPLEX,0.35,orange,1,cv::LINE_AA);
    if(g_path_diagnostics.cross_recovered)
        cv::putText(display,"H",{43,12},cv::FONT_HERSHEY_SIMPLEX,0.35,cyan,1,cv::LINE_AA);
    if(g_path_diagnostics.clipped_center_rows>0)
        cv::putText(display,"EDGE",{109,12},cv::FONT_HERSHEY_SIMPLEX,0.35,orange,1,cv::LINE_AA);

    if(g_target_ring_detected)
        cv::circle(display, cv::Point(12,12), 7, cv::Scalar(255,0,255), 2, cv::LINE_AA);

    // 底部 26px 数值诊断条：方便图传实时观察中线、偏差、阈值和斑马线/靶环状态
    cv::copyMakeBorder(display, g_overlay_frame, 0, 26, 0, 0, cv::BORDER_CONSTANT, cv::Scalar(25, 25, 25));
    char text[96];
    snprintf(text, sizeof(text), "C:%d E:%+d N:%d%s", turning_center, turning_center - IMAGE_CENTER_X,
             mid_point_num, g_target_ring_detected ? " RING" : "");
    cv::putText(g_overlay_frame, text, cv::Point(2, display.rows + 10), cv::FONT_HERSHEY_SIMPLEX,
                0.30, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
    snprintf(text, sizeof(text), "TH:%d Z:%d%s%s", binary_threshold, g_zebra_observation.detected ? 1 : 0,
             g_path_diagnostics.straight_corridor ? " STR" : "",
             mid_point_num == 0 ? (turning_center != IMAGE_CENTER_X ? " HOLD" : " NO LINE") : "");
    cv::putText(g_overlay_frame, text, cv::Point(2, display.rows + 22), cv::FONT_HERSHEY_SIMPLEX,
                0.27, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
}

const std::vector<ImagePoint> &Image_GetTargetRingCenters()
{
    return g_target_ring_centers;
}

bool Image_GetTargetRingCenter(ImagePoint *center)
{
    if(center) *center = g_target_ring_center;
    return g_target_ring_detected;
}

ImageZebraObservation Image_GetZebraObservation(void)
{
    return g_zebra_observation;
}

ImagePathDiagnostics Image_GetPathDiagnostics(void)
{
    return g_path_diagnostics;
}

bool Image_GetTargetSearchRange(int row, int *left, int *right)
{
    if(row < 0 || row >= g_target_search_rows || !g_target_search[row].observed) return false;
    if(left) *left = g_target_search[row].left;
    if(right) *right = g_target_search[row].right;
    return true;
}

/**
 * @brief 获取绘制了算法运行信息的图像。
 * @retval 带标注的 BGR 图像指针，调用者只读使用，不要手动 release。
 */
const cv::Mat *Image_GetOverlayFrame(void)
{
    return &g_overlay_frame;
}

/**
 * @brief 初始化摄像头。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int Image_Init(void)
{
    path_recovery::reset();
    g_zebra_observation = ImageZebraObservation{};
    reset_target_ring();
    reset_road_selection();
    reset_curve_tracking();
    g_lost_line_frames = 0;
    g_straight_corridor_hold = 0;
    g_last_corridor_c0 = IMAGE_CENTER_X;
    g_last_corridor_k = 0.0;
    if(Camera_Init() != 0)
    {
        return -1;
    }
    g_roi_gray.create(IMG_H, IMG_W, CV_8U);
    g_target_ring_centers.reserve(8);
    g_turning_center_f = static_cast<float>(IMAGE_CENTER_X);
    turning_center = IMAGE_CENTER_X;
    return 0;
}

/**
 * @brief 采集一帧图像并完成图像处理。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int Image_Update(void)
{
    g_zebra_observation = ImageZebraObservation{}; // 任何提前失败都不能保留旧检测。
    g_target_ring_centers.clear();
    // 采集图像
    if(Camera_ReadFrame(&g_raw_frame) != 0 || g_raw_frame.empty())
    {
        path_recovery::reset();
        reset_curve_tracking();
        return -1;
    }

    // 定义 ROI，裁剪图像
    cv::Rect roi(CAMERA_ROI_X, CAMERA_ROI_Y, CAMERA_ROI_WIDTH, CAMERA_ROI_HEIGHT);

    // 范围检查，防止越界
    if(roi.x < 0 || roi.y < 0 || roi.x + roi.width > g_raw_frame.cols || roi.y + roi.height > g_raw_frame.rows)
    {
        path_recovery::reset();
        reset_curve_tracking();
        return -1;
    }

    cv::Mat roi_image = g_raw_frame(roi);

    cv::cvtColor(roi_image, g_roi_gray, cv::COLOR_BGR2GRAY);
    uint32_t hist[256] = {};
    for(int row = 0; row < IMG_H; ++row)
    {
        image_preprocess::CopyMirroredGrayRow(g_roi_gray.ptr<uint8_t>(row), IMG[row], hist);
    }
    g_frame_otsu_threshold = image_preprocess::ComputeOtsuThreshold(hist, IMG_H * IMG_W);
    binary_threshold = g_frame_otsu_threshold;
    g_gray_frame_dirty = true;
    g_binary_frame_dirty = true;
    // 调用图像处理算法
    Search();
    // 计算控制中心
    calcTurningCenter();
    return 0;
}

/**
 * @brief 获取当前转向中心。
 * @retval 转向中心。
 */
int Image_GetTurningCenter(void)
{
    return turning_center;
}

float Image_GetTurningCenterF(void)
{
    return g_turning_center_f;
}

/**
 * @brief 获取灰度图像。
 * @retval 灰度图像指针，调用者只读使用，不要手动 delete 或 release
 */
const cv::Mat *Image_GetGrayFrame(void)
{
    if(g_gray_frame_dirty)
    {
        g_gray_frame.create(IMG_H, IMG_W, CV_8U);
        for(int row = 0; row < IMG_H; ++row)
            memcpy(g_gray_frame.ptr<uint8_t>(row), IMG[IMG_H - 1 - row], IMG_W);
        g_gray_frame_dirty = false;
    }
    return &g_gray_frame;
}

/**
 * @brief 获取二值图像。
 * @retval 二值图像指针，调用者只读使用，不要手动 delete 或 release
 */
const cv::Mat *Image_GetBinaryFrame(void)
{
    if(g_binary_frame_dirty)
    {
        g_binary_frame.create(IMG_H, IMG_W, CV_8U);
        for(int row = 0; row < IMG_H; ++row)
        {
            const auto &pixels = IMG[IMG_H - 1 - row];
            auto *dst = g_binary_frame.ptr<uint8_t>(row);
            for(int col = 0; col < IMG_W; ++col)
                dst[col] = pixels[col] > g_frame_otsu_threshold ? 255 : 0;
        }
        g_binary_frame_dirty = false;
    }
    return &g_binary_frame;
}

/**
 * @brief 释放摄像头和图像缓存。
 * @retval 无。
 */
void Image_Release(void)
{
    path_recovery::reset();
    g_zebra_observation = ImageZebraObservation{};
    reset_target_ring();
    reset_road_selection();
    reset_curve_tracking();
    g_lost_line_frames = 0;
    g_straight_corridor_hold = 0;
    g_last_corridor_c0 = IMAGE_CENTER_X;
    g_last_corridor_k = 0.0;
    g_turning_center_f = static_cast<float>(IMAGE_CENTER_X);
    turning_center = IMAGE_CENTER_X;
    Camera_Release();
    g_raw_frame.release();
    g_roi_gray.release();
    g_gray_frame.release();
    g_binary_frame.release();
    g_gray_frame_dirty = false;
    g_binary_frame_dirty = false;
    g_overlay_display.release();
    g_overlay_frame.release();
    decltype(g_target_ring_centers){}.swap(g_target_ring_centers);
}
