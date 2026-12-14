#ifndef APP_TELEMETRY_RING_H
#define APP_TELEMETRY_RING_H

#include <atomic>
#include <limits>
#include <stddef.h>
#include <stdint.h>
#include <type_traits>

enum TelemetryFlag : uint8_t {
    TEL_DRIVE = 1u << 0,
    TEL_MODE_OPEN = 1u << 1,
    TEL_RING_HOLD = 1u << 2,
    TEL_OBSTACLE_SLOW = 1u << 3,
    TEL_BRAKING = 1u << 4,
    TEL_STRAIGHT_CORRIDOR = 1u << 5,
    TEL_SHUTDOWN = 1u << 6,
};

enum TelemetryEncoderFlag : uint8_t {
    TEL_VALID_L = 1u << 0,
    TEL_VALID_R = 1u << 1,
    TEL_READY_L = 1u << 2,
    TEL_READY_R = 1u << 3,
    TEL_STALLED_L = 1u << 4,
    TEL_STALLED_R = 1u << 5,
};

/** AICRTEL1, version 1, little-endian. exec_us describes the previous callback. */
struct alignas(8) TelemetryRecord {
    uint64_t timestamp_us;
    uint32_t tick_seq, period_us, exec_us;
    float center, pid_output;
    int32_t pulse;
    uint32_t full_l, full_r, low_l, low_r, ctrl_l, ctrl_r;
    int32_t dir_l, dir_r;
    float enc_l, enc_r, ref_l, ref_r;
    int32_t pwm_l, pwm_r;
    float raw_l, raw_r, dist_l, dist_r, far_curve_error;
    uint32_t frame_id;
    float far_res, min_clr, slope, raw_center, target_col, out_center;
    double error;
    uint8_t flags, corridor_state, reject, obs_rows, far_rows;
    uint8_t fresh_cnt, held_cnt, off_cnt, encoder_flags;
    uint8_t reserved[7];
};

struct alignas(8) TelemetryFileHeader {
    char magic[8];
    uint32_t version, record_size;
    uint64_t drops, reserved;
};

static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559 &&
              sizeof(double) == 8 && std::numeric_limits<double>::is_iec559, "Telemetry requires IEEE-754");
static_assert(sizeof(TelemetryRecord) == 160 && offsetof(TelemetryRecord, error) == 136 &&
              offsetof(TelemetryRecord, flags) == 144 && std::is_trivially_copyable<TelemetryRecord>::value,
              "Telemetry record layout must match the decoder");
static_assert(sizeof(TelemetryFileHeader) == 32 && offsetof(TelemetryFileHeader, drops) == 16,
              "Telemetry header layout must match the decoder");
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Telemetry file format is little-endian");
#endif

class TelemetryRing {
public:
    static constexpr uint32_t kCapacity = 2048;
    static_assert((kCapacity & (kCapacity - 1u)) == 0u, "Ring capacity must be a power of two");
    static_assert(std::atomic<uint32_t>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free,
                  "Ring counters must be lock-free");

    bool Push(const TelemetryRecord &record)
    {
        const uint32_t head = head_.load(std::memory_order_relaxed);
        if (head - tail_.load(std::memory_order_acquire) == kCapacity) {
            drops_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        records_[head & (kCapacity - 1u)] = record;
        head_.store(head + 1u, std::memory_order_release);
        return true;
    }

    bool Pop(TelemetryRecord &record)
    {
        const uint32_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) return false;
        record = records_[tail & (kCapacity - 1u)];
        tail_.store(tail + 1u, std::memory_order_release);
        return true;
    }

    uint64_t Dropped() const { return drops_.load(std::memory_order_relaxed); }

    /** Reset only when both producer and consumer are stopped. */
    void Reset()
    {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_relaxed);
        drops_.store(0, std::memory_order_relaxed);
    }

private:
    alignas(64) std::atomic<uint32_t> head_{0};
    alignas(64) std::atomic<uint32_t> tail_{0};
    alignas(64) std::atomic<uint64_t> drops_{0};
    alignas(64) TelemetryRecord records_[kCapacity];
};

/** Start before the producer; false means binary capture could not be opened. */
bool Telemetry_Start(const char *bin_path = nullptr);
/** Stop only after the producer is quiescent. Drains the queue and joins. */
void Telemetry_Stop();
bool Telemetry_Push(const TelemetryRecord &record);

#endif
