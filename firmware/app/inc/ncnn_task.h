#ifndef APP_NCNN_TASK_H
#define APP_NCNN_TASK_H

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

struct NcnnCategoryResult {
    std::string group_code; // "weapon" | "supply" | "vehicle" | "unknown"
    std::string group_zh;   // "武器" | "物资" | "交通工具" | "未知"
    int beep_count;         // 1 | 2 | 3 | 0
};

struct NcnnTaskConfig {
    std::string param_path;
    std::string bin_path;
    std::string labels_path;
    std::string default_image_path;
    std::string watch_dir;
    int input_width = 64;
    int input_height = 64;
    int beep_on_ms = 180;
    int beep_off_ms = 150;
};

using NcnnNotifyCallback = std::function<void(const char *message)>;
using NcnnInferFunc = std::function<bool(const std::string &image_path,
                                         std::string &out_label,
                                         float &out_confidence,
                                         std::string &out_error)>;

/** Pure helpers (safe to unit-test offline without hardware or NCNN runtime). */
NcnnCategoryResult NcnnTask_MapCategory(const std::string &raw_label);
bool NcnnTask_LoadLabelsFile(const char *path, std::vector<std::string> &labels);

/** Background worker lifecycle (never blocks main camera loop or 5ms control tick). */
int NcnnTask_Start(const NcnnTaskConfig &config,
                   NcnnNotifyCallback notify_cb,
                   NcnnInferFunc custom_infer_fn = nullptr);
void NcnnTask_Stop(void);
bool NcnnTask_IsModelReady(void);

/** Non-blocking request submission (returns false if worker stopped or queue full). */
bool NcnnTask_TriggerInfer(const char *image_path = nullptr);
bool NcnnTask_TriggerBeep(int count);

/** True while an urgent ring inference + beep sequence is queued or running. */
bool NcnnTask_IsBusy(void);
/** True if a matching (mtime, size) cached inference result exists for image_path. */
bool NcnnTask_HasCachedResult(const char *image_path);

/** Strict text command handler for INFER_TEST, BEEP_TEST, BEEP_PIN, and MODEL_SIZE. */
bool NcnnTask_HandleCommand(const char *text,
                            char *reply,
                            size_t reply_size,
                            bool vehicle_running = false);

#endif /* APP_NCNN_TASK_H */
