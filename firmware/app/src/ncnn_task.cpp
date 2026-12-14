#include "ncnn_task.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fstream>
#include <mutex>
#include <poll.h>
#include <sched.h>
#include <string_view>
#include <sys/inotify.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

#include "beep_driver.h"
#include "board_config.h"

#ifndef NCNN_TASK_OFFLINE_TEST
#include <opencv2/opencv.hpp>
#include "lq_ncnn.h"
#endif

namespace {

constexpr size_t kMaxPendingJobs = 4;
constexpr size_t kMaxPreInferJobs = 8;

enum class JobType {
    Infer,
    Beep
};

struct TaskJob {
    JobType type = JobType::Beep;
    std::string image_path;
    int beep_count = 0;
};

struct FileStatKey {
    int64_t mtime_sec = 0;
    int64_t mtime_nsec = 0;
    uint64_t file_size = 0;

    bool operator==(const FileStatKey &other) const
    {
        return mtime_sec == other.mtime_sec &&
               mtime_nsec == other.mtime_nsec &&
               file_size == other.file_size;
    }
};

struct CachedInferEntry {
    FileStatKey key;
    std::string raw_label;
    float confidence = 0.0f;
    double infer_ms = 0.0;
};

std::mutex g_task_mutex;
std::condition_variable g_task_cv;
std::deque<TaskJob> g_jobs;
std::deque<std::string> g_preinfer_jobs;
std::thread g_worker;
std::thread g_watcher;
std::atomic<bool> g_stop_requested{false};
std::atomic<bool> g_worker_running{false};
std::atomic<bool> g_model_ready{false};
std::atomic<int> g_active_ring_jobs{0};

std::mutex g_cache_mutex;
std::unordered_map<std::string, CachedInferEntry> g_infer_cache;
std::atomic<uint64_t> g_cache_generation{0};

struct ActiveJobGuard {
    bool active = false;
    ~ActiveJobGuard()
    {
        if (active) {
            g_active_ring_jobs.fetch_sub(1, std::memory_order_acq_rel);
        }
    }
};

NcnnTaskConfig g_config;
NcnnNotifyCallback g_notify_cb;
NcnnInferFunc g_infer_fn;

#ifndef NCNN_TASK_OFFLINE_TEST
std::mutex g_ncnn_infer_mutex;
LQ_NCNN g_ncnn;
#endif

std::string TrimString(std::string_view sv)
{
    constexpr auto ws = " \t\r\n";
    const auto first = sv.find_first_not_of(ws);
    if (first == std::string_view::npos) return {};
    const auto last = sv.find_last_not_of(ws);
    return std::string(sv.substr(first, last - first + 1));
}

std::string ToLowerAscii(const std::string &input)
{
    std::string out = input;
    for (char &ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool ContainsAny(const std::string &haystack, const std::vector<const char *> &needles)
{
    for (const char *needle : needles) {
        if (haystack.find(needle) != std::string::npos) return true;
    }
    return false;
}

#ifndef NCNN_TASK_OFFLINE_TEST
bool FileExists(const std::string &path)
{
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    return in.good();
}
#endif

void SetLowPriorityThread()
{
    const int prio_rc = setpriority(PRIO_PROCESS, 0, 10);
    (void)prio_rc;
#ifdef SCHED_IDLE
    struct sched_param sp {};
    sp.sched_priority = 0;
    const int sched_rc = sched_setscheduler(0, SCHED_IDLE, &sp);
    (void)sched_rc;
#endif
}

bool StatFileKey(const std::string &path, FileStatKey &out)
{
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return false;
    if (!S_ISREG(st.st_mode)) return false;
    out.mtime_sec = static_cast<int64_t>(st.st_mtim.tv_sec);
    out.mtime_nsec = static_cast<int64_t>(st.st_mtim.tv_nsec);
    out.file_size = static_cast<uint64_t>(st.st_size);
    return true;
}

bool IsWatchTargetFilename(const char *name)
{
    if (name == nullptr) return false;
    constexpr const char kPrefix[] = "model_image_";
    constexpr const char kSuffix[] = ".jpg";
    const size_t prefix_len = sizeof(kPrefix) - 1;
    const size_t suffix_len = sizeof(kSuffix) - 1;
    const size_t len = std::strlen(name);
    if (len < prefix_len + suffix_len + 1) return false;
    if (std::strncmp(name, kPrefix, prefix_len) != 0) return false;
    return std::strcmp(name + len - suffix_len, kSuffix) == 0;
}

std::string JoinDirFile(const std::string &dir, const char *name)
{
    if (dir.empty()) return name ? std::string(name) : std::string();
    if (dir.back() == '/') return dir + (name ? name : "");
    return dir + "/" + (name ? name : "");
}

void InvalidateInferCache()
{
    g_cache_generation.fetch_add(1, std::memory_order_acq_rel);
    const std::lock_guard<std::mutex> lock(g_cache_mutex);
    g_infer_cache.clear();
}

void Notify(const std::string &msg)
{
    NcnnNotifyCallback cb;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        cb = g_notify_cb;
    }
    if (cb) cb(msg.c_str());
}

bool RunDefaultInfer(const std::string &image_path,
                     std::string &out_label,
                     float &out_confidence,
                     std::string &out_error)
{
#ifdef NCNN_TASK_OFFLINE_TEST
    (void)image_path;
    out_label.clear();
    out_confidence = 0.0f;
    out_error = "NO_BACKEND";
    return false;
#else
    if (!g_model_ready.load() || !g_ncnn.IsInitialized()) {
        out_error = "MODEL_NOT_LOADED";
        return false;
    }
    cv::Mat image = cv::imread(image_path);
    if (image.empty()) {
        out_error = "IMAGE_READ_FAILED";
        return false;
    }
    out_confidence = 0.0f;
    {
        const std::lock_guard<std::mutex> infer_lock(g_ncnn_infer_mutex);
        out_label = g_ncnn.Infer(image, out_confidence);
    }
    if (out_label.empty()) {
        out_error = "INFER_FAILED";
        return false;
    }
    return true;
#endif
}

void ExecuteJob(const TaskJob &job)
{
    if (job.type == JobType::Beep) {
        printf("[Beep] Executing beep pattern count=%d\n", job.beep_count);
        fflush(stdout);
        Beep_Pattern(job.beep_count, g_config.beep_on_ms, g_config.beep_off_ms, &g_stop_requested);
        return;
    }

    const auto t0 = std::chrono::steady_clock::now();
    std::string raw_label;
    float confidence = 0.0f;
    std::string error;

    FileStatKey stat_key;
    const bool has_stat = StatFileKey(job.image_path, stat_key);
    bool cache_hit = false;
    if (has_stat) {
        const std::lock_guard<std::mutex> lock(g_cache_mutex);
        const auto it = g_infer_cache.find(job.image_path);
        if (it != g_infer_cache.end() && it->second.key == stat_key) {
            raw_label = it->second.raw_label;
            confidence = it->second.confidence;
            cache_hit = true;
        }
    }

    NcnnInferFunc infer_fn;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        infer_fn = g_infer_fn;
    }

    const uint64_t cache_gen = g_cache_generation.load(std::memory_order_acquire);
    const bool ok = cache_hit ? true : (infer_fn
        ? infer_fn(job.image_path, raw_label, confidence, error)
        : RunDefaultInfer(job.image_path, raw_label, confidence, error));
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_ms =
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count() / 1000.0;

    if (ok && !cache_hit && has_stat && g_cache_generation.load(std::memory_order_acquire) == cache_gen) {
        FileStatKey after_key;
        if (StatFileKey(job.image_path, after_key) && after_key == stat_key) {
            const std::lock_guard<std::mutex> lock(g_cache_mutex);
            g_infer_cache[job.image_path] = CachedInferEntry{stat_key, raw_label, confidence, elapsed_ms};
        }
    }

    if (!ok) {
        const std::string reason = error.empty() ? "INFER_FAILED" : error;
        printf("[NCNN] failed image=%s reason=%s ms=%.1f\n",
               job.image_path.c_str(), reason.c_str(), elapsed_ms);
        fflush(stdout);
        Notify("ERR,INFER," + reason);
        return;
    }

    const NcnnCategoryResult cat = NcnnTask_MapCategory(raw_label);
    printf("[NCNN] image=%s label=%s group=%s(%s) conf=%.4f ms=%.1f beeps=%d cache=%d\n",
           job.image_path.c_str(), raw_label.c_str(),
           cat.group_code.c_str(), cat.group_zh.c_str(),
           confidence, elapsed_ms, cat.beep_count, cache_hit ? 1 : 0);
    printf("==================================================\n");
    printf("[识别结果] 大类: %s  |  蜂鸣: %d 声  |  置信度: %.1f%%  |  耗时: %.0fms\n",
           cat.group_zh.c_str(), cat.beep_count, confidence * 100.0f, elapsed_ms);
    printf("==================================================\n");
    fflush(stdout);

    char msg[256];
    snprintf(msg, sizeof(msg), "INFER_RESULT,%s,%s,%.4f,%.1fms,BEEP=%d",
             cat.group_code.c_str(), raw_label.c_str(),
             confidence, elapsed_ms, cat.beep_count);
    Notify(msg);

    if (cat.beep_count > 0 && !g_stop_requested.load()) {
        Beep_Pattern(cat.beep_count, g_config.beep_on_ms, g_config.beep_off_ms, &g_stop_requested);
    }
}

void ExecutePreInfer(const std::string &image_path)
{
    if (g_stop_requested.load() || !g_model_ready.load()) return;

    FileStatKey stat_key;
    if (!StatFileKey(image_path, stat_key)) return;

    {
        const std::lock_guard<std::mutex> lock(g_cache_mutex);
        const auto it = g_infer_cache.find(image_path);
        if (it != g_infer_cache.end() && it->second.key == stat_key) {
            return;
        }
    }

    NcnnInferFunc infer_fn;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        infer_fn = g_infer_fn;
    }

