#include "ring_tracker.h"

#include <algorithm>
#include <cstdlib>

namespace {

RingStopConfig ClampConfig(RingStopConfig cfg)
{
    cfg.max_trigger_row = std::clamp(cfg.max_trigger_row,
                                     RingStopConfig::kMinTriggerRow,
                                     RingStopConfig::kMaxTriggerRow);
    cfg.hold_ms = std::clamp(cfg.hold_ms,
                             RingStopConfig::kMinHoldMs,
                             RingStopConfig::kMaxHoldMs);
    return cfg;
}

} // namespace

RingStopTracker::RingStopTracker(const RingStopConfig &config)
    : config_(ClampConfig(config))
{
}

void RingStopTracker::Reset()
{
    tracks_.clear();
    pending_stops_ = 0;
    pending_center_ = {-1, -1};
    holding_ = false;
    stop_ms_ = 0;
    has_resumed_ = false;
    resume_ms_ = 0;
    previous_ms_ = 0;
    previous_frame_valid_ = false;
    stop_count_ = 0;
}

void RingStopTracker::SetConfig(const RingStopConfig &config)
{
    config_ = ClampConfig(config);
}

bool RingStopTracker::IsInCooldown(std::uint64_t now_ms) const
{
    return has_resumed_ && now_ms >= resume_ms_ && (now_ms - resume_ms_ < config_.cooldown_ms);
}

void RingStopTracker::TrackCenters(const std::vector<ImagePoint> &centers, std::uint64_t elapsed)
{
    // Rows decrease as a ring approaches. Prefer the closest feasible pair
    // across the entire frame, so contour enumeration order cannot swap rings.
    struct Match {
        int distance;
        size_t track;
        size_t detection;
    };
    std::vector<Match> matches;
    for (size_t t = 0; t < tracks_.size(); ++t) {
        const auto &old = tracks_[t];
        for (size_t d = 0; d < centers.size(); ++d) {
            const int dr = centers[d].x - old.center.x;
            const int dc = centers[d].y - old.center.y;
            const int extra = static_cast<int>(std::min(old.missed_frames, 4u));
            if (dr >= -16 - 5 * extra && dr <= 7 && std::abs(dc) <= 15 + 3 * extra) {
                matches.push_back({dr * dr + dc * dc, t, d});
            }
        }
    }
    std::sort(matches.begin(), matches.end(), [](const Match &a, const Match &b) {
        return a.distance < b.distance;
    });

    std::vector<bool> used_track(tracks_.size(), false);
    std::vector<bool> used_detection(centers.size(), false);
    for (const auto &m : matches) {
        if (used_track[m.track] || used_detection[m.detection]) continue;
        used_track[m.track] = used_detection[m.detection] = true;
        tracks_[m.track].center = centers[m.detection];
        tracks_[m.track].missed_frames = 0;
        tracks_[m.track].missing_ms = 0;
    }

    for (size_t t = 0; t < tracks_.size(); ++t) {
        if (!used_track[t] && !holding_) {
            ++tracks_[t].missed_frames;
            tracks_[t].missing_ms += elapsed;
        }
    }

    tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
        [](const Track &t) {
            return t.missed_frames >= 5 && t.missing_ms >= (t.center.x <= 20 ? 400u : 1500u);
        }), tracks_.end());

    for (size_t d = 0; d < centers.size(); ++d) {
        if (!used_detection[d]) {
            Track added;
            added.center = centers[d];
            tracks_.push_back(added);
        }
    }

    for (auto &t : tracks_) {
        if (!t.stop_triggered && t.missed_frames == 0 && t.center.x <= config_.max_trigger_row) {
            t.stop_triggered = true;
            ++pending_stops_;
            pending_center_ = t.center;
        }
    }
}

RingUpdateResult RingStopTracker::Update(bool frame_valid,
                                         const std::vector<ImagePoint> &centers,
                                         std::uint64_t now_ms,
                                         bool allow_new_stops,
                                         bool ready_to_resume)
{
    RingUpdateResult result;
    const bool time_ok = previous_frame_valid_ && now_ms >= previous_ms_;
    const std::uint64_t gap = time_ok ? (now_ms - previous_ms_) : 0;
    const std::uint64_t elapsed = (time_ok && gap <= 250u) ? gap : 0;
    previous_ms_ = now_ms;
    previous_frame_valid_ = frame_valid;

    if (!frame_valid) {
        return result;
    }
    if (holding_) {
        const std::uint64_t hold_elapsed_ms = (now_ms >= stop_ms_) ? (now_ms - stop_ms_) : 0u;
        const std::uint64_t max_hold_ms =
            std::max<std::uint64_t>(static_cast<std::uint64_t>(config_.hold_ms) + 1500u, 3000u);
        if ((hold_elapsed_ms >= config_.hold_ms && ready_to_resume) ||
            hold_elapsed_ms >= max_hold_ms) {
            holding_ = false;
            tracks_.clear();
            pending_stops_ = 0;
            has_resumed_ = true;
            resume_ms_ = now_ms;
            result.event = RingStopEvent::RingResume;
        }
        return result;
    }
    if (has_resumed_) {
        if (now_ms >= resume_ms_ && now_ms - resume_ms_ < config_.cooldown_ms) {
            return result; // 同环起步冷却期内忽略残留视野，防止同一圆环二次停车
        }
        has_resumed_ = false;
    }
    if (allow_new_stops) {
        TrackCenters(centers, elapsed);
    }
    if (allow_new_stops && pending_stops_ > 0) {
        --pending_stops_;
        holding_ = true;
        stop_ms_ = now_ms;
        ++stop_count_;
        result.event = RingStopEvent::RingStop;
        result.ring_index = stop_count_;
        result.trigger_center = pending_center_;
        return result;
    }
    return result;
}
