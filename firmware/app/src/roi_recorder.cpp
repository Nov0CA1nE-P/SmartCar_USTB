#include "roi_recorder.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace {

constexpr uint32_t kRingCapacity = 64u;
static_assert((kRingCapacity & (kRingCapacity - 1u)) == 0u, "Ring capacity must be a power of two");
static_assert(std::atomic<uint32_t>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free,
              "ROI recorder atomics must be lock-free");

struct RoiSlot {
    RoiFrameHeader header{};
    uint8_t pixels[ROI_RECORDER_PIXEL_BYTES]{};
};

struct RoiRingStorage {
    alignas(64) std::atomic<uint32_t> head{0};
    alignas(64) std::atomic<uint32_t> tail{0};
    alignas(64) std::atomic<uint64_t> drops{0};
    alignas(64) std::atomic<uint64_t> written_frames{0};
    alignas(64) std::atomic<bool> cap_reached{false};
    std::unique_ptr<RoiSlot[]> slots{new RoiSlot[kRingCapacity]};
};

std::mutex g_lifecycle_mutex;
std::unique_ptr<RoiRingStorage> g_storage;
std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_push_inflight{0};
std::atomic<uint64_t> g_last_drops{0};
std::atomic<uint64_t> g_last_written_frames{0};
std::thread g_writer_thread;

std::string_view TrimSv(std::string_view text)
{
    constexpr auto ws = " \t\r\n";
    const auto first = text.find_first_not_of(ws);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(ws) - first + 1);
}

bool WriteAll(int fd, const void *data, size_t length, off_t offset = -1)
{
    const auto *bytes = static_cast<const unsigned char *>(data);
    while (length > 0) {
        const ssize_t written = offset < 0 ? write(fd, bytes, length) : pwrite(fd, bytes, length, offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        bytes += written;
        length -= static_cast<size_t>(written);
        if (offset >= 0) offset += written;
    }
    return true;
}

int OpenRecordingFile(const char *path)
{
    const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) return -1;
    struct stat status{};
    const RoiFileHeader header{
        {'A', 'I', 'C', 'R', 'R', 'O', 'I', '1'},
        1u,
        ROI_RECORDER_WIDTH,
        ROI_RECORDER_HEIGHT,
        static_cast<uint32_t>(sizeof(RoiFrameHeader)),
        static_cast<uint32_t>(ROI_RECORDER_PIXEL_BYTES),
        0u
    };
    if (fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_uid == geteuid() &&
        status.st_nlink == 1 && ftruncate(fd, 0) == 0 && WriteAll(fd, &header, sizeof(header))) {
        return fd;
    }
    close(fd);
    return -1;
}

void ReportWriteFailure(int &fd)
{
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
    fputs("ROI recorder stopped: write failed\n", stderr);
}

bool DrainStorage(int &fd, RoiRingStorage &storage, size_t max_bytes, size_t &bytes_written, uint64_t &flushed_drops)
{
    constexpr size_t kFrameRecordBytes = sizeof(RoiFrameHeader) + ROI_RECORDER_PIXEL_BYTES;
    bool drained_any = false;
    for (uint32_t processed = 0; processed < kRingCapacity; ++processed) {
        const uint32_t tail = storage.tail.load(std::memory_order_relaxed);
        if (tail == storage.head.load(std::memory_order_acquire)) break;
        drained_any = true;
        const RoiSlot &slot = storage.slots[tail & (kRingCapacity - 1u)];
        if (fd >= 0) {
            if (bytes_written + kFrameRecordBytes > max_bytes) {
                storage.cap_reached.store(true, std::memory_order_release);
                storage.drops.fetch_add(1u, std::memory_order_relaxed);
            } else if (WriteAll(fd, &slot.header, sizeof(slot.header)) &&
                       WriteAll(fd, slot.pixels, ROI_RECORDER_PIXEL_BYTES)) {
                bytes_written += kFrameRecordBytes;
                storage.written_frames.fetch_add(1u, std::memory_order_relaxed);
            } else {
                ReportWriteFailure(fd);
                storage.drops.fetch_add(1u, std::memory_order_relaxed);
            }
        } else {
            storage.drops.fetch_add(1u, std::memory_order_relaxed);
        }
        storage.tail.store(tail + 1u, std::memory_order_release);
    }

    const uint64_t drops = storage.drops.load(std::memory_order_relaxed);
    if (fd >= 0 && flushed_drops != drops) {
        if (WriteAll(fd, &drops, sizeof(drops), offsetof(RoiFileHeader, drops))) {
            flushed_drops = drops;
        } else {
            ReportWriteFailure(fd);
        }
    }
    return drained_any;
}

void WriterLoop(int fd, RoiRingStorage *storage, size_t max_bytes)
{
    (void)setpriority(PRIO_PROCESS, 0, 10);
    size_t bytes_written = sizeof(RoiFileHeader);
    uint64_t flushed_drops = 0u;
    while (g_active.load(std::memory_order_acquire)) {
        const bool drained = DrainStorage(fd, *storage, max_bytes, bytes_written, flushed_drops);
        std::this_thread::sleep_for(std::chrono::milliseconds(drained ? 1 : 10));
    }
    DrainStorage(fd, *storage, max_bytes, bytes_written, flushed_drops);
    if (fd >= 0) close(fd);
}

