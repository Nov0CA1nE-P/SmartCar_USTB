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
#include <vector>

#include "beep_driver.h"
#include "ncnn_task.h"

static std::mutex g_fake_mutex;
static std::vector<int> g_beep_counts;
static std::vector<std::string> g_notifications;
static std::atomic<int> g_beep_state{0};

int Beep_Init(int) { return 0; }
int Beep_IsReady(void) { return 1; }
int Beep_GetPin(void) { return 41; }
int Beep_SetState(int on) { g_beep_state.store(on ? 1 : 0); return 0; }
void Beep_Pattern(int count, int, int, const std::atomic<bool> *cancel_flag)
{
    if (cancel_flag != nullptr && cancel_flag->load()) return;
    const std::lock_guard<std::mutex> lock(g_fake_mutex);
    g_beep_counts.push_back(count);
    g_beep_state.store(0);
}
void Beep_Close(void) { g_beep_state.store(0); }

static void require(bool cond, const char *msg)
{
    if (!cond) {
        std::cerr << "FAIL: " << msg << '\n';
        std::exit(1);
    }
}

static bool waitForNotifications(size_t expected, int timeout_ms = 2000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        {
            const std::lock_guard<std::mutex> lock(g_fake_mutex);
            if (g_notifications.size() >= expected) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

static bool waitForBeeps(size_t expected, int timeout_ms = 2000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        {
            const std::lock_guard<std::mutex> lock(g_fake_mutex);
            if (g_beep_counts.size() >= expected) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

static void testCategoryMapping()
{
    const auto c1 = NcnnTask_MapCategory("gun");
    require(c1.group_code == "weapon" && c1.beep_count == 1, "gun maps to weapon (1 beep)");
    const auto c2 = NcnnTask_MapCategory("  Explosive_01 ");
    require(c2.group_code == "weapon" && c2.beep_count == 1, "explosive maps to weapon (1 beep)");
    const auto c3 = NcnnTask_MapCategory("枪支");
    require(c3.group_code == "weapon" && c3.beep_count == 1, "Chinese weapon label maps to 1 beep");

    const auto c4 = NcnnTask_MapCategory("first_aid");
    require(c4.group_code == "supply" && c4.beep_count == 2, "first_aid maps to supply (2 beeps)");
    const auto c5 = NcnnTask_MapCategory("望远镜");
    require(c5.group_code == "supply" && c5.beep_count == 2, "Chinese binoculars label maps to 2 beeps");

    const auto c6 = NcnnTask_MapCategory("ambulance");
    require(c6.group_code == "vehicle" && c6.beep_count == 3, "ambulance maps to vehicle (3 beeps)");
    const auto c7 = NcnnTask_MapCategory("装甲车");
    require(c7.group_code == "vehicle" && c7.beep_count == 3, "Chinese armored vehicle maps to 3 beeps");

    const auto c8 = NcnnTask_MapCategory("banana");
    require(c8.group_code == "unknown" && c8.beep_count == 0, "unknown label safely gives 0 beeps");
}

static void testLabelsLoader()
{
    const char *path = "test_ncnn_labels_tmp.txt";
    {
        std::ofstream out(path);
        out << "  weapon \r\n\n  supply\nvehicle  \n";
    }
    std::vector<std::string> labels;
    require(NcnnTask_LoadLabelsFile(path, labels) && labels.size() == 3 &&
            labels[0] == "weapon" && labels[1] == "supply" && labels[2] == "vehicle",
            "labels.txt loader trims whitespace and skips blank lines");
    std::remove(path);
    require(!NcnnTask_LoadLabelsFile("nonexistent_labels_file_xyz.txt", labels),
            "missing labels.txt returns false");
}

static void testAsyncInferAndCommands()
{
    NcnnTaskConfig cfg;
    cfg.default_image_path = "/home/root/test.jpg";
    cfg.beep_on_ms = 20;
    cfg.beep_off_ms = 20;

    char reply[256] = {};
    require(!NcnnTask_HandleCommand("MOTOR_MODE,OPEN", reply, sizeof(reply)), "unrelated command passes through");
    require(NcnnTask_HandleCommand("INFER_TEST", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,INFER_TEST,NOT_STARTED") == 0,
            "INFER_TEST before start rejected");

    // Start without model (default offline stub) -> model not ready, beep still works
    NcnnTask_Start(cfg, [](const char *msg) {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        g_notifications.emplace_back(msg);
    });
    require(!NcnnTask_IsModelReady(), "without backend model is not ready");
    require(NcnnTask_HandleCommand("INFER_TEST", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,INFER_TEST,MODEL_NOT_LOADED") == 0,
            "INFER_TEST rejected cleanly when model missing");
    require(NcnnTask_HandleCommand("BEEP_TEST,0", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,BEEP_TEST,BAD_ARG") == 0,
            "BEEP_TEST rejects 0");
    require(NcnnTask_HandleCommand("BEEP_TEST,4", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,BEEP_TEST,BAD_ARG") == 0,
            "BEEP_TEST rejects 4");
    require(NcnnTask_HandleCommand("BEEP_TEST,2abc", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,BEEP_TEST,BAD_ARG") == 0,
            "BEEP_TEST rejects trailing garbage");
    require(NcnnTask_HandleCommand("BEEP_TEST,2", reply, sizeof(reply)) &&
            std::strcmp(reply, "OK,BEEP_TEST,2") == 0,
            "BEEP_TEST accepts valid count");
    require(waitForBeeps(1) && g_beep_counts[0] == 2, "BEEP_TEST triggers 2 beeps asynchronously");
    NcnnTask_Stop();

    // Start with custom mock inference backend
    {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        g_beep_counts.clear();
        g_notifications.clear();
    }
    NcnnTask_Start(cfg,
        [](const char *msg) {
            const std::lock_guard<std::mutex> lock(g_fake_mutex);
            g_notifications.emplace_back(msg);
        },
        [](const std::string &path, std::string &label, float &conf, std::string &err) -> bool {
            if (path == "/home/root/bad.jpg") {
                err = "IMAGE_READ_FAILED";
                return false;
            }
            if (path == "/home/root/gun.jpg") {
                label = "gun";
                conf = 0.9876f;
                return true;
            }
            if (path == "/home/root/ambulance.jpg") {
                label = "ambulance";
                conf = 0.9123f;
                return true;
            }
            label = "unknown_item";
            conf = 0.5000f;
            return true;
        });

    require(NcnnTask_IsModelReady(), "custom backend marks model ready");
    require(NcnnTask_HandleCommand("INFER_TEST,../etc/passwd", reply, sizeof(reply)) &&
            std::strcmp(reply, "ERR,INFER_TEST,BAD_PATH") == 0,
            "path traversal rejected");
    require(NcnnTask_HandleCommand("INFER_TEST,/home/root/gun.jpg", reply, sizeof(reply)) &&
            std::strcmp(reply, "OK,INFER_TEST,QUEUED") == 0,
            "valid INFER_TEST queued");
    require(NcnnTask_HandleCommand("INFER_TEST,/home/root/ambulance.jpg", reply, sizeof(reply)) &&
            std::strcmp(reply, "OK,INFER_TEST,QUEUED") == 0,
            "second INFER_TEST queued");
    require(NcnnTask_HandleCommand("INFER_TEST,/home/root/bad.jpg", reply, sizeof(reply)) &&
            std::strcmp(reply, "OK,INFER_TEST,QUEUED") == 0,
            "failing image test queued");
    require(NcnnTask_HandleCommand("INFER_TEST", reply, sizeof(reply)) &&
            std::strcmp(reply, "OK,INFER_TEST,QUEUED") == 0,
            "default path INFER_TEST queued");

    require(waitForNotifications(4), "all 4 async inference notifications arrived");
    require(waitForBeeps(2), "weapon (1) and ambulance (3) triggered beeps; error & unknown did not");
    {
        const std::lock_guard<std::mutex> lock(g_fake_mutex);
        require(g_notifications[0].find("INFER_RESULT,weapon,gun,0.9876") == 0, "weapon notification format");
        require(g_notifications[1].find("INFER_RESULT,vehicle,ambulance,0.9123") == 0, "vehicle notification format");
        require(g_notifications[2] == "ERR,INFER,IMAGE_READ_FAILED", "error notification format");
        require(g_notifications[3].find("INFER_RESULT,unknown,unknown_item,0.5000") == 0, "unknown notification format");
        require(g_beep_counts.size() == 2 && g_beep_counts[0] == 1 && g_beep_counts[1] == 3,
                "exact beep counts 1 and 3");
    }

    NcnnTask_Stop();
    require(!NcnnTask_IsModelReady() && g_beep_state.load() == 0, "stop resets model state and mutes buzzer");
}

int main()
{
    testCategoryMapping();
    testLabelsLoader();
    testAsyncInferAndCommands();
    std::puts("PASS: NCNN category mapping, labels loader, async worker, buzzer counts and command validation");
    return 0;
}
