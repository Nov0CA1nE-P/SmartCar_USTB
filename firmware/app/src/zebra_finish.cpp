#include "zebra_finish.h"

#include <algorithm>

ZebraFinishTracker::ZebraFinishTracker(const ZebraFinishConfig &config) : config_(config)
{
    config_.confirm_frames = std::max(2u, config_.confirm_frames);
    config_.near_frames = std::max(1u, config_.near_frames);
    config_.start_leave_frames = std::max(2u, config_.start_leave_frames);
    config_.finish_leave_frames = std::max(2u, config_.finish_leave_frames);
    config_.near_row = std::clamp(config_.near_row, 0, config_.image_rows - 1);
    config_.stop_delay_ms = std::min(config_.max_stop_delay_ms, config_.stop_delay_ms);
}

bool ZebraFinishTracker::Valid(const ZebraFinishObservation &o) const
{
    if(!o.frame_valid) return false;
    if(!o.detected) return true;
    return o.near_row >= 0 && o.near_row <= o.far_row && o.far_row < config_.image_rows &&
        o.left_col >= 0 && o.left_col <= o.right_col && o.right_col < config_.image_cols &&
        o.stripe_count >= config_.min_stripes;
}

void ZebraFinishTracker::ClearRuns()
{
    hits_ = near_hits_ = misses_ = confirm_misses_ = 0;
    first_hit_ms_ = first_miss_ms_ = 0;
}

void ZebraFinishTracker::Reset()
{
    phase_ = ZebraFinishPhase::IDLE;
    has_time_ = near_seen_ = finish_seen_ = finish_event_ = stop_event_ = false;
    last_ms_ = last_near_ms_ = start_seen_ms_ = start_wait_ms_ = stop_armed_ms_ = 0;
    ClearRuns();
}

void ZebraFinishTracker::Start()
{
    Reset();
    phase_ = ZebraFinishPhase::WAIT_START_ZEBRA;
}

void ZebraFinishTracker::PromoteStartIfWaiting(std::uint64_t now_ms)
{
    if(phase_ == ZebraFinishPhase::WAIT_START_ZEBRA) {
        phase_ = ZebraFinishPhase::RUNNING;
        start_seen_ms_ = (start_wait_ms_ > 0 ? start_wait_ms_ : now_ms);
        ClearRuns();
        near_seen_ = false;
    }
}

void ZebraFinishTracker::ObserveNear(const ZebraFinishObservation &o, std::uint64_t now_ms)
{
    if(o.near_row > config_.near_row) { near_hits_ = 0; return; }
    if(near_hits_ < config_.near_frames) ++near_hits_;
    if(near_hits_ >= config_.near_frames) {
        near_seen_ = true;
        last_near_ms_ = now_ms;
    }
}

bool ZebraFinishTracker::ConfirmHit(std::uint64_t now_ms)
{
    confirm_misses_ = 0;
    if(hits_ == 0) first_hit_ms_ = now_ms;
    if(hits_ < config_.confirm_frames) ++hits_;
    return hits_ >= config_.confirm_frames && now_ms - first_hit_ms_ >= config_.confirm_ms;
}

bool ZebraFinishTracker::ConfirmLeave(std::uint64_t now_ms, bool finish)
{
    near_hits_ = 0;
    if(misses_ == 0) {
        if(!near_seen_ || now_ms - last_near_ms_ > config_.near_to_leave_ms) return false;
        first_miss_ms_ = now_ms;
    }
    const unsigned frames = finish ? config_.finish_leave_frames : config_.start_leave_frames;
    const std::uint64_t span = finish ? config_.finish_leave_ms : config_.start_leave_ms;
    if(misses_ < frames) ++misses_;
    return misses_ >= frames && now_ms - first_miss_ms_ >= span;
}

void ZebraFinishTracker::RequestStop()
{
    phase_ = ZebraFinishPhase::STOP_REQUESTED;
    stop_event_ = true;
    ClearRuns();
}