    const uint64_t cache_gen = g_cache_generation.load(std::memory_order_acquire);
    const auto t0 = std::chrono::steady_clock::now();
    std::string raw_label;
    float confidence = 0.0f;
    std::string error;
    const bool ok = infer_fn
        ? infer_fn(image_path, raw_label, confidence, error)
        : RunDefaultInfer(image_path, raw_label, confidence, error);
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_ms =
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count() / 1000.0;
    if (!ok || g_stop_requested.load()) return;

    FileStatKey after_key;
    if (StatFileKey(image_path, after_key) && after_key == stat_key &&
        g_cache_generation.load(std::memory_order_acquire) == cache_gen) {
        const std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_infer_cache[image_path] = CachedInferEntry{stat_key, raw_label, confidence, elapsed_ms};
    }
}

void EnqueuePreInfer(const std::string &path)
{
    if (path.empty()) return;
    const std::lock_guard<std::mutex> lock(g_task_mutex);
    if (!g_worker_running.load() || g_stop_requested.load() || !g_model_ready.load()) return;
    for (const auto &existing : g_preinfer_jobs) {
        if (existing == path) return;
    }
    if (g_preinfer_jobs.size() >= kMaxPreInferJobs) {
        g_preinfer_jobs.pop_front();
    }
    g_preinfer_jobs.push_back(path);
    g_task_cv.notify_one();
}

