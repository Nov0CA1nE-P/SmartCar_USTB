#ifndef APP_START_BUTTON_H
#define APP_START_BUTTON_H

#include <atomic>
#include <stdint.h>

enum class StartButtonEvent { None, Queued, Started, Cancelled };

// This board's ZF GPIO driver fills the byte but returns 0 on successful read.
// Accept that convention and normal 1-byte reads; an untouched 0xff sentinel,
// an error, or an invalid byte must never be interpreted as a press.
inline int DecodeStartButtonRead(long count, unsigned char value)
{
    if(count < 0 || count > 1) return -1;
    if(value == 0 || value == '0') return 0;
    if(value == 1 || value == '1') return 1;
    return -1;
}

// Update is called by the main loop only. SetRunning may also be called by
// the communication thread or signal handler; it only uses lock-free atomics.
class StartButtonController {
public:
    static_assert(std::atomic<uint32_t>::is_always_lock_free,
                  "Run-state arbitration must be lock-free");

    void SetRunning(bool running)
    {
        uint32_t previous = state_.load();
        uint32_t next;
        do {
            // Each command invalidates every earlier delayed key request.
            next = ((previous & ~kFlags) + 4u) | (running ? kRunning : 0u);
        } while (!state_.compare_exchange_weak(previous, next));
    }

    bool IsRunning() const { return (state_.load() & kRunning) != 0; }
    bool IsPending() const { return (state_.load() & kPending) != 0; }

    uint32_t RunToken() const { return state_.load(); }
    static bool IsRunningToken(uint32_t token) { return (token & kRunning) != 0; }

    bool StopIfUnchanged(uint32_t token)
    {
        if (!IsRunningToken(token)) return false;
        const uint32_t stopped = (token & ~kFlags) + 4u;
        return state_.compare_exchange_strong(token, stopped);
    }

    StartButtonEvent Update(int level, uint64_t now_ms)
    {
        const uint32_t observed = state_.load();
        const uint32_t generation = observed & ~kFlags;
        if (generation != command_generation_) {
            command_generation_ = generation;
            pending_token_ = 0;
            ResetInput(); // A command requires a fresh, debounced release.
        }

        if (level != 0 && level != 1) {
            ResetInput();
            pending_token_ = 0;
            uint32_t expected = observed;
            if ((observed & kPending) &&
                state_.compare_exchange_strong(expected, observed & ~kPending)) {
                return StartButtonEvent::Cancelled;
            }
            return StartButtonEvent::None;
        }

        if (candidate_ != level) {
            candidate_ = level;
            candidate_since_ = now_ms;
        }
        if (stable_ != candidate_ && now_ms - candidate_since_ >= 30u) {
            stable_ = candidate_;
            if (stable_ == 1) {
                released_ = true;
            } else {
                const bool fresh_press = released_;
                released_ = false;
                if (fresh_press && (observed & kFlags) == 0u) {
                    uint32_t expected = observed;
                    const uint32_t pending = observed | kPending;
                    if (state_.compare_exchange_strong(expected, pending)) {
                        pending_token_ = pending;
                        deadline_ = now_ms + 2000u;
                        return StartButtonEvent::Queued;
                    }
                }
            }
        }

        if ((pending_token_ & kPending) && now_ms >= deadline_) {
            uint32_t expected = pending_token_;
            const uint32_t running = (pending_token_ & ~kPending) | kRunning;
            pending_token_ = 0;
            // Checking the pending request and starting are ONE atomic change.
            // STOP before this CAS invalidates it; STOP after it clears running.
            if (state_.compare_exchange_strong(expected, running)) {
                return StartButtonEvent::Started;
            }
        }
        return StartButtonEvent::None;
    }

private:
    void ResetInput()
    {
        candidate_ = stable_ = -1;
        released_ = false;
    }

    static constexpr uint32_t kRunning = 1u;
    static constexpr uint32_t kPending = 2u;
    static constexpr uint32_t kFlags = kRunning | kPending;
    std::atomic<uint32_t> state_{0};
    uint32_t command_generation_ = 0;
    uint32_t pending_token_ = 0;
    uint64_t candidate_since_ = 0;
    uint64_t deadline_ = 0;
    int candidate_ = -1;
    int stable_ = -1;
    bool released_ = false;
};

#endif
