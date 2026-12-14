#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "beep_driver.h"
#include "ncnn_task.h"
#include "ring_tracker.h"

namespace {

std::mutex g_fake_mutex;
std::vector<int> g_beep_counts;
std::vector<std::string> g_notifications;
std::atomic<int> g_beep_state{0};
std::atomic<int> g_beep_delay_ms{0};
std::atomic<int> g_infer_calls{0};
std::atomic<bool> g_flip_to_vehicle{false};

void Require(bool cond, const char *msg)
{
    if (!cond) {
        std::cerr << "FAIL: " << msg << '\n';
        std::exit(1);
    }
}

void WriteFile(const std::string &path, const std::string &data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Require(out.is_open(), ("open temp file failed: " + path).c_str());
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    Require(out.good(), ("write temp file failed: " + path).c_str());
}

template <typename Pred>
bool WaitUntil(Pred pred, int timeout_ms = 2500)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

std::string MakeTempWatchDir()
{
    char tmpl[] = "/tmp/aicar-ncnn-cache.XXXXXX";
    char *dir = mkdtemp(tmpl);
    Require(dir != nullptr, "mkdtemp failed");
    return std::string(dir);
}

void RemoveTempWatchDir(const std::string &dir)
{
    for (int i = 1; i <= 4; ++i) {
        const std::string p = dir + "/model_image_" + std::to_string(i) + ".jpg";
        std::remove(p.c_str());
    }
    rmdir(dir.c_str());
}

} // namespace

