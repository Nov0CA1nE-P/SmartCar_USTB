# SmartCar_USTB · VS Code 面试现场源码导航（交付物 C）

> **使用方式**：全部代码定位均指向校赛冠军固化版 **`P1C 650`**（`firmware/`）及启动脚本 `race_p1c.sh`。  
> - **MacBook Air 展示命令**：先在终端切到 `/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB`（或直接在展示网页里一键复制完整 `code -g` 命令）。  
> - **Windows 本机命令**：把前缀换成 `E:/VibeCoding/projects/AICar`。  
> - 若后续局部微调导致行号偏移，直接用每项给出的**唯一搜索关键词**在 VS Code 中 `Cmd+F / Ctrl+F` 秒级定位。

---

## 按展示顺序排列的 11 个核心源码位置

### 1. 非线性舵机 PD 与按帧滤波微分
- **文件路径**：`firmware/app/src/control.cpp`（[GitHub 第 480–537 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L480-L537)）
- **准确行号**：`480–537`（核心跳转锚点：`480`）
- **函数名**：`Control_ServoByTurningCenter`
- **唯一搜索关键词**：`g_servo_frame_elapsed`
- **值得展示的代码**：`new_frame`（`frame_seq != g_applied_center_seq`）门控、累计 `frame_dt` 限幅 `[0.001, 0.050]`、`0.75/0.25` 微分低通、超 10 拍断帧衰减、`Kp*e + Kp2*e*|e| + Kd*d_filt`、以及走廊死区从 `4` 放宽到 `7`。
- **打开后第一句话**：“为了解决 52 FPS 视觉与 200 Hz 控制拍不同步导致的微分尖峰，我们只在快照帧号 `center_seq` 变化时才按累计真实帧间隔更新 D 项并做低通滤波，同时用 `Kp2*e*|e|` 兼顾直道不抖与急弯打得进。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/control.cpp:480"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/control.cpp:480"`

---

### 2. 轮速前馈 + 四层抗饱和位置式 PI
- **文件路径**：`firmware/app/src/control.cpp`（[GitHub 第 553–652 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L553-L652)）
- **准确行号**：`553–652`（核心跳转锚点：`612`）
- **函数名**：`ComputeClosedWheelPwm`
- **唯一搜索关键词**：`kOverspeedFfFadeStart`
- **值得展示的代码**：`u_ff_raw = u0 + kv*target + ka*dtarget_dt`、超速 `8..36` 前馈淡出 `ff_scale`、`error > 45` 积分分离、`sat_high / sat_low` 条件冻结、`±1500` 积分贡献限幅、超速 `28` 清正积分、及超速 `>36` 入弯反刹分支（`593–610`）。
- **打开后第一句话**：“650 档高速下我们没有调用上面保留的 `Pid_CalcIncremental`，而是用前馈直接算出基础占空比，再用带四层抗积分饱和和超速前馈淡出的位置式 PI 补偿电压跌落与摩擦变化。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/control.cpp:612"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/control.cpp:612"`

---

### 3. 弯道减速、远端前瞻解耦、电子差速与直道轮差抑制
- **文件路径**：`firmware/app/src/control.cpp`（[GitHub 第 654–737 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L654-L737)）
- **准确行号**：`654–737`（核心跳转锚点：`654`）
- **函数名**：`Control_MotorBySpeed`
- **唯一搜索关键词**：`eff_corner_brake`
- **值得展示的代码**：直线走廊豁免近端弯减（`670–672`）、远端前瞻 `far_err > 26` 只收油不反刹（`674, 697`）、`target_left/right` 差速计算与 `MAX_CLOSED_SPEED=700` 硬封顶（`693–695`）、直道轮差 `>45` 两级抑差（`705–735`）及最终驱动符号映射 `{-pwm_l, pwm_r}`（`736`）。
- **打开后第一句话**：“这段负责把舵角、直线走廊、远端前瞻和左右电子差速串起来，特别之处在于把‘远端瞥见弯道只柔和收油’和‘真正大打角才开启弯刹’彻底解耦。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/control.cpp:654"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/control.cpp:654"`

---

### 4. 冠军版 `650` 档精确调参落地表
- **文件路径**：`firmware/app/src/control.cpp`（[GitHub 第 1241–1286 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L1241-L1286)）
- **准确行号**：`1241–1286`（核心跳转锚点：`1277`）
- **函数名**：`ApplyConfigCommandLocked`（`Command::Preset`）
- **唯一搜索关键词**：`case 650:`（注：代码为 `else` 分支对应 `650`，搜索 `g_mailbox.closed_max_pwm = 8500.0f` 最准确）
- **值得展示的代码**：`500/550/580/610/650` 五档参数对照，清楚展示 `650` 档：`base=650`、`curve_slow_k=0.47`、`diff_k=0.20`、`corner_brake=2400`、`ring_brake=5000`、`closed_max_pwm=8500`，以及通用 `Kp=1.85, Kp2=0.018, Kd=0.032`、`FF=650/6.2/0.25`。
- **打开后第一句话**：“这里是校赛夺冠版 `650` 档的全部真实参数表——和开机日志四舍五入打印的 `1.9/0.03` 不同，运行期严格按这里 `1.85 / 0.032 / 8500` 执行。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/control.cpp:1277"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/control.cpp:1277"`

