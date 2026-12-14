#ifndef APP_ROI_RECORDER_H
#define APP_ROI_RECORDER_H

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

constexpr uint8_t ROI_FLAG_ZEBRA_DETECTED = 1u << 0;
constexpr uint8_t ROI_FLAG_RING_DETECTED = 1u << 1;
constexpr uint8_t ROI_FLAG_OBSTACLE_SLOW = 1u << 2;
constexpr uint8_t ROI_FLAG_STRAIGHT_CORRIDOR = 1u << 3;
constexpr uint8_t ROI_FLAG_FRAME_VALID = 1u << 4;

/** AICRROI1, version 1, little-endian, followed by raw [height x width] grayscale ROI bytes. */
struct alignas(8) RoiFileHeader {
    char magic[8];
    uint32_t version;
    uint16_t width;
    uint16_t height;
    uint32_t frame_header_size;
    uint32_t frame_pixel_bytes;
    uint64_t drops;
};

struct alignas(8) RoiFrameHeader {
    uint64_t timestamp_us;
    uint32_t frame_id;
    uint8_t binary_threshold;
    uint8_t corridor_state;
    uint8_t corridor_reject;
    uint8_t flags;
    float turning_center_f;
    float far_curve_error;
    int16_t ring_row;
    int16_t ring_col;
    int16_t zebra_near_row;
    uint16_t reserved;
};

static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559,
              "ROI recorder requires IEEE-754 float");
static_assert(sizeof(RoiFileHeader) == 32 && offsetof(RoiFileHeader, drops) == 24 &&
              std::is_trivially_copyable<RoiFileHeader>::value,
              "RoiFileHeader layout must be 32 bytes");
static_assert(sizeof(RoiFrameHeader) == 32 && offsetof(RoiFrameHeader, turning_center_f) == 16 &&
              offsetof(RoiFrameHeader, ring_row) == 24 &&
              std::is_trivially_copyable<RoiFrameHeader>::value,
              "RoiFrameHeader layout must be 32 bytes");
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "ROI recording format is little-endian");
#endif

constexpr uint16_t ROI_RECORDER_WIDTH = 160u;
constexpr uint16_t ROI_RECORDER_HEIGHT = 97u;
constexpr size_t ROI_RECORDER_PIXEL_BYTES = static_cast<size_t>(ROI_RECORDER_WIDTH) * ROI_RECORDER_HEIGHT;
constexpr size_t ROI_RECORDER_DEFAULT_MAX_BYTES = 32u * 1024u * 1024u;

bool RoiRecorder_Start(const char *path = nullptr, size_t max_bytes = ROI_RECORDER_DEFAULT_MAX_BYTES);
void RoiRecorder_Stop(void);
bool RoiRecorder_IsActive(void);
bool RoiRecorder_Push(const RoiFrameHeader &header, const uint8_t *pixels, size_t pixel_bytes);
uint64_t RoiRecorder_Dropped(void);
uint64_t RoiRecorder_WrittenFrames(void);
bool RoiRecorder_HandleCommand(const char *text, char *reply, size_t reply_size, bool busy);

#endif /* APP_ROI_RECORDER_H */