int Beep_Init(int) { return 0; }
int Beep_IsReady(void) { return 1; }
int Beep_GetPin(void) { return 45; }
int Beep_SetState(int on) { g_beep_state.store(on ? 1 : 0); return 0; }
void Beep_Pattern(int count, int, int, const std::atomic<bool> *cancel_flag)
{
    if (cancel_flag != nullptr && cancel_flag->load()) return;
    const int delay = g_beep_delay_ms.load();
    if (delay > 0) {
        g_beep_state.store(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    }
    if (cancel_flag != nullptr && cancel_flag->load()) {
        g_beep_state.store(0);
        return;
    }
    const std::lock_guard<std::mutex> lock(g_fake_mutex);
    g_beep_counts.push_back(count);
    g_beep_state.store(0);
}
void Beep_Close(void) { g_beep_state.store(0); }

namespace {

void TestInotifyPreInferCacheAndBusy()
{
    const std::string watch_dir = MakeTempWatchDir();
    const std::string img1 = watch_dir + "/model_image_1.jpg";
    const std::string img2 = watch_dir + "/model_image_2.jpg";
    const std::string img3 = watch_dir + "/model_image_3.jpg";
    WriteFile(img1, "fake_jpeg_v1");

    NcnnTaskConfig cfg;
    cfg.watch_dir = watch_dir;
    cfg.beep_on_ms = 10;
    cfg.beep_off_ms = 10;

    NcnnTask_Start(cfg,
        [](const char *msg) {
            const std::lock_guard<std::mutex> lock(g_fake_mutex);
            g_notifications.emplace_back(msg);
        },
        [&](const std::string &path, std::string &label, float &conf, std::string &) -> bool {
            g_infer_calls.fetch_add(1);
            if (path == img2 && g_flip_to_vehicle.load()) {
                label = "ambulance";
                conf = 0.94f;
                return true;
            }
            label = "gun";
            conf = 0.99f;
            return true;
        });

    // 1. Initial directory scan pre-infers img1 without beeping or sending INFER_RESULT
    Require(WaitUntil([&] { return NcnnTask_HasCachedResult(img1.c_str()) && g_infer_calls.load() == 1; }),
            "initial scan pre-infers model_image_1.jpg");
    Require(!NcnnTask_IsBusy(), "pre-inference must not mark NcnnTask_IsBusy");
    {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        Require(g_beep_counts.empty() && g_notifications.empty(),
                "pre-inference must not beep or emit INFER_RESULT");
    }

    // 2. Urgent TriggerInfer hits cache -> infer_calls stays 1 and beep triggers immediately
    const auto t0 = std::chrono::steady_clock::now();
    Require(NcnnTask_TriggerInfer(img1.c_str()), "trigger img1 infer");
    Require(WaitUntil([&] {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        return g_notifications.size() == 1 && g_beep_counts.size() == 1 && !NcnnTask_IsBusy();
    }), "cached infer completes with beep and notification");
    const auto hit_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    Require(g_infer_calls.load() == 1, "cache hit avoids calling inference backend again");
    Require(hit_ms < 200, "cache hit finishes rapidly");
    {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        Require(g_beep_counts[0] == 1, "cached gun triggers 1 beep");
        Require(g_notifications[0].find("INFER_RESULT,weapon,gun,0.9900") == 0,
                "cached INFER_RESULT format matches");
    }
    std::printf("PASS: initial pre-infer + cache hit (infer_calls=%d hit_ms=%lld)\n",
                g_infer_calls.load(), static_cast<long long>(hit_ms));

    // 3. Runtime file creation + overwrite invalidation via inotify
    WriteFile(img2, "img2_v1");
    Require(WaitUntil([&] { return NcnnTask_HasCachedResult(img2.c_str()) && g_infer_calls.load() == 2; }),
            "inotify pre-infers newly created model_image_2.jpg");

    g_flip_to_vehicle.store(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    WriteFile(img2, "img2_v2_larger_payload_updated_mtime_size");
    Require(WaitUntil([&] { return g_infer_calls.load() == 3; }),
            "inotify re-infers overwritten model_image_2.jpg");

    Require(NcnnTask_TriggerInfer(img2.c_str()), "trigger img2 after overwrite");
    Require(WaitUntil([&] {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        return g_notifications.size() == 2 && g_beep_counts.size() == 2 && !NcnnTask_IsBusy();
    }), "overwritten img2 hits updated cache entry");
    Require(g_infer_calls.load() == 3, "updated cache entry avoids duplicate inference");
    {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        Require(g_beep_counts[1] == 3, "updated ambulance triggers 3 beeps");
        Require(g_notifications[1].find("INFER_RESULT,vehicle,ambulance,0.9400") == 0,
                "updated INFER_RESULT format matches");
    }

    // 4. MODEL_SIZE invalidates cache cleanly
    char reply[128] = {};
    Require(NcnnTask_HandleCommand("MODEL_SIZE,96", reply, sizeof(reply), false) &&
            std::strcmp(reply, "OK,MODEL_SIZE,96") == 0,
            "MODEL_SIZE accepted when stopped");
    Require(!NcnnTask_HasCachedResult(img1.c_str()) && !NcnnTask_HasCachedResult(img2.c_str()),
            "MODEL_SIZE clears pre-inference cache");

    // 5. NcnnTask_IsBusy stays true until delayed Beep_Pattern completes
    WriteFile(img3, "img3_payload");
    g_beep_delay_ms.store(70);
    Require(NcnnTask_TriggerInfer(img3.c_str()), "trigger img3 with 70ms beep delay");
    Require(NcnnTask_IsBusy(), "NcnnTask_IsBusy immediately true after TriggerInfer");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(NcnnTask_IsBusy(), "NcnnTask_IsBusy remains true while Beep_Pattern is active");
    Require(WaitUntil([] { return !NcnnTask_IsBusy(); }, 1500),
            "NcnnTask_IsBusy clears after inference and Beep_Pattern complete");

    g_beep_delay_ms.store(0);
    NcnnTask_Stop();
    RemoveTempWatchDir(watch_dir);
    std::puts("PASS: inotify cache invalidation, MODEL_SIZE clear, and NcnnTask_IsBusy lifecycle");
}

void TestDualCompletionRingResume()
{
    RingStopConfig cfg{};
    cfg.hold_ms = 1000;
    cfg.cooldown_ms = 200;
    RingStopTracker tracker(cfg);

    const std::vector<ImagePoint> near_ring{{20, 80}};
    const std::vector<ImagePoint> empty_rings;
    std::uint64_t t = 100;
    RingUpdateResult stop_res = tracker.Update(true, near_ring, t, true, true);
    Require(stop_res.event == RingStopEvent::RingStop && tracker.IsHolding(),
            "detected ring triggers RingStop");

    // Past hold_ms (1000ms) while brake or beep still active -> must keep holding
    Require(tracker.Update(true, empty_rings, t + 999, true, false).event == RingStopEvent::None,
            "holds before hold_ms");
    Require(tracker.Update(true, empty_rings, t + 1100, true, false).event == RingStopEvent::None,
            "holds past hold_ms when brake or beep still pending");
    Require(tracker.Update(true, empty_rings, t + 1250, true, false).event == RingStopEvent::None,
            "still holds at 1250ms while not ready_to_resume");

    // Both brake & beep finish -> immediate RingResume
    const RingUpdateResult resume_res = tracker.Update(true, empty_rings, t + 1270, true, true);
    Require(resume_res.event == RingStopEvent::RingResume && !tracker.IsHolding(),
            "resumes immediately once both brake and beep finish");

    // Past cooldown (200ms), verify safety ceiling max(hold_ms + 1500, 3000) == 3000ms
    t += 1600;
    stop_res = tracker.Update(true, near_ring, t, true, true);
    Require(stop_res.event == RingStopEvent::RingStop && tracker.IsHolding(),
            "second ring stop triggers after cooldown");
    const std::uint64_t stop2_ms = t;
    Require(tracker.Update(true, empty_rings, stop2_ms + 2900, true, false).event == RingStopEvent::None,
            "holds before 3000ms safety ceiling");
    Require(tracker.Update(true, empty_rings, stop2_ms + 3000, true, false).event == RingStopEvent::RingResume,
            "safety ceiling forces resume at max(hold_ms+1500, 3000)");
    std::puts("PASS: RingStopTracker dual-completion gate and 3000ms safety ceiling");
}

} // namespace

int main()
{
    TestInotifyPreInferCacheAndBusy();
    TestDualCompletionRingResume();
    return 0;
}