void StopLocked()
{
    g_active.store(false, std::memory_order_release);
    while (g_push_inflight.load(std::memory_order_acquire) != 0u) {
        std::this_thread::yield();
    }
    if (g_writer_thread.joinable()) g_writer_thread.join();
    if (g_storage) {
        g_last_drops.store(g_storage->drops.load(std::memory_order_relaxed), std::memory_order_relaxed);
        g_last_written_frames.store(g_storage->written_frames.load(std::memory_order_relaxed), std::memory_order_relaxed);
        g_storage.reset();
    }
}

} // namespace

bool RoiRecorder_Start(const char *path, size_t max_bytes)
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (g_active.load(std::memory_order_relaxed) || g_writer_thread.joinable()) {
        return false;
    }
    if (max_bytes < sizeof(RoiFileHeader)) {
        return false;
    }
    if (path == nullptr || path[0] == '\0') {
        path = std::getenv("AICAR_REC_PATH");
        if (path == nullptr || path[0] == '\0') {
            path = "/tmp/aicar_frames.bin";
        }
    }

    const int fd = OpenRecordingFile(path);
    if (fd < 0) {
        return false;
    }

    std::unique_ptr<RoiRingStorage> storage;
    try {
        storage.reset(new RoiRingStorage());
    } catch (const std::exception &) {
        close(fd);
        return false;
    }

    g_last_drops.store(0u, std::memory_order_relaxed);
    g_last_written_frames.store(0u, std::memory_order_relaxed);
    g_storage = std::move(storage);
    g_active.store(true, std::memory_order_release);
    try {
        g_writer_thread = std::thread(WriterLoop, fd, g_storage.get(), max_bytes);
    } catch (const std::exception &) {
        g_active.store(false, std::memory_order_release);
        g_storage.reset();
        close(fd);
        return false;
    }
    return true;
}

void RoiRecorder_Stop(void)
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    StopLocked();
}

bool RoiRecorder_IsActive(void)
{
    return g_active.load(std::memory_order_acquire);
}

bool RoiRecorder_Push(const RoiFrameHeader &header, const uint8_t *pixels, size_t pixel_bytes)
{
    if (pixels == nullptr || pixel_bytes != ROI_RECORDER_PIXEL_BYTES) {
        return false;
    }
    struct InflightGuard {
        std::atomic<uint32_t> &cnt;
        explicit InflightGuard(std::atomic<uint32_t> &c) : cnt(c) {
            cnt.fetch_add(1u, std::memory_order_acq_rel);
        }
        ~InflightGuard() {
            cnt.fetch_sub(1u, std::memory_order_release);
        }
    } guard(g_push_inflight);

    if (!g_active.load(std::memory_order_acquire) || g_storage == nullptr) {
        return false;
    }
    RoiRingStorage &storage = *g_storage;
    if (storage.cap_reached.load(std::memory_order_acquire)) {
        storage.drops.fetch_add(1u, std::memory_order_relaxed);
        return false;
    }
    const uint32_t head = storage.head.load(std::memory_order_relaxed);
    if (head - storage.tail.load(std::memory_order_acquire) == kRingCapacity) {
        storage.drops.fetch_add(1u, std::memory_order_relaxed);
        return false;
    }
    RoiSlot &slot = storage.slots[head & (kRingCapacity - 1u)];
    slot.header = header;
    std::memcpy(slot.pixels, pixels, ROI_RECORDER_PIXEL_BYTES);
    storage.head.store(head + 1u, std::memory_order_release);
    return true;
}

uint64_t RoiRecorder_Dropped(void)
{
    if (g_active.load(std::memory_order_acquire) && g_storage != nullptr) {
        return g_storage->drops.load(std::memory_order_relaxed);
    }
    return g_last_drops.load(std::memory_order_relaxed);
}

uint64_t RoiRecorder_WrittenFrames(void)
{
    if (g_active.load(std::memory_order_acquire) && g_storage != nullptr) {
        return g_storage->written_frames.load(std::memory_order_relaxed);
    }
    return g_last_written_frames.load(std::memory_order_relaxed);
}

bool RoiRecorder_HandleCommand(const char *text, char *reply, size_t reply_size, bool busy)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    std::string_view raw(text);
    const size_t sep = raw.find(',');
    const std::string_view verb = TrimSv(raw.substr(0, sep));
    if (verb != "REC_ROI") return false;

    if (sep == std::string_view::npos) {
        snprintf(reply, reply_size, "ERR,REC_ROI,BAD_ARG");
        return true;
    }
    const std::string_view rest = raw.substr(sep + 1);
    if (rest.find(',') != std::string_view::npos) {
        snprintf(reply, reply_size, "ERR,REC_ROI,BAD_ARG");
        return true;
    }
    const std::string_view arg = TrimSv(rest);
    if (arg != "0" && arg != "1") {
        snprintf(reply, reply_size, "ERR,REC_ROI,BAD_ARG");
        return true;
    }
    if (busy) {
        snprintf(reply, reply_size, "ERR,REC_ROI,NOT_STOPPED");
        return true;
    }
    if (arg == "1") {
        if (!RoiRecorder_IsActive() && !RoiRecorder_Start()) {
            snprintf(reply, reply_size, "ERR,REC_ROI,START_FAILED");
            return true;
        }
        snprintf(reply, reply_size, "OK,REC_ROI,1");
        return true;
    }
    RoiRecorder_Stop();
    snprintf(reply, reply_size, "OK,REC_ROI,0");
    return true;
}
