#include "init.h"

#include <stdio.h>
#include <unistd.h>

#include "beep_driver.h"
#include "board_config.h"
#include "control.h"
#include "encoder_driver.h"
#include "image.h"
#include "motor_driver.h"
#include "ncnn_task.h"
#include "periodic_timer.h"
#include "servo_driver.h"
#include "telemetry_ring.h"

/**
 * @brief 初始化车端硬件、控制、通信、摄像头和周期中断。
 * @param command_callback 上位机指令回调函数。
 * @param program_running 主程序运行标志，用于在初始化重试期间响应 Ctrl+C。
 * @retval 0 初始化成功。
 * @retval -1 初始化失败。
 */
int systemInit(VehicleComm_CommandCallback command_callback,
               const std::atomic<bool> *program_running,
               bool enable_comm)
{
    if(Motor_Init() != 0)
    {
        printf("Motor_Init failed\n");
        return -1;
    }

    if(Servo_Init() != 0)
    {
        printf("Servo_Init failed\n");
        return -1;
    }

    if(Encoder_DriverInit() != 0)
    {
        printf("Encoder_DriverInit failed: OPEN remains available; CLOSED is disabled\n");
    }

    Control_Init();

    if(enable_comm)
    {
        if(VehicleComm_Init(UPPER_COMPUTER_IP, UPPER_COMPUTER_PORT) != 0)
        {
            printf("VehicleComm_Init failed\n");
            return -1;
        }

        if(VehicleComm_Start(command_callback) != 0)
        {
            printf("VehicleComm_Start failed\n");
            return -1;
        }
    }

    if(Beep_Init(BEEP_GPIO_PIN) != 0)
    {
        printf("Beep_Init failed on GPIO %d; buzzer will run in log-only mode\n", BEEP_GPIO_PIN);
    }

    NcnnTaskConfig ncnn_cfg;
    ncnn_cfg.param_path = NCNN_DEFAULT_PARAM_PATH;
    ncnn_cfg.bin_path = NCNN_DEFAULT_BIN_PATH;
    ncnn_cfg.labels_path = NCNN_DEFAULT_LABELS_PATH;
    ncnn_cfg.default_image_path = NCNN_DEFAULT_TEST_IMAGE_PATH;
    ncnn_cfg.watch_dir = NCNN_MODEL_IMAGE_DIR;
    ncnn_cfg.input_width = NCNN_DEFAULT_INPUT_WIDTH;
    ncnn_cfg.input_height = NCNN_DEFAULT_INPUT_HEIGHT;
    ncnn_cfg.beep_on_ms = BEEP_ON_MS;
    ncnn_cfg.beep_off_ms = BEEP_OFF_MS;
    NcnnTask_Start(ncnn_cfg, [](const char *msg) {
        if (msg != NULL) VehicleComm_SendText(msg);
    });

    while(Image_Init() != 0)
    {
        if(program_running == NULL || !program_running->load())
        {
            return -1;
        }
        printf("Camera_Init failed, retry...\n");
        sleep(1);
    }

    if(program_running != NULL && !program_running->load())
    {
        return -1;
    }

    if (!Telemetry_Start()) {
        fprintf(stderr, "Telemetry binary capture unavailable\n");
    }
    if(PeriodicTimer_InitMs(CONTROL_PERIOD_MS, Control_Update5ms) != 0)
    {
        Telemetry_Stop();
        printf("PeriodicTimer_InitMs failed\n");
        return -1;
    }

    return 0;
}