void WatchLoop(std::string watch_dir)
{
    SetLowPriorityThread();

    if (DIR *dir = opendir(watch_dir.c_str())) {
        while (const struct dirent *ent = readdir(dir)) {
            if (g_stop_requested.load()) break;
            if (IsWatchTargetFilename(ent->d_name)) {
                EnqueuePreInfer(JoinDirFile(watch_dir, ent->d_name));
            }
        }
        closedir(dir);
    }

    const int ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ifd < 0) return;
    const int wd = inotify_add_watch(ifd, watch_dir.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO);
    if (wd < 0) {
        close(ifd);
        return;
    }

    while (!g_stop_requested.load()) {
        struct pollfd pfd {};
        pfd.fd = ifd;
        pfd.events = POLLIN;
        const int prc = poll(&pfd, 1, 100);
        if (prc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (prc == 0 || (pfd.revents & POLLIN) == 0) continue;

        alignas(struct inotify_event) char buf[4096];
        bool stop_watch = false;
        for (;;) {
            const ssize_t n = read(ifd, buf, sizeof(buf));
            if (n <= 0) break;
            ssize_t off = 0;
            while (off + static_cast<ssize_t>(sizeof(struct inotify_event)) <= n) {
                const auto *ev = reinterpret_cast<const struct inotify_event *>(buf + off);
                const ssize_t step = static_cast<ssize_t>(sizeof(struct inotify_event)) +
                                     static_cast<ssize_t>(ev->len);
                if (off + step > n) break;
                if ((ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) != 0u) {
                    stop_watch = true;
                }
                if (ev->len > 0 && IsWatchTargetFilename(ev->name)) {
                    EnqueuePreInfer(JoinDirFile(watch_dir, ev->name));
                }
                off += step;
            }
        }
        if (stop_watch) break;
    }

    inotify_rm_watch(ifd, wd);
    close(ifd);
}

