# 开发记录

## 2026-12-14 · P1C 冠军版

- 在共享仓库提交 `49e046f` 上同步 2026-12-08 P1C 车端源码，`firmware/` 的 147 个文件逐个核对 SHA256，与 P1C 归档一致。保留原上位机、Windows 入口和首次导入清单。
- 同步对应离线测试及遥测、ROI 解析工具。测试默认读取 `firmware/`，输出写入 `build/tests/`。
- 本次执行 `bash tests/run-all-wsl-tests.sh`，9 套全部通过。虚拟机连接超时，本轮未重跑原生 OpenCV 测试和交叉编译，未部署或操作实车。

## 2026-10-20：首次整理共享仓库

- 按用户要求，从现有官方实车按键版整理独立副本，供图像与控制队友协作。
- 保留143个原文件的内容，重新组织为firmware、upper、tests及scripts/windows-original；增加协作、环境和来源说明。
- 新增纯编译与离线测试包装入口，保留原脚本本身，避免在整理中更改当前可运行工程。
- 排除旧方案、备份、截图录像、日志、压缩包、构建输出、虚拟机及个人凭据。
- 验证清单见baseline-manifest.json、verification.json；原AICar仓库及现场程序不随共享仓库的提交而更新。

## 2026-12-02：编码器诊断、运行时闭环控制框架与上位机快捷指令

- 驱动层新增三态 GPIO 读取（`Gpio_ReadValueChecked`）与结构化编码器寄存器采样（`full/low/ctrl/dir_raw/valid`），拆开浮点方向极性与比例系数，追踪双轮就绪状态，不阻断原有开环启动。
- 控制层改为运行时双模式（开机默认 `OPEN + STOP`，保留既有开环、左负右正电机映射和 2 秒实体按键发车），补全增量式 PI/PID（抗饱和、`0~4000` 硬限幅、`NaN/Inf` 防护）、基于舵机脉冲的目标速度差速、5ms 线程参数邮箱与停止代次并发治理，以及 10Hz 完整诊断日志。
- 在不改动原协议行为的前提下新增 5 条停车态严格校验指令（`MOTOR_MODE`、`MOTOR_SPEED`、`MOTOR_PID`、`MOTOR_DIFF`、`ENC_DIR`）与车端 `OK/ERR` ACK；`upper/web.html` 增加 10 个“点击填入、不自动发送”的快捷按钮。
- `firmware/app/src/image.cpp` 未做改动，图像队友可直接基于本提交开发赛道元素识别。
- 离线检查：Ubuntu VM 下 `run-closed-loop-tests.sh`、`run-button-tests.sh`、`run-image-tests.sh`（ASan/UBSan）及 LoongArch64 交叉编译均通过（TSan 因 VM 缺少运行库跳过）。
- 实车状态说明：板卡部署与默认 `OPEN + STOP` 停机中值回读已完成；`testall` 与实车日志已确认龙芯硬件 `full_buffer` 停转时会锁存旧值不归零，闭环模式尚待补充停转归零与滤波后再做架空/落地闭环验收。

## 2026-12-02（v2）：编码器停转超时归零、一阶低通滤波与里程累计

- 在 `encoder_driver` 中新增 `(full, low)` 连续 16 拍（80ms）不变判定停转归零（不拖 EMA 尾巴）、单拍尖峰限幅（`±2000`）与一阶低通滤波（`alpha=0.35`）；切换 `ENC_DIR` 时自动清零滤波历史。
- 新增双轮及平均里程累计接口（`Encoder_ResetDistance`、`Encoder_GetLeftDistance`、`Encoder_GetRightDistance`、`Encoder_GetAvgDistance`），停转期间零漂移，供后续斑马线冷却、圆环 1.5m 与终点 1.5m 停车使用。
- 10Hz 日志补充 `raw`、`stall`、`dist` 字段；`closed_loop_tests.cpp` 补齐停转边界、滤波、尖峰限幅与里程单测。
- 离线检查：Ubuntu VM 下全部 3 套 ASan/UBSan 离线测试与 LoongArch64 交叉编译均通过；尚未部署到板卡（待硬件排查 H 桥与左右插口后统一上板验收）。

## 2026-12-03：异步后台 NCNN 推理与蜂鸣器模块

- 新增有源蜂鸣器驱动（`driver/inc/beep_driver.h`、`driver/src/beep_driver.cpp`），支持可中断鸣响与退出自动静音；GPIO 初始化失败时自动降级为日志模拟，不阻断整车启动（`BEEP_GPIO_PIN` 默认 41，需按实车久久派 Linux GPIO 编号核对）。
- 新增后台异步 NCNN 推理任务（`app/inc/ncnn_task.h`、`app/src/ncnn_task.cpp`），独立单线程 + 有界队列，零阻塞 60fps 图像主循环与 5ms 控制中断；内置武器（1 声）/物资（2 声）/交通工具（3 声）中英文大小类映射及 `labels.txt` 自动加载；默认模型不存在时不影响循迹。
- 新增两条在线测试指令：`INFER_TEST[,图片路径]` 与 `BEEP_TEST,<1|2|3>`，推理完成后打印终端日志并回传 `INFER_RESULT,...` 到上位机。
- 图像队友后续在 `firmware/app/src/image.cpp` 识别到圆环后，可直接调用 `NcnnTask_TriggerInfer()` 触发后台推理与蜂鸣器响应。
- 离线检查：Ubuntu VM 下 `run-ncnn-task-tests.sh`、`run-closed-loop-tests.sh`、`run-button-tests.sh`、`run-image-tests.sh`（ASan/UBSan）及 LoongArch64 交叉编译均通过；尚未部署至板卡验收。
