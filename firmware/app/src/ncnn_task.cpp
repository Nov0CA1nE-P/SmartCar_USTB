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
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>

#include "beep_driver.h"

#ifndef NCNN_TASK_OFFLINE_TEST
#include <opencv2/opencv.hpp>
#include "lq_ncnn.h"
#endif

namespace {

constexpr size_t kMaxPendingJobs = 4;

enum class JobType {
    Infer,
    Beep
};

struct TaskJob {
    JobType type = JobType::Beep;
    std::string image_path;
    int beep_count = 0;
};

std::mutex g_task_mutex;
std::condition_variable g_task_cv;
std::deque<TaskJob> g_jobs;
std::thread g_worker;
std::atomic<bool> g_stop_requested{false};
std::atomic<bool> g_worker_running{false};
std::atomic<bool> g_model_ready{false};

NcnnTaskConfig g_config;
NcnnNotifyCallback g_notify_cb;
NcnnInferFunc g_infer_fn;

#ifndef NCNN_TASK_OFFLINE_TEST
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
    out_label = g_ncnn.Infer(image, out_confidence);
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

    NcnnInferFunc infer_fn;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        infer_fn = g_infer_fn;
    }

    const bool ok = infer_fn
        ? infer_fn(job.image_path, raw_label, confidence, error)
        : RunDefaultInfer(job.image_path, raw_label, confidence, error);
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_ms =
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count() / 1000.0;

    if (!ok) {
        const std::string reason = error.empty() ? "INFER_FAILED" : error;
        printf("[NCNN] failed image=%s reason=%s ms=%.1f\n",
               job.image_path.c_str(), reason.c_str(), elapsed_ms);
        fflush(stdout);
        Notify("ERR,INFER," + reason);
        return;
    }

    const NcnnCategoryResult cat = NcnnTask_MapCategory(raw_label);
    printf("[NCNN] image=%s label=%s group=%s(%s) conf=%.4f ms=%.1f beeps=%d\n",
           job.image_path.c_str(), raw_label.c_str(),
           cat.group_code.c_str(), cat.group_zh.c_str(),
           confidence, elapsed_ms, cat.beep_count);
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

void WorkerLoop()
{
    for (;;) {
        TaskJob job;
        {
            std::unique_lock<std::mutex> lock(g_task_mutex);
            g_task_cv.wait(lock, [] { return g_stop_requested.load() || !g_jobs.empty(); });
            if (g_stop_requested.load() && g_jobs.empty()) break;
            job = std::move(g_jobs.front());
            g_jobs.pop_front();
        }
        if (g_stop_requested.load()) break;
        ExecuteJob(job);
    }
}

bool EnqueueJob(TaskJob job)
{
    const std::lock_guard<std::mutex> lock(g_task_mutex);
    if (!g_worker_running.load() || g_stop_requested.load()) return false;
    if (g_jobs.size() >= kMaxPendingJobs) return false;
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
        ContainsAny(trimmed, {"交通工具", "救护车", "装甲车"})) {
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
        g_stop_requested.store(false);
        g_model_ready.store(false);
    }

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
    return 0;
}

void NcnnTask_Stop(void)
{
    if (!g_worker_running.load()) return;
    {
        const std::lock_guard<std::mutex> lock(g_task_mutex);
        g_stop_requested.store(true);
        g_jobs.clear();
    }
    g_task_cv.notify_all();
    if (g_worker.joinable()) g_worker.join();
    g_worker_running.store(false);
    g_model_ready.store(false);
    Beep_SetState(0);
}

bool NcnnTask_IsModelReady(void)
{
    return g_model_ready.load();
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

bool NcnnTask_HandleCommand(const char *text, char *reply, size_t reply_size)
{
    if (text == nullptr || reply == nullptr || reply_size == 0) return false;
    const std::string_view raw(text);
    const size_t sep = raw.find(',');
    const std::string verb = TrimString(raw.substr(0, sep));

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