void WorkerLoop()
{
    SetLowPriorityThread();
    for (;;) {
        TaskJob job;
        std::string preinfer_path;
        bool has_urgent = false;
        bool has_preinfer = false;
        {
            std::unique_lock<std::mutex> lock(g_task_mutex);
            g_task_cv.wait(lock, [] {
                return g_stop_requested.load() || !g_jobs.empty() || !g_preinfer_jobs.empty();
            });
            if (g_stop_requested.load() && g_jobs.empty() && g_preinfer_jobs.empty()) break;
            if (!g_jobs.empty()) {
                job = std::move(g_jobs.front());
                g_jobs.pop_front();
                has_urgent = true;
            } else if (!g_preinfer_jobs.empty()) {
                preinfer_path = std::move(g_preinfer_jobs.front());
                g_preinfer_jobs.pop_front();
                has_preinfer = true;
            }
        }
        if (has_urgent) {
            ActiveJobGuard guard{job.type == JobType::Infer};
            if (g_stop_requested.load()) break;
            ExecuteJob(job);
        } else if (has_preinfer) {
            if (g_stop_requested.load()) break;
            ExecutePreInfer(preinfer_path);
        }
    }
}

bool EnqueueJob(TaskJob job)
{
    const std::lock_guard<std::mutex> lock(g_task_mutex);
    if (!g_worker_running.load() || g_stop_requested.load()) return false;
    if (g_jobs.size() >= kMaxPendingJobs) return false;
    if (job.type == JobType::Infer) {
        g_active_ring_jobs.fetch_add(1, std::memory_order_acq_rel);
    }
    g_jobs.push_back(std::move(job));
    g_task_cv.notify_one();
    return true;
}

bool IsSafeImagePath(const std::string &path)
{
    if (path.empty() || path.size() > 200) return false;
    if (path.find("..") != std::string::npos) return false;
    for (unsigned char ch : path) {
        if (ch < 0x20 || ch == 0x7f) return false;
    }
    return true;
}

} // namespace

NcnnCategoryResult NcnnTask_MapCategory(const std::string &raw_label)
{
    const std::string trimmed = TrimString(raw_label);
    const std::string lower = ToLowerAscii(trimmed);

    if (lower == "0" ||
        ContainsAny(lower, {"weapon", "gun", "rifle", "pistol", "explosive", "bomb", "grenade"}) ||
        ContainsAny(trimmed, {"武器", "枪支", "枪", "爆炸物", "炸弹"})) {
        return {"weapon", "武器", 1};
    }
    if (lower == "1" ||
        ContainsAny(lower, {"supply", "supplies", "material", "first_aid", "firstaid",
                            "medkit", "medical", "aid", "binocular", "telescope"}) ||
        ContainsAny(trimmed, {"物资", "急救包", "急救", "望远镜"})) {
        return {"supply", "物资", 2};
    }
    if (lower == "2" ||
        ContainsAny(lower, {"vehicle", "transport", "ambulance", "armored", "armor", "tank", "truck", "car"}) ||
        ContainsAny(trimmed, {"交通工具", "载具", "救护车", "装甲车"})) {
        return {"vehicle", "交通工具", 3};
    }
    return {"unknown", "未知", 0};
}

bool NcnnTask_LoadLabelsFile(const char *path, std::vector<std::string> &labels)
{
    labels.clear();
    if (path == nullptr || path[0] == '\0') return false;
    std::ifstream in(path);
    if (!in.is_open()) return false;
    std::string line;
    while (std::getline(in, line)) {
        const std::string cleaned = TrimString(line);
        if (!cleaned.empty()) labels.push_back(cleaned);
    }
    return !labels.empty();
}

