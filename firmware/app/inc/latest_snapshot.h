#ifndef APP_LATEST_SNAPSHOT_H
#define APP_LATEST_SNAPSHOT_H

#include <atomic>
#include <stdint.h>
#include <type_traits>

/** Single reader, single writer (or externally serialized writers).
 * The exchange hands off the slot and orders access in both directions.
 */
template <class T>
class LatestSnapshot {
public:
    static_assert(std::is_trivially_copyable<T>::value, "Snapshot payload must be trivially copyable");
    static_assert(std::atomic<uint32_t>::is_always_lock_free, "Snapshot index must be lock-free");

    explicit LatestSnapshot(const T &initial) : slots_{initial, initial, initial} {}

    void Publish(const T &value)
    {
        slots_[back_] = value;
        back_ = middle_.exchange(back_ | kDirty, std::memory_order_acq_rel) & kIndexMask;
    }

    T Read()
    {
        if (middle_.load(std::memory_order_acquire) & kDirty) {
            front_ = middle_.exchange(front_, std::memory_order_acq_rel) & kIndexMask;
        }
        return slots_[front_];
    }

private:
    static constexpr uint32_t kDirty = 4u;
    static constexpr uint32_t kIndexMask = 3u;
    T slots_[3];
    std::atomic<uint32_t> middle_{1};
    uint32_t front_ = 0;
    uint32_t back_ = 2;
};

#endif