void ZebraFinishTracker::Update(const ZebraFinishObservation &o, std::uint64_t now_ms)
{
    if(phase_ == ZebraFinishPhase::IDLE || StopRequested()) return;
    if(has_time_ && now_ms == last_ms_) return;
    if(has_time_ && now_ms < last_ms_) {
        ClearRuns();
        near_seen_ = false;
        return;
    }
    const bool gap = has_time_ && now_ms - last_ms_ > config_.max_frame_gap_ms;
    has_time_ = true;
    last_ms_ = now_ms;

    // Once valid departure evidence armed the timer, camera failures must not
    // prevent the already scheduled STOP. They never create departure evidence.
    if(phase_ == ZebraFinishPhase::STOP_DELAY) {
        if(Valid(o) && o.detected) {
            // A short occlusion must not masquerade as a completed passage.
            phase_ = ZebraFinishPhase::FINISH_APPROACH;
            ClearRuns();
            near_seen_ = false;
            ObserveNear(o, now_ms);
            return;
        }
        if(now_ms - stop_armed_ms_ >= config_.stop_delay_ms) RequestStop();
        return;
    }
    if(gap) { ClearRuns(); near_seen_ = false; }
    if(!Valid(o)) { ClearRuns(); return; }

    if(phase_ == ZebraFinishPhase::WAIT_START_ZEBRA) {
        if(start_wait_ms_ == 0) start_wait_ms_ = now_ms;
        if(!o.detected) {
            if(start_wait_ms_ > 0 && now_ms - start_wait_ms_ >= config_.start_miss_fallback_ms) {
                phase_ = ZebraFinishPhase::RUNNING;
                start_seen_ms_ = start_wait_ms_;
                ClearRuns();
                near_seen_ = false;
                return;
            }
            ClearRuns(); near_seen_ = false; return;
        }
        ObserveNear(o, now_ms);
        if(ConfirmHit(now_ms)) {
            phase_ = ZebraFinishPhase::LEAVING_START;
            start_seen_ms_ = now_ms;
            ClearRuns();
        }
        return;
    }

    if(phase_ == ZebraFinishPhase::LEAVING_START || phase_ == ZebraFinishPhase::FINISH_APPROACH) {
        if(o.detected) {
            misses_ = 0;
            ObserveNear(o, now_ms);
            return;
        }
        const bool finish = phase_ == ZebraFinishPhase::FINISH_APPROACH;
        if(ConfirmLeave(now_ms, finish)) {
            ClearRuns();
            near_seen_ = false;
            if(finish) {
                phase_ = ZebraFinishPhase::STOP_DELAY;
                stop_armed_ms_ = now_ms;
                if(config_.stop_delay_ms == 0) RequestStop();
            } else {
                phase_ = ZebraFinishPhase::RUNNING;
            }
        }
        return;
    }

    if(!o.detected) {
        if(hits_ > 0 && confirm_misses_ < config_.confirm_miss_tolerance) {
            ++confirm_misses_;
            return;
        }
        ClearRuns();
        near_seen_ = false;
        return;
    }
    if(now_ms - start_seen_ms_ < config_.rearm_ms) {
        // An early reappearance is treated as the same start-line passage.
        phase_ = ZebraFinishPhase::LEAVING_START;
        near_seen_ = false;
        ClearRuns();
        ObserveNear(o, now_ms);
        return;
    }
    ObserveNear(o, now_ms);
    if(ConfirmHit(now_ms)) {
        phase_ = ZebraFinishPhase::FINISH_APPROACH;
        finish_seen_ = finish_event_ = true;
        ClearRuns();
    }
}

bool ZebraFinishTracker::ConsumeFinishEvent()
{
    const bool event = finish_event_;
    finish_event_ = false;
    return event;
}

bool ZebraFinishTracker::ConsumeStopEvent()
{
    const bool event = stop_event_;
    stop_event_ = false;
    return event;
}

const char *ZebraFinishPhaseName(ZebraFinishPhase phase)
{
    switch(phase) {
        case ZebraFinishPhase::IDLE: return "IDLE";
        case ZebraFinishPhase::WAIT_START_ZEBRA: return "WAIT_START_ZEBRA";
        case ZebraFinishPhase::LEAVING_START: return "LEAVING_START";
        case ZebraFinishPhase::RUNNING: return "RUNNING";
        case ZebraFinishPhase::FINISH_APPROACH: return "FINISH_APPROACH";
        case ZebraFinishPhase::STOP_DELAY: return "STOP_DELAY";
        case ZebraFinishPhase::STOP_REQUESTED: return "STOP_REQUESTED";
    }
    return "UNKNOWN";
}
