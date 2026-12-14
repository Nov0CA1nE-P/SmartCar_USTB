#ifndef APP_RING_TRACKER_H
#define APP_RING_TRACKER_H

#include <cstdint>
#include <vector>

#include "image.h"

struct RingStopConfig {
    static constexpr int kMinTriggerRow = 0;
    static constexpr int kMaxTriggerRow = MAX_VIDEO_LINE - 1;
    static constexpr std::uint64_t kMinHoldMs = 200;
    static constexpr std::uint64_t kMaxHoldMs = 3000;

    // 只有当追踪到的圆环中心行号 <= max_trigger_row（row=0 最靠近车头）时才触发本次停车。
    // 默认 96 表示整幅画面检出即停（与队友基线一致）；若实车停得太靠前（超前 1m），可减小该值。
    int max_trigger_row = kMaxTriggerRow;
    std::uint64_t hold_ms = 1000;
    // 起步后同环防重冷却时间（ms）：两环相距数米，2500ms 内禁止再次触发停车，彻底根治同环二次误停
    std::uint64_t cooldown_ms = 2500;
};

enum class RingStopEvent : uint8_t {
    None = 0,
    RingStop,
    RingResume
};

struct RingUpdateResult {
    RingStopEvent event = RingStopEvent::None;
    // 仅在 event == RingStop 时有效，从 1 开始递增（对应 model_image_1.jpg、model_image_2.jpg）。
    std::uint32_t ring_index = 0;
    ImagePoint trigger_center{-1, -1};
};

class RingStopTracker {
public:
    explicit RingStopTracker(const RingStopConfig &config = RingStopConfig{});

    void Reset();
    void SetConfig(const RingStopConfig &config);
    RingStopConfig GetConfig() const { return config_; }
    bool IsHolding() const { return holding_; }
    bool IsInCooldown(std::uint64_t now_ms) const;
    std::uint32_t GetStopCount() const { return stop_count_; }

    RingUpdateResult Update(bool frame_valid,
                            const std::vector<ImagePoint> &centers,
                            std::uint64_t now_ms,
                            bool allow_new_stops,
                            bool ready_to_resume = true);

private:
    struct Track {
        ImagePoint center{-1, -1};
        unsigned missed_frames = 0;
        std::uint64_t missing_ms = 0;
        bool stop_triggered = false;
    };

    void TrackCenters(const std::vector<ImagePoint> &centers, std::uint64_t elapsed);

    RingStopConfig config_{};
    std::vector<Track> tracks_;
    unsigned pending_stops_ = 0;
    ImagePoint pending_center_{-1, -1};
    bool holding_ = false;
    std::uint64_t stop_ms_ = 0;
    bool has_resumed_ = false;
    std::uint64_t resume_ms_ = 0;
    std::uint64_t previous_ms_ = 0;
    bool previous_frame_valid_ = false;
    std::uint32_t stop_count_ = 0;
};

#endif /* APP_RING_TRACKER_H */
