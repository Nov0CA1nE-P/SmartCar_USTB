#include "telemetry_ring.h"

#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "control.h"

namespace {
TelemetryRing g_ring;
std::atomic<bool> g_active{false};
std::thread g_consumer;

bool WriteAll(int fd, const void *data, size_t length, off_t offset = -1)
{
    const auto *bytes = static_cast<const unsigned char *>(data);
    while (length > 0) {
        const ssize_t written = offset < 0 ? write(fd, bytes, length) : pwrite(fd, bytes, length, offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        bytes += written;
        length -= written;
        if (offset >= 0) offset += written;
    }
    return true;
}

int OpenBinary(const char *path)
{
    const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) return -1;
    struct stat status{};
    const TelemetryFileHeader header{{'A', 'I', 'C', 'R', 'T', 'E', 'L', '1'}, 1, sizeof(TelemetryRecord), 0, 0};
    if (fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_uid == geteuid() &&
        status.st_nlink == 1 && ftruncate(fd, 0) == 0 && WriteAll(fd, &header, sizeof(header))) return fd;
    close(fd);
    return -1;
}

int HasFlag(uint8_t flags, uint8_t flag) { return (flags & flag) != 0; }

void PrintRecord(const TelemetryRecord &record, uint32_t fresh, uint32_t held, uint32_t off)
{
    printf("center:%d error:%+.0f pid:%.1f pulse:%d run:%d mode=%s "
           "full=%" PRIu32 "/%" PRIu32 " low=%" PRIu32 "/%" PRIu32 " ctrl=%" PRIu32 "/%" PRIu32
           " dir=%d/%d valid=%d/%d ready=%d/%d enc=%.2f/%.2f ref=%.2f/%.2f pwm_cmd=%d/%d"
           " raw=%.2f/%.2f stall=%d/%d dist=%.2f/%.2f hold=%d slow=%d far=%.0f"
           " str=%" PRIu32 "/%" PRIu32 "/%" PRIu32 " rej=%u obs=%u frows=%u"
           " fres=%.1f clr=%.1f k=%.2f raw_c=%.1f cor_c=%.1f out_c=%.1f f=%" PRIu32 "\n",
           static_cast<int>(std::lround(record.center)), record.error, record.pid_output, record.pulse,
           HasFlag(record.flags, TEL_DRIVE), HasFlag(record.flags, TEL_MODE_OPEN) ? "OP" : "CL",
           record.full_l, record.full_r, record.low_l, record.low_r, record.ctrl_l, record.ctrl_r,
           record.dir_l, record.dir_r, HasFlag(record.encoder_flags, TEL_VALID_L), HasFlag(record.encoder_flags, TEL_VALID_R),
           HasFlag(record.encoder_flags, TEL_READY_L), HasFlag(record.encoder_flags, TEL_READY_R),
           record.enc_l, record.enc_r, record.ref_l, record.ref_r, record.pwm_l, record.pwm_r,
           record.raw_l, record.raw_r, HasFlag(record.encoder_flags, TEL_STALLED_L), HasFlag(record.encoder_flags, TEL_STALLED_R),
           record.dist_l, record.dist_r, HasFlag(record.flags, TEL_RING_HOLD), HasFlag(record.flags, TEL_OBSTACLE_SLOW),
           record.far_curve_error, fresh, held, off,
           static_cast<unsigned>(record.reject), static_cast<unsigned>(record.obs_rows), static_cast<unsigned>(record.far_rows),
           record.far_res, record.min_clr, record.slope, record.raw_center, record.target_col, record.out_center, record.frame_id);
    fflush(stdout);
}

struct LogWindow {
    uint32_t id = 0;
    uint32_t fresh = 0, held = 0, off = 0;

    void Add(const TelemetryRecord &record)
    {
        const uint32_t index = record.tick_seq - 1u;
        if (id != index / 20u) {
            id = index / 20u;
            fresh = held = off = 0;
        }
        fresh += record.fresh_cnt;
        held += record.held_cnt;
        off += record.off_cnt;
        if (index % 20u == 19u && Control_IsLogTelemetryEnabled()) PrintRecord(record, fresh, held, off);
    }
};

void ReportWriteFailure(int &fd)
{
    close(fd);
    fd = -1;
    fputs("Telemetry binary capture stopped: write failed\n", stderr);
}

void Drain(int &fd, LogWindow &window, uint64_t &written_drops)
{
    constexpr size_t kChunkSize = 128;
    TelemetryRecord records[kChunkSize];
    for (size_t batch = 0; batch < TelemetryRing::kCapacity / kChunkSize; ++batch) {
        size_t count = 0;
        while (count < kChunkSize && g_ring.Pop(records[count])) ++count;
        if (count == 0) break;
        if (fd >= 0 && !WriteAll(fd, records, count * sizeof(records[0]))) ReportWriteFailure(fd);
        for (size_t index = 0; index < count; ++index) window.Add(records[index]);
        if (count < kChunkSize) break;
    }
    const uint64_t drops = g_ring.Dropped();
    if (fd >= 0 && written_drops != drops) {
        if (WriteAll(fd, &drops, sizeof(drops), offsetof(TelemetryFileHeader, drops))) written_drops = drops;
        else ReportWriteFailure(fd);
    }
}

void Consume(int fd)
{
    (void)setpriority(PRIO_PROCESS, 0, 5);
    LogWindow window;
    uint64_t written_drops = 0;
    while (g_active.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Drain(fd, window, written_drops);
    }
    Drain(fd, window, written_drops);
    if (fd >= 0) close(fd);
}
}

bool Telemetry_Start(const char *bin_path)
{
    if (g_consumer.joinable()) return false;
    if (bin_path == nullptr) {
#ifdef CONTROL_OFFLINE_TEST
        return false;
#else
        bin_path = std::getenv("AICAR_TEL_PATH");
        if (bin_path == nullptr || !*bin_path) bin_path = "/tmp/aicar_telemetry.bin";
#endif
    }
    const int fd = OpenBinary(bin_path);
    g_ring.Reset();
    g_active.store(true, std::memory_order_release);
    try {
        g_consumer = std::thread(Consume, fd);
    } catch (const std::exception &) {
        g_active.store(false, std::memory_order_release);
        if (fd >= 0) close(fd);
        return false;
    }
    return fd >= 0;
}

void Telemetry_Stop()
{
    g_active.store(false, std::memory_order_release);
    if (g_consumer.joinable()) g_consumer.join();
}

bool Telemetry_Push(const TelemetryRecord &record)
{
    return g_active.load(std::memory_order_relaxed) && g_ring.Push(record);
}
