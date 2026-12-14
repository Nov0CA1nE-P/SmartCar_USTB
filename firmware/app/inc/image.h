#ifndef APP_IMAGE_H
#define APP_IMAGE_H

#include <stdint.h>
#include <vector>
#include "board_config.h"

#include <opencv2/core.hpp>

#define MAX_VIDEO_POINT         160     // 图像宽度
#define MAX_VIDEO_LINE          97      // 实际用于算法的图像高度
#define MAX_EDGE_POINT_NUM      127     // 左右边沿数组最大长度
#define MAX_MID_POINT_NUM       127     // 中线点数组最大长度
#define MAX_WHITE_BLOCK_NUM     10      // 每一行最多统计的白块数量
#define TURNING_CALC_HEIGHT     50      // 计算转向中心时使用的最大行号

/**
 * @brief 图像点结构
 */
typedef struct {
    int16_t x;   // 行号，0 为图像最下面一行
    int16_t y;   // 列号，0 为图像最左边
} ImagePoint;

// 当前帧的独立斑马线观测；row=0 在图像底部，near_row <= far_row。
// frame_valid=false 表示采集失败/尚无帧，不等于有效帧中未检出。
struct ImageZebraObservation {
    bool frame_valid = false;
    bool detected = false;
    int16_t near_row = -1;
    int16_t far_row = -1;
    int16_t left_col = -1;
    int16_t right_col = -1;
    uint8_t stripe_count = 0; // 最可靠行的有效黑条数，不是经过次数。
};

// 图像内部的十字通过阶段；不代表发车/停车状态。
enum class ImageCrossPhase : uint8_t { None, Approach, Inside, Exit };
// 直走廊拉直逐帧状态与拒绝原因（纯诊断只读字段，不影响任何控制逻辑）
enum class CorridorState : uint8_t { Off = 0, Fresh = 1, Held = 2 };
enum class CorridorReject : uint8_t {
    Ok = 0,
    NotPlainRoad = 1,
    EdgeNumLow = 2,
    ObsOrFarLow = 3,
    FarCountLow = 4,
    FarResHigh = 5,
    SlopeOrC0High = 6,
    HardOutside = 7,
    SafeRowsLow = 8,
    ClearanceLow = 9,
    NoLine = 10,
    Confirming = 11
};

struct ImagePathDiagnostics {
    int8_t obstacle_pass_side = 0; // -1 left, +1 right, 0 ordinary path
    bool obstacle_slow = false;    // confirmed narrow or uncertain clearance
    int16_t obstacle_near_row = -1;
    ImageCrossPhase cross_phase = ImageCrossPhase::None;
    bool cross_observed = false; // 本帧原几何检测器命中
    bool cross_recovered = false; // 用历史匹配、本帧远端证据重新补线
    uint8_t clipped_center_rows = 0; // 本帧单边缺失修正的行数
    uint8_t width_age_frames = 0; // 路宽观测年龄，单位：成功处理帧
    bool straight_corridor = false; // 存在贯穿直走廊（直道或可拉直小 S 弯）
    float far_curve_error = 0.0f;   // 远端前瞻行（row 52~76）相对中心 80 的横向偏折量（像素）
    // 以下为 W4-diag 只读诊断字段
    CorridorState corridor_state = CorridorState::Off;
    CorridorReject corridor_reject = CorridorReject::Ok;
    uint8_t corridor_obs_rows = 0;
    uint8_t corridor_far_rows = 0;
    float corridor_raw_center = 80.0f;
    float corridor_target_col = -1.0f;
    float corridor_out_center = 80.0f;
    float corridor_slope = 0.0f;
    float corridor_far_res = -1.0f;
    float corridor_min_clr = -1.0f;
};

extern uint8_t g_VideoImageData[MAX_VIDEO_LINE][MAX_VIDEO_POINT];
extern uint8_t binary_threshold;
extern int edge_num_l;
extern ImagePoint edge_l[MAX_EDGE_POINT_NUM];
extern int edge_num_r;
extern ImagePoint edge_r[MAX_EDGE_POINT_NUM];
extern int mid_point_num;
extern ImagePoint mid_points[MAX_MID_POINT_NUM];
extern int turning_center;

void Search(void);
void calcTurningCenter(void);
int Image_Init(void);
void Image_SetRingDetectionEnabled(bool enabled);
int Image_Update(void);
int Image_GetTurningCenter(void);
float Image_GetTurningCenterF(void);
const cv::Mat *Image_GetGrayFrame(void);
const cv::Mat *Image_GetBinaryFrame(void);
void Image_DrawOverlay(void);
const cv::Mat *Image_GetOverlayFrame(void);
// 仅表示当前帧；失败时 center 写为 {-1,-1}。ImagePoint 仍使用自下而上的行号。
bool Image_GetTargetRingCenter(ImagePoint *center);
// Main-loop view, valid until the next frame or reset.
const std::vector<ImagePoint> &Image_GetTargetRingCenters();
// 靶环专用、已观测的主赛道外边界；预测或无效行返回 false。
bool Image_GetTargetSearchRange(int row, int *left, int *right);
ImageZebraObservation Image_GetZebraObservation(void);
ImagePathDiagnostics Image_GetPathDiagnostics(void);
void Image_Release(void);

#endif /* APP_IMAGE_H */