---

### 5. 小 S 弯 25 斜率可行域直线走廊
- **文件路径**：`firmware/app/src/image.cpp`（[GitHub 第 2939–3109 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L2939-L3109)）
- **准确行号**：`2939–3109`（核心跳转锚点：`3024`）
- **函数名**：`calcTurningCenter`
- **唯一搜索关键词**：`g_straight_corridor_hold`
- **值得展示的代码**：`row 6..76` 近 `16%`/远 `11%` 余量内缩（`2981–2999`）、`bi=-12..12`（`25` 组斜率 `[-0.48, +0.48]`）反解截距区间求交（`3024–3066`）、连续 `2` 帧激活与平滑接管（`3077–3093`）、真急弯交集为空 `1` 帧瞬时退避（`3067–3072`）。
- **打开后第一句话**：“针对 W2 日志证实的小 S 弯上游视觉中心左右摆问题，我们在这里枚举 25 组斜率对安全余量后的可行区间求交集，只对确认能直线斜穿的路段接管中心。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/image.cpp:3024"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/image.cpp:3024"`

---

### 6. 无锁三缓冲快照 `LatestSnapshot<T>`
- **文件路径**：`firmware/app/inc/latest_snapshot.h`（[GitHub 第 11–40 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/latest_snapshot.h#L11-L40)）
- **准确行号**：`11–40`（核心跳转锚点：`19`）
- **函数名**：`LatestSnapshot<T>::Publish` / `LatestSnapshot<T>::Read`
- **唯一搜索关键词**：`middle_.exchange(back_ | kDirty`
- **值得展示的代码**：编译期 `is_trivially_copyable` 与 `is_always_lock_free` 静态断言、以及仅 12 行实现读端零互斥锁交换完整快照的逻辑（同时说明写端需外部互斥串行）。
- **打开后第一句话**：“视觉线程和控制线程频率不同，我们用这个 30 行的三缓冲模板保证 `5 ms` 控制拍读端 100% 无锁拿到整包一致的中心与走廊标志，绝不会读到一半新帧配一半旧帧。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/inc/latest_snapshot.h:19"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/inc/latest_snapshot.h:19"`

---

### 7. 5ms 软实时定时线程与 `SCHED_FIFO`
- **文件路径**：`firmware/ZF/zf_driver/zf_driver_pit.cpp`（[GitHub 第 67–117 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/ZF/zf_driver/zf_driver_pit.cpp#L67-L117)）
- **准确行号**：`67–117`（核心跳转锚点：`67`）
- **函数名**：`ConfigureRealtimeThread` / `Pit_timer::timerLoop`
- **唯一搜索关键词**：`PR_SET_TIMERSLACK`
- **值得展示的代码**：`PR_SET_TIMERSLACK=1`、`SCHED_FIFO(60)`、`mlockall` 尽力而为配置、`clock_nanosleep(TIMER_ABSTIME)` 绝对唤醒及超限跳拍不突发追赶（`114–116`）。
- **打开后第一句话**：“这里是 `200 Hz` 控制循环的真实定时器线程，配置了 `TIMER_ABSTIME` 和尽力而为的 `SCHED_FIFO/mlockall`——不过我们很清楚它运行在标准 Linux 且有同步 I/O，属于低抖动软实时而不是硬实时。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/ZF/zf_driver/zf_driver_pit.cpp:67"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/ZF/zf_driver/zf_driver_pit.cpp:67"`

---

### 8. 200Hz 主控制拍、主动电制动与 TOCTOU 防护
- **文件路径**：`firmware/app/src/control.cpp`（[GitHub 第 826–996 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L826-L996)）
- **准确行号**：`826–996`（核心跳转锚点：`880`）
- **函数名**：`Control_UpdateTick`
- **唯一搜索关键词**：`kBrakeStopSpeed`
- **值得展示的代码**：环停/终点统一制动（`862`）、8 拍斜坡至 `5000`（`890–892`）、`speed_f <= 15.0` 单拍立即释压防倒拖 + 3 拍锁死（`898–902`）、双侧 `±900` 平衡防甩尾（`931–936`）以及 `Motor_SetPwm` 前后双校验 TOCTOU 保护（`965–990`）。
- **打开后第一句话**：“每 5 毫秒的主控制拍最后都在这里收口：重点是靶环和终点共用的电制动，一旦单轮降到 15 以下当拍立刻撤掉反刹防止车模倒转，并且写 PWM 前后都会复核运行代币。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/control.cpp:880"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/control.cpp:880"`

---

### 9. 200Hz 无锁 SPSC 遥测环形队列
- **文件路径**：`firmware/app/inc/telemetry_ring.h`（[GitHub 第 65–108 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/telemetry_ring.h#L65-L108)）
- **准确行号**：`65–108`（核心跳转锚点：`72`）
- **函数名**：`TelemetryRing::Push` / `TelemetryRing::Pop`
- **唯一搜索关键词**：`kCapacity = 2048`
- **值得展示的代码**：`160 B` 定长 `TelemetryRecord` 静态布局断言（`56–58`）、`2048` 槽（`10.24 s`）幂次掩码索引、以及 `alignas(64)` 缓存行隔离消除生产者与消费者伪共享。
- **打开后第一句话**：“为了拿到全圈 200 Hz 数据又不影响控制节拍，我们在 5 ms 线程里只做无锁 `Push` 到这个缓存行对齐的 SPSC 队列，由低优先级线程每 100 ms 批量落盘。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/inc/telemetry_ring.h:72"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/inc/telemetry_ring.h:72"`

---

### 10. 编码器滤波、停滞与失效隔离保护
- **文件路径**：`firmware/driver/src/encoder_driver.cpp`（[GitHub 第 68–115 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/driver/src/encoder_driver.cpp#L68-L115)）
- **准确行号**：`68–115`（核心跳转锚点：`68`）
- **函数名**：`SampleChannel` / `Encoder_UpdateDt`
- **唯一搜索关键词**：`ENCODER_STALL_TIMEOUT_TICKS`
- **值得展示的代码**：硬件读错时 `ResetFeedback` 保持 `raw.valid=0`、而持续停转 16 拍（`80 ms`）仅置 `stalled=1` 归零却维持 `raw.valid=1`，配合 `0.35 / 0.65` 指数低通滤波与 `ClampControlDt`。
- **打开后第一句话**：“编码器驱动特意把‘停车没脉冲的合法停滞’和‘传感器断线或 GPIO 读错的无效故障’拆开处理，避免发车静止或刹停时误触发故障急停。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/driver/src/encoder_driver.cpp:68"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/driver/src/encoder_driver.cpp:68"`

---

### 11. NCNN 异步队列与元数据预推理缓存
- **文件路径**：`firmware/app/src/ncnn_task.cpp`（[GitHub 第 247–280 行](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/ncnn_task.cpp#L247-L280) / [WorkerLoop 430–463](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/ncnn_task.cpp#L430-L463)）
- **准确行号**：`247–280, 430–463`（核心跳转锚点：`247`）
- **函数名**：`ExecuteJob` / `WorkerLoop`
- **唯一搜索关键词**：`StatFileKey`（`ExecuteJob` 缓存命中） / `g_preinfer_jobs`（`WorkerLoop` 双队列）
- **值得展示的代码**：`StatFileKey(mtime, size)` 预推理缓存命中直接跳过 `RunDefaultInfer`、推理前后双重 `stat` 一致性检验防半截图片、以及 `g_jobs` 优先于 `g_preinfer_jobs` 出队（但单线程不抢占进行中推理）。
- **打开后第一句话**：“NCNN 推理线程绑在 `SCHED_IDLE` 且强制单线程，发车前后台通过 `inotify` 预推理并用修改时间与文件大小做缓存键，环停现场命中后能把读取耗时压到 0.1 ms。”
- **快捷定位命令**：
  - macOS: `code -g "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB/firmware/app/src/ncnn_task.cpp:247"`
  - Windows: `code -g "E:/VibeCoding/projects/AICar/firmware/app/src/ncnn_task.cpp:247"`

---

## 补充快速跳点速查（视追问随时打开）

| 追问方向 | 相对路径（含 GitHub 精确行链接） | 锚点行 | 唯一关键词 |
| :--- | :--- | :---: | :--- |
| 主入口与 `--race` / `--preset` | [`app/src/main.cpp`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/main.cpp#L444-L585) | `444` | `Control_ApplySpeedPreset` |
| 实体按键 `0xff` 哨兵 | [`app/inc/start_button.h`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/start_button.h#L12-L40) | `12` | `DecodeStartButtonRead` |
| 单遍镜像 + 全局 Otsu | [`app/inc/image_preprocess.h`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/image_preprocess.h#L10-L53) | `10` | `ComputeOtsuThreshold` |
| 靶环 11×11 积分图局部自适应 | [`app/inc/ring_detector_fast.h`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/ring_detector_fast.h#L198-L215) | `200` | `kRadius = 5` |
| LoongArch 构建与禁用 fast-math | [`CMakeLists.txt`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/CMakeLists.txt#L1-L67) | `1` | `fno-math-errno` |
| 离线纯编译与离线测试入口 | [`scripts/build-only.sh`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/scripts/build-only.sh#L1-L6) | `1` | `cmake -S` |
