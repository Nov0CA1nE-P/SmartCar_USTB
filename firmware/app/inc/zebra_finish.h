#ifndef APP_ZEBRA_FINISH_H
#define APP_ZEBRA_FINISH_H

#include <cstdint>

// Image coordinates: row 0 is the bottom; values are pixels, not metres.
struct ZebraFinishObservation {
    bool frame_valid = false;
    bool detected = false;
    int near_row = -1;
    int far_row = -1;
    int left_col = -1;
    int right_col = -1;
    unsigned stripe_count = 0;
};

enum class ZebraFinishPhase {
    IDLE, WAIT_START_ZEBRA, LEAVING_START, RUNNING,
    FINISH_APPROACH, STOP_DELAY, STOP_REQUESTED
};

struct ZebraFinishConfig {
    static constexpr int image_rows = 97;
    static constexpr int image_cols = 160;
    static constexpr unsigned min_stripes = 4;
    static constexpr std::uint64_t max_stop_delay_ms = 5000;
    unsigned confirm_frames = 3;          // Consecutive valid detections.
    unsigned confirm_miss_tolerance = 1;  // Tolerate 1 motion-blurred miss while confirming finish zebra.
    std::uint64_t confirm_ms = 30;        // Minimum detection span, ms.
    unsigned near_frames = 1;             // High-speed 610/650 crosses bottom rows in 1-2 frames.
    int near_row = 20;                    // Bottom ~20% of image; avoids missing fast finish passage.
    unsigned start_leave_frames = 5;
    std::uint64_t start_leave_ms = 600;   // Start-line duplicate suppression only.
    unsigned finish_leave_frames = 2;
    std::uint64_t finish_leave_ms = 25;   // Valid absent-frame span before timer.
    std::uint64_t start_miss_fallback_ms = 3500;
    std::uint64_t max_frame_gap_ms = 250;
    std::uint64_t near_to_leave_ms = 250; // Maximum age of near evidence at first miss.
    std::uint64_t rearm_ms = 2000;        // Duplicate guard, NOT a lap duration.
    std::uint64_t stop_delay_ms = 0;    // UNCALIBRATED TRIAL VALUE, NOT 1.5 metres.
};

// Owned by the main loop. No hardware I/O, encoder, camera or wall-clock access.
class ZebraFinishTracker {
public:
    explicit ZebraFinishTracker(const ZebraFinishConfig &config = ZebraFinishConfig{});
    void Start();
    void Reset();
    void PromoteStartIfWaiting(std::uint64_t now_ms);
    void Update(const ZebraFinishObservation &observation, std::uint64_t now_ms);
    ZebraFinishPhase GetPhase() const { return phase_; }
    bool FinishSeen() const { return finish_seen_; }
    bool StopRequested() const { return phase_ == ZebraFinishPhase::STOP_REQUESTED; }
    // Events remain pending until read once; Start/Reset clear them.
    bool ConsumeFinishEvent();
    bool ConsumeStopEvent();
private:
    bool Valid(const ZebraFinishObservation &observation) const;
    void ClearRuns();
    void ObserveNear(const ZebraFinishObservation &observation, std::uint64_t now_ms);
    bool ConfirmHit(std::uint64_t now_ms);
    bool ConfirmLeave(std::uint64_t now_ms, bool finish);
    void RequestStop();
    ZebraFinishConfig config_;
    ZebraFinishPhase phase_ = ZebraFinishPhase::IDLE;
    bool has_time_ = false, near_seen_ = false, finish_seen_ = false;
    bool finish_event_ = false, stop_event_ = false;
    unsigned hits_ = 0, near_hits_ = 0, misses_ = 0, confirm_misses_ = 0;
    std::uint64_t last_ms_ = 0, first_hit_ms_ = 0, first_miss_ms_ = 0;
    std::uint64_t last_near_ms_ = 0, start_seen_ms_ = 0, start_wait_ms_ = 0, stop_armed_ms_ = 0;
};

const char *ZebraFinishPhaseName(ZebraFinishPhase phase);

#endif
