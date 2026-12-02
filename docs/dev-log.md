# 开发记录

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