int NcnnTask_Start(const NcnnTaskConfig &config,
                   NcnnNotifyCallback notify_cb,
                   NcnnInferFunc custom_infer_fn)
{
    NcnnTask_Stop();
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        g_config = config;
        g_notify_cb = std::move(notify_cb);
        g_infer_fn = std::move(custom_infer_fn);
        g_jobs.clear();
        g_preinfer_jobs.clear();
        g_stop_requested.store(false);
        g_model_ready.store(false);
        g_active_ring_jobs.store(0);
    }
    InvalidateInferCache();

    if (g_infer_fn) {
        g_model_ready.store(true);
    } else {
#ifndef NCNN_TASK_OFFLINE_TEST
        if (FileExists(config.param_path) && FileExists(config.bin_path)) {
            std::vector<std::string> labels;
            if (NcnnTask_LoadLabelsFile(config.labels_path.c_str(), labels)) {
                g_ncnn.SetLabels(labels);
                printf("[NCNN] Loaded %zu labels from %s\n", labels.size(), config.labels_path.c_str());
            } else {
                g_ncnn.SetLabels({"weapon", "supply", "vehicle"});
            }
            g_ncnn.SetInputSize(config.input_width, config.input_height);
            if (g_ncnn.LoadModel(config.param_path.c_str(), config.bin_path.c_str())) {
                g_model_ready.store(true);
            } else {
                printf("[NCNN] Model load failed; driving remains unaffected\n");
            }
        } else {
            printf("[NCNN] Default model files not found (%s / %s); driving remains unaffected\n",
                   config.param_path.c_str(), config.bin_path.c_str());
        }
        fflush(stdout);
#endif
    }

    g_worker_running.store(true);
    g_worker = std::thread(WorkerLoop);
    if (!config.watch_dir.empty() && g_model_ready.load()) {
        g_watcher = std::thread(WatchLoop, config.watch_dir);
    }
    return 0;
}

void NcnnTask_Stop(void)
{
    if (!g_worker_running.load()) return;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        g_stop_requested.store(true);
        g_jobs.clear();
        g_preinfer_jobs.clear();
    }
    g_task_cv.notify_all();
    if (g_watcher.joinable()) g_watcher.join();
    if (g_worker.joinable()) g_worker.join();
    InvalidateInferCache();
    g_active_ring_jobs.store(0);
    g_worker_running.store(false);
    g_model_ready.store(false);
    Beep_SetState(0);
}

bool NcnnTask_IsModelReady(void)
{
    return g_model_ready.load();
}

bool NcnnTask_IsBusy(void)
{
    return g_active_ring_jobs.load(std::memory_order_acquire) > 0;
}

bool NcnnTask_HasCachedResult(const char *image_path)
{
    if (image_path == nullptr || image_path[0] == '\0') return false;
    const std::string target = TrimString(image_path);
    if (!IsSafeImagePath(target)) return false;
    FileStatKey stat_key;
    if (!StatFileKey(target, stat_key)) return false;
    const std::lock_guard<std::mutex> lock(g_cache_mutex);
    const auto it = g_infer_cache.find(target);
    return it != g_infer_cache.end() && it->second.key == stat_key;
}

bool NcnnTask_TriggerInfer(const char *image_path)
{
    std::string target;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        target = (image_path != nullptr && image_path[0] != '\0')
            ? TrimString(image_path)
            : g_config.default_image_path;
    }
    if (!IsSafeImagePath(target)) return false;
    TaskJob job;
    job.type = JobType::Infer;
    job.image_path = std::move(target);
    return EnqueueJob(std::move(job));
}

bool NcnnTask_TriggerBeep(int count)
{
    if (count < 1 || count > 3) return false;
    TaskJob job;
    job.type = JobType::Beep;
    job.beep_count = count;
    return EnqueueJob(std::move(job));
}

bool NcnnTask_HandleCommand(const char *text, char *reply, size_t reply_size, bool vehicle_running)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    const std::string_view raw(text);
    const size_t sep = raw.find(',');
    const std::string verb = TrimString(raw.substr(0, sep));

    if (verb == "BEEP_PIN") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,BAD_ARG");
            return true;
        }
        const std::string_view rest = raw.substr(sep + 1);
        if (rest.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,BAD_ARG");
            return true;
        }
        const std::string arg = TrimString(rest);
        if (arg.empty() || arg.size() > 8) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,BAD_ARG");
            return true;
        }
        char *end = nullptr;
        errno = 0;
        const long pin = std::strtol(arg.c_str(), &end, 10);
        if (end != arg.c_str() + arg.size() || errno == ERANGE || pin < 0 || pin > 127) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,BAD_ARG");
            return true;
        }
        if (pin == ENCODER_LEFT_DIR_GPIO_PIN || pin == ENCODER_RIGHT_DIR_GPIO_PIN) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,RESERVED_ENCODER_PIN");
            return true;
        }
        if (vehicle_running) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,NOT_STOPPED");
            return true;
        }
        if (Beep_Init(static_cast<int>(pin)) != 0) {
            snprintf(reply, reply_size, "ERR,BEEP_PIN,INIT_FAILED");
            return true;
        }
        printf("[Beep] Switched buzzer GPIO pin to %ld\n", pin);
        fflush(stdout);
        snprintf(reply, reply_size, "OK,BEEP_PIN,%ld", pin);
        return true;
    }

    if (verb == "MODEL_SIZE") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,MODEL_SIZE,BAD_ARG");
            return true;
        }
        const std::string_view rest = raw.substr(sep + 1);
        if (rest.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,MODEL_SIZE,BAD_ARG");
            return true;
        }
        const std::string arg = TrimString(rest);
        if (arg.empty() || arg.size() > 8) {
            snprintf(reply, reply_size, "ERR,MODEL_SIZE,BAD_ARG");
            return true;
        }
        char *end = nullptr;
        errno = 0;
        const long sz = std::strtol(arg.c_str(), &end, 10);
        if (end != arg.c_str() + arg.size() || errno == ERANGE || sz < 32 || sz > 256) {
            snprintf(reply, reply_size, "ERR,MODEL_SIZE,BAD_ARG");
            return true;
        }
        if (vehicle_running) {
            snprintf(reply, reply_size, "ERR,MODEL_SIZE,NOT_STOPPED");
            return true;
        }
        {
            const std::lock_guard<std::mutex> lock(g_task_mutex);
            g_config.input_width = static_cast<int>(sz);
            g_config.input_height = static_cast<int>(sz);
        }
#ifndef NCNN_TASK_OFFLINE_TEST
        {
            const std::lock_guard<std::mutex> infer_lock(g_ncnn_infer_mutex);
            g_ncnn.SetInputSize(static_cast<int>(sz), static_cast<int>(sz));
        }
#endif
        InvalidateInferCache();
        printf("[NCNN] Updated model input size to %ldx%ld\n", sz, sz);
        fflush(stdout);
        snprintf(reply, reply_size, "OK,MODEL_SIZE,%ld", sz);
        return true;
    }

    if (verb == "INFER_TEST") {
        std::string path;
        if (sep != std::string_view::npos) {
            const std::string_view rest = raw.substr(sep + 1);
            if (rest.find(',') != std::string_view::npos) {
                snprintf(reply, reply_size, "ERR,INFER_TEST,BAD_ARG");
                return true;
            }
            path = TrimString(rest);
            if (!IsSafeImagePath(path)) {
                snprintf(reply, reply_size, "ERR,INFER_TEST,BAD_PATH");
                return true;
            }
        }
        if (!g_worker_running.load()) {
            snprintf(reply, reply_size, "ERR,INFER_TEST,NOT_STARTED");
            return true;
        }
        if (!g_model_ready.load()) {
            snprintf(reply, reply_size, "ERR,INFER_TEST,MODEL_NOT_LOADED");
            return true;
        }
        if (!NcnnTask_TriggerInfer(path.empty() ? nullptr : path.c_str())) {
            snprintf(reply, reply_size, "ERR,INFER_TEST,QUEUE_FULL");
            return true;
        }
        snprintf(reply, reply_size, "OK,INFER_TEST,QUEUED");
        return true;
    }

    if (verb == "BEEP_TEST") {
        if (sep == std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,BAD_ARG");
            return true;
        }
        const std::string_view rest = raw.substr(sep + 1);
        if (rest.find(',') != std::string_view::npos) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,BAD_ARG");
            return true;
        }
        const std::string arg = TrimString(rest);
        if (arg.empty() || arg.size() > 8) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,BAD_ARG");
            return true;
        }
        char *end = nullptr;
        errno = 0;
        const long parsed = std::strtol(arg.c_str(), &end, 10);
        if (end != arg.c_str() + arg.size() || errno == ERANGE || parsed < 1 || parsed > 3) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,BAD_ARG");
            return true;
        }
        if (!g_worker_running.load()) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,NOT_STARTED");
            return true;
        }
        if (!NcnnTask_TriggerBeep(static_cast<int>(parsed))) {
            snprintf(reply, reply_size, "ERR,BEEP_TEST,QUEUE_FULL");
            return true;
        }
        snprintf(reply, reply_size, "OK,BEEP_TEST,%ld", parsed);
        return true;
    }

    return false;
}
