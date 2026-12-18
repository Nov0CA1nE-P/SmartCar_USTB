# SmartCar_USTB · 校赛冠军作品面试讲解手册（交付物 B）

> **用途说明**：本手册全部技术结论、参数、行号与数据均直接核自校赛冠军固化版本 **`P1C`（`PRESET=650`）** 真实源码与本地归档实测日志。配套网页版展示台请直接浏览器打开 [index.html](index.html)，源码现场定位请配合 [vscode-source-guide.md](vscode-source-guide.md)。

---

## 一、冠军版本真源与边界速查

### 1.1 版本对照表（绝不把实验分支混成冠军版）

| 项目分支 | 源码根目录 | 角色定位 | 关键特征与禁止混用点 |
| :--- | :--- | :--- | :--- |
| **`P1C`（正式夺冠版）** | `firmware/` | **12 月 13 日总决赛实际跑圈夺冠版本**（`PRESET=650`） | 板端 `/home/root/project-official-p1c-20261208`，三端一致 SHA256 `aeb7f4ac4c38226621bda1a52c2cc7ed3af4d61240431c011ab8b68f19160d75`，`ZEBRA_DELAY=0`，速度分段主动电制动。 |
| **`R6`（后期实验线）** | `R6 实验线（未纳入本冠军单仓）` | 仓库 `README.md` 所指的最新版本，赛前梯度为 `R6 580 → R6 610 → P1C 650` | 新增 `far_ring_candidate.h` 远环候选、650 二环转向柔化、首环预减速 `590`、580/650 避障辅助、580/610 环刹 `+400`、`ZEBRA_DELAY=120`。**均不属于冠军版 P1C。** |
| **`P1D`（后期实验线）** | `P1D 实验线（未纳入本冠军单仓）` | 通用测试脚本 `run-all-wsl-tests.sh` 默认指向目标 | 将 `control.cpp` 制动改写为参考减速度 `1450` 滑移率制动、`p1_ff_pi_tests.cpp` 多 1 项等效制动力测试。**不属于冠军版 P1C。** |

- **正式成绩（队伍 `A10 突然的陀螺`）**：第二十届校赛「雁过观碑」组总决赛 **`26.733`**（赛道折合满分 **`100`**，领先第 2 名 `A05 豆包队` `28.556` 达 `1.823 s`；硬件考核折合 `85.59`；综合 **`97.839`**，**第 1 名 · 特等奖**）。
- **四态证据区分原则**：以下每项技术均显式区分 **源码存在** / **冠军版启用** / **离线测试通过**（注明测于 R6 或 P1D）/ **实车验证通过**。

### 1.2 个人贡献与 AI 协作诚实边界

- **已核实个人贡献**：① 现场识别并反馈“正指令倒车 / 转向极性 / 小 S 弯外漂 / 首环停点偏远”等真实物理现象；② 主导硬件隔离与分层验收（排查 `testall` 周期冲突、`Motor_SetPwm(-pwmL, pwmR)` 符号边界、`KEY_BEGIN` `0xff` 哨兵检验）；③ 结合 `w2-session2-610.log` 与 `5 ms` 遥测提出“上游目标摆动 vs 控制器过激”竞争假设并定位 `580` 档 `PWM=5500` 饱和瓶颈；④ 制定赛前 `R6 580 → R6 610 → P1C 650` 梯度策略并在 AI 建议跑 `R5 610` 时拍板选用经过完整全圈回归的 `P1C 650` 夺冠。
- **AI 辅助边界**：Codex / Antigravity 辅助起草直线走廊、前馈 PI、无锁快照等 C++ 代码与 Python 解码脚本，核心方案选择、实验设计、日志验收与版本冻结由本人把关。
- **待补充与待确认**：`main` 分支于 12 月 14 日集中入库（仅见 `c529c0b`、`e38a6a8`），无法仅凭 `git log` 证明逐日每人行数；12 月 13 日决赛 `26.733` 未留存原始 `.bin` 遥测，且不能对其再扣 `8 s`。

---

## 二、三套现场展示路线

### 路线 1：60 秒快速介绍（适合开场破冰）
- **0:00–0:25（首页 KPI + 个人定位）**：“学长学姐好，我在刚结束的校赛「雁过观碑」组拿了特等奖第一（`A10 突然的陀螺`，总决赛 `26.733`、赛道满分 `100`）。硬件平台是龙芯 LS2K0300，我主要负责运动控制、系统集成、实车调试与日志排障，最终上场用的是固化校验版本 `P1C 650`。”
- **0:25–1:00（点击首页数据流 SVG）**：“整车架构是两条并行异步循环：主线程 ~52 FPS 跑 `160×97` ROI Otsu 搜线和 25 斜率直线走廊，通过无锁三缓冲 `LatestSnapshot` 传给 `200 Hz`（`5 ms`）控制线程；控制端用非线性 PD 打舵机，用前馈 + 抗饱和 PI 结合电子差速驱动双轮，同时异步把 160 B 遥测写盘供离线排查。”

### 路线 2：3 分钟核心作品展示（面试推荐默认路线）
1. **0:00–0:30｜首页总览**：点明 `P1C 650` 冠军身份、双循环数据流与版本隔离意识。
2. **0:30–1:10｜模块 1（非线性 PD）**：切到展示台模块 01，滑一下“演示 1A”解释 `Kp*e + Kp2*e|e|` 兼顾直道稳与急弯狠，重点讲 `center_seq` 按新帧更新 D 项解决 `52 FPS` 与 `200 Hz` 异步微分尖峰。
3. **1:10–1:55｜模块 2（前馈 + PI 与差速）**：切到模块 02，用“演示 2A / 2C”讲 `650 + 6.2r + 0.25r'` 前馈 + 四层抗积分饱和、超速前馈淡出和电子差速，主动说明源码保留了 `Pid_CalcIncremental` 但 650 档并未调用它。
4. **1:55–2:35｜模块 3 + 4（小 S 弯日志破案与直线走廊）**：展示 `w2-session2-610.log` 第 52/54 行证据（`0.2 s` 内 `center` 从 `112` 甩到 `48`），演示“演示 4” 25 斜率可行域求交如何斜穿小 S 弯并在真急弯 1 帧退出。
5. **2:35–3:00｜模块 5/6 与收尾**：一句话点出三缓冲、电制动单拍 `<=15` 释压防倒拖、以及赛前弃用新实验分支锁定 `P1C 650` 夺冠的决策。

### 路线 3：5～8 分钟技术深入展示（学长深度拷问专用）
1. **0:00–0:45**：首页架构 + 个人/AI 协作分工说明。
2. **0:45–1:45**：模块 01 + 演示 1A/1B + VS Code 定位 `Control_ServoByTurningCenter`（`control.cpp:480`）。
3. **1:45–3:00**：模块 02 + 演示 2A/2C + VS Code 定位 `ComputeClosedWheelPwm`（`control.cpp:553`）与 `PRESET=650`（`control.cpp:1277`）。
4. **3:00–4:15**：模块 03 三起实车排障故事（`50000 vs 10000` PWM 冲突、`580` 档 `5369/5500` 饱和、`W2` S 弯振荡）+ 12 月 8 日分层遥测指标（强调剔除待机段后运行期 P99=`5064 µs`、max=`5237 µs`）。
5. **4:15–5:20**：模块 04 演示 4 + VS Code 定位 `calcTurningCenter`（`image.cpp:3024`）。
6. **5:20–6:30**：模块 05 演示 5A（三缓冲步进）+ 演示 5B（双时间轴）+ VS Code 定位 `latest_snapshot.h:19` 与 `zf_driver_pit.cpp:67`（主动讲清为什么只是软实时与局部无锁）。
7. **6:30–7:30**：模块 06 + VS Code 定位 `Control_UpdateTick` 制动段（`control.cpp:882`）与 `encoder_driver.cpp:68`（停滞 vs 失效）。
8. **7:30–8:00**：展示版本边界、缺失证据清单与入队后技术改进规划。

---

## 三、核心技术详解（按现场展示重要性排序，共 10 项）

### 1. 非线性舵机 PD 控制与按帧滤波微分

1. **技术名称**：非线性舵机 PD 控制与基于视觉帧号的微分低通滤波
2. **解决的实际问题**：① 线性 P 调大直道摆、调小急弯冲；② 视觉 ~52 FPS 与控制 200 Hz 异步导致每 4 拍出现一次微分脉冲尖峰。
3. **基本原理**：
   - 误差 $e = \text{center\_f} - 80$，输出 $u = K_p e + K_{p2} e|e| + K_d d_{\text{filt}}$（`PRESET=650`：$K_p=1.85, K_{p2}=0.018, K_d=0.032, K_i=0$）。
   - 仅当快照帧序号 `frame.center_seq` 变化时，用累计帧间隔 $\Delta t_f = \text{clamp}(\text{elapsed}, 0.001, 0.050)$ 算 $d_{\text{raw}} = \text{clamp}((e - e_{\text{last}})/\Delta t_f, -1000, 1000)$，经 $d_{\text{filt}} \leftarrow 0.75 d_{\text{filt}} + 0.25 d_{\text{raw}}$ 滤波；连续超过 10 拍（`>50 ms`）无新帧则每拍衰减 $0.75$ 倍。
   - 死区默认 `4`（直线走廊激活时扩至 `7`），输出夹在 `[-160, +160]`，映射到 `pulse = 1600 - round(u) ∈ [1440, 1760]`。
4. **相关源码**：[`firmware/app/src/control.cpp:480-537`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L480-L537)（`Control_ServoByTurningCenter`），参数配置 [`control.cpp:1242-1244`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L1242-L1244)。
5. **30 秒口头版**：“舵机环误差来自图像中心偏离 80 的列差。我们用 `Kp*e + Kp2*e|e|` 做到小偏柔和、大偏猛打；为了避免 200 Hz 控制拍对 52 FPS 视觉图连续算出 3 拍 0 差分和第 4 拍尖峰，D 项只在帧号 `center_seq` 更新时按真实帧间隔重算，并做 0.75/0.25 低通和断帧衰减。”
6. **1～2 分钟深入版**：展开公式参数（`1.85 / 0.018 / 0.032`）、解释启动摘要日志将 `1.85` 格式化打成 `1.9` 的细节；讲清 `Pid_CalcPosition`（488 行）在所有预设下被绕过、`ki=0` 仅留空壳、以及进入直线走廊后死区自动放宽到 `7` 的防微振配合；对比 R6 在二环时增加的柔化限幅，明确 P1C 冠军版不包含该逻辑。
7. **高频追问与参考回答**：
   - *Q1：为什么不直接在 5 ms 里用 `dt=0.005` 算 D？* → 分母缩小约 4 倍且多数拍分子为 0，换帧一拍会产生 4 倍尖峰脉冲，把高频二值化抖动直接放大传给舵机。
   - *Q2：相机突然卡顿超过 50 ms 怎么处理？* → `g_ticks_since_center_frame > 10` 后每拍乘 `0.75` 衰减旧微分，且读图失败时 `Control_InvalidateVision` 不推进 `center_seq`、只清空远弯和走廊标志。
   - *Q3：为什么不加舵机积分项 I？* → 舵机本身无角度回读且有机械回正滞后，在高速赛道加积分极易引起大超调和 S 弯画龙。
8. **最容易说错的细节**：① 把 `Pid_CalcPosition` 说成当前在跑的函数（实际被绕过）；② 按启动打印的 `1.9 / 0.03` 去算（源码精确值是 `1.85 / 0.032`）；③ 把 R6 的二环转向柔化当成 P1C 的功能。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `image.log`、`servo.log`）｜实车验证✓（Dec 8 `p1c-650-full` 4,565 驱动拍零丢线）。
10. **前置知识**：离散微分与时间常数、一阶 IIR 指数低通滤波器、位置式 PID 与死区非线性。

---

### 2. 前馈 + 抗饱和 PI 双轮速度闭环与电子差速

1. **技术名称**：双轮独立前馈 + 抗积分饱和位置式 PI 与电子差速控制
2. **解决的实际问题**：① 电池掉压/坡度变化导致开环跑不稳；② 纯 PI 在 650 档加速滞后、PWM 触顶积分 windup 超调；③ 弯道内外轮距不同引起干涉打滑。
3. **基本原理**：
   - 前馈：$u_{\text{ff,raw}} = 650 + 6.2 r + 0.25 \cdot \text{clamp}(\frac{r_k - r_{k-1}}{dt}, -2000, 2000)$（`r>10`），当超速 `v-r > 8` 时按 $(1 - \frac{\text{overspeed}-8}{28})$ 线性淡出到 0（于 36 归零）。
   - PI 抗饱和：$K_p=8, K_i=15$；① 高低端触顶条件冻结；② `ff_active && e > 45` 积分分离；③ $|K_i I| \le 1500$ 硬限幅；④ `e < -15` 时 2.5 倍加快积分退减，`v-r > 28` 清零正积分。
   - 电子差速与反刹：$s = \text{clamp}(\frac{1600-\text{pulse}}{160}, -1, 1)$，$\text{diff} = \text{clamp}(0.20 s, -0.30, 0.30)$，左右目标 $v_{\text{des}}(1 \pm \text{diff}) \in [0, 700]$。允许弯刹且 `v-r > 36`、实测 `v > 60` 时执行 $-(v-r-36)\cdot 11.5$（P1C 650 上限 `2400`）。
   - 直道防打滑抑差：$|s| \le 0.20$ 且均速 $>50$、轮速差 $>45$ 时两级削减快轮 PWM（限幅削减最高 `0.45*8500` + 后置扣减最高 `1500`）。
4. **相关源码**：`ComputeClosedWheelPwm`（[`control.cpp:553-652`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L553-L652)）、`Control_MotorBySpeed`（[`control.cpp:654-737`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L654-L737)）、`PRESET=650`（[`control.cpp:1277-1284`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L1277-L1284)）。
5. **30 秒口头版**：“虽然源码保留了增量式 PID，但 P1C 650 实际跑的是前馈 + 抗饱和位置式 PI：前馈 `650 + 6.2r` 直接给出基础推力，PI 负责补摩擦和掉压，并用条件冻结、大于 45 积分分离、正负 1500 限幅和超速前馈淡出防止饱和过冲；再叠加 0.20 电子差速和单轮 700 封顶。”
6. **1～2 分钟深入版**：带出 12 月 4 日从 550 提档到 580 时加速 PWM 已到 `5369/5500` 饱和的真实教训，解释为什么 P1C 650 把驱动上限放到 `8500` 并用前馈缩短上升时间；详细走一遍手算例（`s=0.6` 时减速后 `497.25`，左右目标 `556.92 / 437.58`；平速 `650` 差 `30` 时 `u_ff=4680, P=240`）；同时点明 `speed_ramp_step=0` 与 `motor kd=0` 在 650 档并未启用。
7. **高频追问与参考回答**：
   - *Q1：白板常写增量式 PID，为什么你们实车不用 `Pid_CalcIncremental`？* → 增量式从零起拉高目标时需靠多拍累积，高速提档响应不如“前馈直达工作点 + PI 细修”果断，且位置式更容易实现积分分离与超速清正积分。
   - *Q2：前馈为什么超速时还要淡出？* → 入弯目标 `r` 突降但仍大于 10，若保留全额前馈会把车继续往前推，淡出后才方便自然收油或切入弯道反刹。
   - *Q3：直道单轮差 >45 触发抑制是否就等于抓地滑移率闭环？* → 不是。它只是基于左右编码器速度差的经验限幅保护，没有真实车速与滑移率观测量，切弯回正瞬间也可能短暂触发。
8. **最容易说错的细节**：① 误以为 650 档调用了 `Pid_CalcIncremental`；② 把驱动上限 `8500`、入弯反刹 `2400`、环停制动 `5000` 混在一起；③ 忘记实际底层映射是 `Motor_SetPwm(-pwm_l, pwm_r)`。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `p1-ff-pi` 5/5 PASS：0->610 上升 `0.320s` 超调 `4.75%`）｜实车验证✓（Dec 8 `p1c-650-full` 全圈闭环跟速）。
10. **前置知识**：前馈复合控制（2-DOF 控制）、积分饱和机理与抑制、阿克曼几何差速概念。

---

### 3. 实车遥测排障方法论（PWM 冲突、饱和定位与小 S 弯破案）

1. **技术名称**：基于 200 Hz 二进制遥测与竞合假设的实车故障诊断体系
2. **解决的实际问题**：① 10 Hz 串口文本丢掉瞬态细节；② 避免凭经验盲目改 PID 掩盖上游视觉或硬件底层 bug；③ 分离待机抖动与行进期真实周期分布。
3. **基本原理**：先构造互为竞争的物理假设（硬件极性/PWM 基准、上游视觉目标摆动、控制器增益过激、执行器饱和），再对照 `AICRTEL1`（43 字段 `160 B`）和 `AICRROI1`（`160×97` 帧）的时间对齐记录证伪错误假设。
4. **相关源码与工具**：[`decode_telemetry.py:11-39`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/tests/decode_telemetry.py#L11-L39)、[`inspect_roi_recording.py`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/tests/inspect_roi_recording.py)；本地归档日志：`docs/logs/w2-session2-610.log`、`docs/logs/p1c-650-full-20261208/`、`docs/电机PWM排查-2026-10-20.md`、`docs/决赛提速优化规划-2026-12-04.md`。
5. **30 秒口头版**：“调车时我们不靠瞎改 PID 碰运气，而是把问题拆成竞争假设用数据破案。比如 W2 过小 S 弯车身左右扭、明显掉速，按直觉会降舵机 Kp；但拉出日志看相邻 0.2 秒的两行，视觉中心直接从 112 甩到 48，证明是上游轨迹本身在摆，盲降 Kp 只会让后面的急弯冲出赛道。”
6. **1～2 分钟深入版**：串联三个经典实测案例：① 10 月排查 `testall`（10000 ns）与官方（50000 ns）PWM 周期冲突、确认 `Motor_SetPwm(-pwmL, pwmR)` 与按键 `0xff` 哨兵；② 12/04 发现 `580` 没比 `550` 快是因为加速 PWM 到 `5369/5500` 触顶；③ 12/08 `P1C 650` 调试圈按“全文件 75,038 拍（max 26.75 ms 在待机态）”与“有效跑圈 4,971 拍（P99=5.064 ms, max=5.237 ms）”分口径统计，并按 v2.1 规则核算出 `24.587 s` 最公平跨圈基础时与满奖前提。
7. **高频追问与参考回答**：
   - *Q1：如果直道左右摆，怎么用数据区分视觉跳变、D 噪声和机械虚位？* → 先回放 ROI 看 `center` 跳不跳（排除/确认假设 A）；若 `center` 平但 `pulse` 跳，查 `center_seq` 间隔和 D（假设 B）；若指令都平车身仍摆，检查舵机机械连杆虚位（假设 C）。
   - *Q2：Dec 8 日志 `drops=0` 且 `period` 均值 `5000.77 µs`，能证明系统硬实时零丢线吗？* → 不能。`drops=0` 只代表遥测内存环形队列没溢出，视觉不丢线要看 `NoLine=0` 与录像；均值会掩盖尾部，必须看有效运行态的 P99/max。
   - *Q3：为什么 12 月 8 日能算 16.587 s，而不能从决赛 26.733 里再减 8 s？* → `24.587 - 8 = 16.587 s` 是对 Dec 8 调试圈的理论满奖推算（且缺前轴距环心厘米数实测）；12 月 13 日决赛 `26.733` 是独立正式记录，不能再减一次。
8. **最容易说错的细节**：① 把全文件未发车时的 `26754 µs` 毛刺说成跑圈中卡顿；② 对 `26.733` 再次扣减 8 秒；③ 忘记 `w2` 日志中 `pwm_cmd=+50/-227` 在左负右正规则下实际代表反向刹车。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（`p1-replay` 0 错配、`decode_telemetry.py` 校验）｜实车验证✓（上述 3 份实车日志与 Dec 8 12 MB 二进制遥测）。
10. **前置知识**：统计学分位数（P50/P95/P99）与分母切片、控制诊断与系统辨识思维。

---

### 4. 小 S 弯可行域直线走廊与远近前瞻速度规划

1. **技术名称**：25 斜率多行净空交集直线走廊与远近前瞻解耦规划
2. **解决的实际问题**：① 小 S 弯路径其实可直线斜穿，但逐行中线随弯扭动造成频繁舵机往复与误减速；② 简单中线平滑会在前方真急弯处失真冲出赛道。
3. **基本原理**：
   - 取 `row 6..76`（近段 `>=26` 行、远段 `>=14` 行）且非十字/障碍/斑马/靶环路；近端（`<=50`）扣余量 `max(5, 0.16*est_w)`、远端（`51..76`）扣 `max(3, 0.11*est_w)`。
   - 在 `b ∈ [-0.48, +0.48]` 共 25 个斜率上，对 $x(r) = a + b(r-40)$ 逐行求截距交集 $[lo, hi]$，要求 `x_near ∈ [25, 135]`、`a_pick ∈ [45, 115]`、`clr >= 2.0 px`，连续 2 帧成立激活、任一帧不满足立即 1 帧退回。
   - 激活后输出平滑 $a_{\text{out}}$ 替代 `turning_center_f`、视觉清零 `far_curve_error`、控制端豁免近端弯减和弯刹（保留差速）。非走廊时用 `52~76` 行远端偏差 `far_err > 26 px` 柔化目标速度，但不触发弯道反刹。
4. **相关源码**：[`image.cpp:2939-3109`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L2939-L3109)（`calcTurningCenter`）、[`image.cpp:2920-2937`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L2920-L2937)（`far_curve_error`）、[`control.cpp:670-697`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L670-L697)。
5. **30 秒口头版**：“小 S 弯之所以抖，是因为中线跟着弯扭，但走廊其实很宽。我们在第 6 到 76 行赛道边界里各缩一圈安全余量，枚举 25 个斜率求能笔直通过的公共截距交集。连续两帧算得出来就用最优直线替代扭曲中线，一旦前方来真急弯交集变空就一帧瞬间退出。”
6. **1～2 分钟深入版**：解释斜率基准行选在 `r0=40`、近段与远段差异化余量、以及单侧贴边丢线时只丢弃被裁边约束而不直接否决整个走廊；讲清“时间滞回评分”（激活中加大对斜率变化 `14.0*|b-b_prev|` 的惩罚防走廊自身跳斜率）；同时坦诚交代仓库缺乏单变量 A/B 圈速实测，以及走廊目前工作在像素坐标系未做 IPM。
7. **高频追问与参考回答**：
   - *Q1：遇到真正的大急弯，走廊会不会误把车拉直冲出去？* → 不会。要求第 51~76 行远段至少有 14 行有效门框约束且净空 `>=2.0 px`，大急弯远段边界急速偏移会让所有 25 组斜率的 `[lo, hi]` 交集为空，当帧立刻退回普通加权中心并进入急弯减速。
   - *Q2：远端前瞻提示 `far_curve_error` 为什么在控制端故意不许触发反刹？* → 直道末尾刚瞥见远处来弯时车身还是正的，此时猛踩反向电刹车会破坏直线加速姿态甚至侧滑；所以代码特意限制只有实打实打角/障碍/终点进场才开 `eff_corner_brake`。
   - *Q3：单侧边沿贴到图像边界（丢了一边线）走廊能用吗？* → 能。`l <= 2` 或 `r >= 157` 时只跳过对应那一侧的不等式约束，另一侧照常约束，并按经验宽度公式兜底余量计算。
8. **最容易说错的细节**：① 说成是在做全图逆透视（IPM）地面投影计算（P1C 无 IPM）；② 误说走廊接管时会关闭电子差速（只关近端弯减和弯刹，差速仍开）；③ 夸大宣称某单变量省了 exact 秒数。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `replay.log` 13 组实车录像回放通过）｜实车验证✓（Dec 8 `p1c-650-full` 1,549 拍激活、403 去重帧偏心 `10.725 -> 10.293 px`，典型帧 `103.59 -> 83.635` 舵机稳在 `1600`）。
10. **前置知识**：线性不等式半平面求交、线性规划可行域直觉、像素透视宽度变化特性。

---

### 5. 200Hz 软实时控制与三缓冲 / 环形队列并发架构

1. **技术名称**：用户态软实时双循环、`LatestSnapshot<T>` 三缓冲与 SPSC 遥测架构
2. **解决的实际问题**：① 52 FPS 图像耗时波动与 200 Hz 控制定时解耦；② 防止多线程并发读写视觉结构体产生撕裂；③ 避免写盘与串口打印阻塞 5 ms 控制节拍；④ 防止发车/停机/按键/编码器故障竞态。
3. **基本原理**：
   - `Pit_timer::timerLoop` 配置 `PR_SET_TIMERSLACK=1`、`SCHED_FIFO(60)`、`mlockall`（忽略返回值，尽力而为软实时），使用 `CLOCK_MONOTONIC` + `TIMER_ABSTIME` 绝对唤醒，超时跳拍；`ClampControlDt` 把实际间隔限在 `[1ms, 50ms]`。
   - `LatestSnapshot<T>` 用 3 个静态槽位和原子 `middle_`（`acquire/acq_rel`）实现读端 100% 无锁读取，写端多写者由外部互斥锁串行。
   - `TelemetryRing` 为 2048 槽 SPSC 队列，`head_/tail_/drops_` 各自 64 B 对齐避免伪共享；消费线程每 100 ms 批量落盘 160 B 定长记录。
   - `StartButtonController` 单 32 位原子变量打包 `(generation<<2)|kPending|kRunning`，CAS 原子仲裁 2 s 发车与 `STOP` 抢占；`g_run_generation` 隔离跨局元素残留。
4. **相关源码**：[`latest_snapshot.h:11-40`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/latest_snapshot.h#L11-L40)、[`zf_driver_pit.cpp:67-117`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/ZF/zf_driver/zf_driver_pit.cpp#L67-L117)、[`telemetry_ring.h:65-108`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/telemetry_ring.h#L65-L108)、[`start_button.h:22-125`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/start_button.h#L22-L125)。
5. **30 秒口头版**：“主线程 52 FPS 图像和 200 Hz 控制线程彻底分离：视觉写完快照放进三缓冲 `LatestSnapshot`，5 ms 控制拍完全无锁读取整包结构防止字段撕裂，同时把 160 字节遥测塞进缓存行对齐的 SPSC 环形队列异步落盘。定时线程配了 `TIMER_ABSTIME` 和尽力而为的 `SCHED_FIFO`，有效跑圈期周期 P99 稳定在 `5.064 ms`。”
6. **1～2 分钟深入版**：逐一解释为什么三缓冲比读写锁/双缓冲更适合单读单写高频场景；解释 `center_seq` 与 `revision` 的分工（前者管视觉 D 刷新，后者管故障屏蔽旧标志）；展示 `SIGINT` 优雅退出链（置位标志 -> 等 5 ms 控制拍真正写 `Motor_Stop()` 归零 -> 停定时器 -> 排空遥测和录像 -> `_Exit` 防 Asio 卡死）。并主动强调两条严格边界：不是硬实时保证，也不是全系统绝对无锁。
7. **高频追问与参考回答**：
   - *Q1：能保证绝对 5.000 ms 硬实时吗？* → 不能。标准 Linux 内核无 PREEMPT_RT 保障，且 `(void)` 忽略了调度设置返回值，回调内还同步操作 sysfs 文件，因此称“尽力而为软实时”并在控制律里引入实测 `dt` 补偿。
   - *Q2：既然有锁（`g_vision_writer_mutex`、`g_mailbox_mutex`），为什么还叫无锁快照？* → 因为锁只存在于慢线程写端之间互相同步，**200 Hz 的读端路径（控制线程）绝对不会拿任何互斥锁**；同理 `TelemetryRing` 是 SPSC 单读单写无锁，但配置和状态切换仍用了互斥锁。
   - *Q3：`--race` 比赛模式具体关闭了什么？* → 在 `init.cpp` 跳过创建 Boost.Asio/Beast 的两个 WebSocket 线程，主循环跳过 10 Hz 串口遥测打印、调试叠框绘制与 JPEG 编码发送，把 CPU 专留给搜线与控制。
8. **最容易说错的细节**：① 把 `SCHED_FIFO + mlockall` 吹成硬实时系统；② 宣称整个工程“全系统无锁”；③ 把 `LatestSnapshot` 说成 seqlock（实际是三缓冲原子索引交换）。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `p0-rt` 6 PASS、`button` ASan+TSan PASS）｜实车验证✓（Dec 8 4,971 有效拍 `period P99=5064 µs, max=5237 µs, exec P99=139 µs, drops=0`）。
10. **前置知识**：C++11 内存序（`acquire` / `release` / `acq_rel`）、伪共享与缓存行对齐、POSIX 定时器与实时调度类。

---

### 6. 靶环/终点主动电制动、低速释压与编码器故障保护

1. **技术名称**：分段主动电制动（带单拍低速释压）与编码器停滞/失效隔离
2. **解决的实际问题**：① 高速冲到靶环或终点靠滑行刹不住；② 持续反转制动停稳后会立刻倒车；③ 编码器读取异常会导致闭环疯狂加速。
3. **基本原理**：
   - 靶环驻留（`tick.Running() && ring_held`）与终点停机（`!tick.Running() && finish_braking`）共用同一制动分支：前 8 拍爬坡至 `ring_brake_max_pwm=5000`，按轮速分段施加制动力矩（`>100` 乘 `22`、`<=100` 乘 `18`），双侧防偏刹互限 `±900` PWM，硬超时 `180` 拍（`900 ms`）。
   - 单轮 `speed_f <= 15.0` 或 `stalled` 当拍立即撤去该轮制动力矩（`mag=0` 防倒拖），连续 3 拍（`15 ms`）确认后永久锁死完成。
   - 编码器每 5 ms 读硬件周期寄存器算速度并做 `0.35/0.65` 低通滤波：静止超 16 拍（`80 ms`）仅置 `stalled=1` 而保持 `raw.valid=1`；只有硬件未就绪或 GPIO 非 `0/1` 才判 `invalid` 并触发 `StopForEncoderFault`。写 `Motor_SetPwm` 前后做 TOCTOU 双检。
4. **相关源码**：[`control.cpp:860-991`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/control.cpp#L860-L991)（`Control_UpdateTick`）、[`encoder_driver.cpp:68-115`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/driver/src/encoder_driver.cpp#L68-L115)、[`encoder.cpp:59-82`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/driver/src/encoder.cpp#L59-L82)。
5. **30 秒口头版**：“靶环和终点停机共用同一套主动电制动：前 8 拍斜坡加到最大 5000 反向力矩、双侧限制 ±900 差值防甩尾；任何一轮降到 15 以下当拍立刻撤掉刹车防倒车，连续 3 拍确认停稳。同时编码器驱动把‘合法静止停滞’和‘硬件读取失效’彻底分开，仅传感器真失效才触发急停。”
6. **1～2 分钟深入版**：讲清注释里写的“防抱死 ABS”准确工程含义是“基于轮速的防倒拖低速释压与偏刹平衡保护”，并不等同于带有真实地面车速估计的完整汽车 ABS；再对比三版演进：P1C 用速度比例 + 低速释压，R6 给 580/610 补了 `+400` 增刹，P1D 则改成 `1450` 参考减速度滑移率制动。
7. **高频追问与参考回答**：
   - *Q1：这算不算真正的汽车级 ABS？* → 不算。真汽车 ABS 依赖四轮差速参考或 IMU 估算整车对地速度计算滑移率并高频点刹保转向能力；我们只有后两轮编码器，核心目的是在没有机械刹车的情况下快速刹停且不抱死倒转。
   - *Q2：双侧 `±900` 平衡限制在什么情况下生效？* → 仅当左右轮此刻都还有正向制动力（`mag_l>0 && mag_r>0`）时，限制两侧制动差距不超 900 PWM；如果一侧轮已经先跌到 15 以下归零释压，则另一侧仍按自身轮速继续制动直到停稳。
   - *Q3：为什么写 PWM 前后还要各检查一次 `RunningForTick` / `brake_allowed`？* → 因为 5 ms 线程与处理命令/SIGINT 的主循环、Web 线程并发，防止刚算好 PWM 但发车标志已被 `STOP` 清掉的 TOCTOU 窗口，保证中途取消立即补 `Motor_Stop()`。
8. **最容易说错的细节**：① 把该设计直接吹成完整汽车 ABS；② 把 P1D 的滑移率参考速度制动或 R6 的 580/610 增刹混成 P1C 的源码。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `closed-loop`、`servo.log` 对照）｜实车验证✓（Dec 8 双环 1.015s 驻留与终点停机通过）。
10. **前置知识**：电机四象限运行与反接制动原理、TOCTOU 并发竞态条件、编码器测频 vs 测周期法。

---

### 7. Otsu 预处理、两遍连通搜线与避障/十字/弯道路径重建

1. **技术名称**：单遍镜像直方图 Otsu、双阶段主路搜线与多路况几何重建
2. **解决的实际问题**：① 光照变化下阈值漂移；② 常规仅选最宽白块会在十字路口或靶环横劈白线时误判；③ 急弯单侧贴边丢线与障碍侵入需要安全绕行。
3. **基本原理**：
   - `160×120` 裁 `160×97` ROI 转灰度，`CopyMirroredGrayRow` 水平镜像并统计直方图，手算 `ComputeOtsuThreshold` 最大类间方差（`IMG > T` 才为白）。
   - `ScanWhiteBlocks` 单遍扫出所有白区间缓存；`find_edges(true)` 连通预扫供六级十字几何拟合；`find_edges(false)` 结合 6 行 OLS 主路锚点与前瞻评分精搜，支持右侧贝塞尔曲线重建（左弯镜像复用）、12 帧透视行宽学习与障碍侵入偏移（`free_fraction < 0.58` 置 50% 减速）。
4. **相关源码**：[`image_preprocess.h:10-104`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/image_preprocess.h#L10-L104)、[`image.cpp:1240-1371`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L1240-L1371)、[`image.cpp:2049-2315`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L2049-L2315)、[`image.cpp:3290-3330`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/image.cpp#L3290-L3330)。
5. **30 秒口头版**：“主赛道没有用 OpenCV 轮廓查找，而是手写纯数组单遍拷贝顺带算直方图大津阈值 Otsu。搜线分两遍：第一遍预扫方便十字路口做外扩几何拼接，第二遍结合 6 行最小二乘主路锚点穿过靶环断裂，并用贝塞尔重建急弯和两帧确认的障碍避让。”
6. **1～2 分钟深入版**：讲清两个极易踩坑的坐标约定（`cv::Mat` 先行后列、但 `ImagePoint.x` 是逻辑行 0 近 96 远、`y` 是列）；说明为什么全局默认值 `binary_threshold=130` 每帧立刻被 Otsu 覆盖；阐明 P1C 没用到全图 IPM，单侧丢线补线靠的是最近 12 帧在线学到的图像行宽线性规律。
7. **高频追问与参考回答**：
   - *Q1：靶环白块把赛道左右劈开成两半时，为什么搜线不会只顾一边？* → `prepare_road_selection` 里的 `confirm_road_merges` 会检查环两侧白块与内部亮区，确认后登记进 `g_road_merge_confirmed`，在第二遍 `find_edges(false)` 直接合并外部真实边界。
   - *Q2：整车全黑丢线时怎么防舵机突然回正？* → 如果上一帧整数中心偏离 `80` 已达 `>=25 px` 且连续丢线 `<=15` 帧，继续保持原大打角中心过弯，超时才回到 `80`。
   - *Q3：你们做逆透视变换（IPM）了吗？* → P1C 主链完全没有全图 IPM，全部计算在 `160×97` 原始 ROI 像素坐标下完成，靠行权 `row+1` 和在线透视行宽学习适配近大远小。
8. **最容易说错的细节**：① 把 `ImagePoint.x` 说成列 x；② 以为全图一直用固定阈值 `130`；③ 错把 R6 580/650 的避障扩展当成 P1C 代码。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `p0-vision-clean`、`p1-vision-fast` 5000 帧 `78.92 µs/帧`、`replay.log` 13 组实车 19,949 帧）｜实车验证✓（Dec 8 `NoLine=0`）。
10. **前置知识**：Otsu 最大类间方差推导、最小二乘线性拟合（OLS）、三次贝塞尔曲线参数方程。

---

### 8. 靶环与斑马线跨帧状态机及并发仲裁

1. **技术名称**：积分图局部靶环检测、双轨斑马线检测与优先级互斥状态机
2. **解决的实际问题**：① 起跑压过斑马线即误判终点停车；② 靶环停稳起步时残留视野引起二次停车；③ 相机偶尔掉帧打断计数或 NCNN 推理未完就起步。
3. **基本原理**：
   - 靶环检测（`ring_detector_fast.h`）：候选中块用 11×11 积分图局部阈值提取封闭亮孔，经长宽比、4 向壳层射线与对比度（`>=18`）过滤；`RingStopTracker` 触发后立即可排 NCNN 推理，有效帧上保持 `>=1000 ms && 制动完 && !NcnnBusy` 恢复（硬兜底 `3000 ms`），进 `2500 ms` 冷却。
   - 斑马线（`zebra_detector_fast.h` + `zebra_finish.cpp`）：正常跑经 `WAIT_START_ZEBRA -> LEAVING_START -> RUNNING -> FINISH_APPROACH(限速 320) -> STOP_REQUESTED`（P1C 延时 `0 ms`）；支持漏起线 `3500 ms` 兜底及靶环触发早升迁；一旦看见终点线即禁掉后续新靶环，终点停车拥有绝对最高优先级。
4. **相关源码**：[`ring_detector_fast.h:163-443`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/inc/ring_detector_fast.h#L163-L443)、[`ring_tracker.cpp:120-165`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/ring_tracker.cpp#L120-L165)、[`zebra_finish.cpp:92-187`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/zebra_finish.cpp#L92-L187)、[`main.cpp:259-288`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/main.cpp#L259-L288)。
5. **30 秒口头版**：“靶环通过 11×11 积分图局部自适应和四向射线验证提取，触发瞬间一边制动一边把图片塞给 NCNN，等满 1 秒且制动和推理都完成再进 2.5 秒冷却；斑马线用六态状态机结合 2 秒重武装时间把起跑线和终点线彻底隔开，终点一旦出现优先级高于一切靶环。”
6. **1～2 分钟深入版**：解释 `ZebraFinishTracker` 如何防止“起跑刚离开遮挡就被误判冲线”（`rearm_ms=2000` + 近行证据 `near_row<=20` + 离开帧数/时长双门限）；解释 `STOP_DELAY` 阶段即使相机偶发掉帧也不会取消已排定的停车；指出 P1C 与 R6 在此的最大区别是 `stop_delay_ms`（P1C=`0`, R6=`120`）以及 R6 的 `far_ring_candidate` 提前预减速。
7. **高频追问与参考回答**：
   - *Q1：如果发车时车头就停在起跑斑马线前面很近，根本没看到起跑线怎么办？* → 状态机在 `WAIT_START_ZEBRA` 下连续 `3500 ms` 未见斑马线会自动兜底升迁为 `RUNNING`；或者如果先遇到了第一靶环，也会在 `RingStop` 时调用 `PromoteStartIfWaiting` 升迁。
   - *Q2：相机在 `FINISH_APPROACH` 即将冲线时丢了一帧图会误停还是漏停？* → 处于 `FINISH_APPROACH` 时 `ConfirmLeave` 要求有效的离开证据，无效帧会清掉离场计数；只有真正确认离开后进入 `STOP_DELAY` 才不再受掉帧撤回。
   - *Q3：为什么靶环保留期用 `frame_valid` 才评估恢复，而不是盲等系统时间？* → 防止相机异常卡死期间误恢复，同时又有 `max(hold+1500, 3000) ms` 硬超时防止违背规则 5 秒停滞判退赛。
8. **最容易说错的细节**：① 说成等车完全停稳 1 秒之后才去排队跑 NCNN（实际是触发停车瞬间就立刻排队并行跑）；② 把 R6 的 `120 ms` 终点延时和 `far_ring_candidate` 说成 P1C 功能。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `elements.log`、`replay.log` 13 组实车 19,949 帧）｜实车验证✓（Dec 8 两次靶环与终点均准时触发无误报）。
10. **前置知识**：积分图（SAT）区域和 $O(1)$ 计算、有限状态机（FSM）去抖与状态迁移设计。

---

### 9. NCNN 低优先级异步推理、文件元数据缓存与蜂鸣播报

1. **技术名称**：`SCHED_IDLE` 单线程 NCNN 推理、`stat` 元数据预推理缓存与硬件蜂鸣映射
2. **解决的实际问题**：① 龙芯板端一次 64×64 推理约 `185~200 ms`，同步执行必卡主循环或拉长停车；② OpenMP 多线程抢占实时控制核；③ 赛前下发图片后现场反复推理浪费时间。
3. **基本原理**：
   - 监听线程（`inotify` + 100 ms 轮询）与推理工作线程均设为 `nice +10 + SCHED_IDLE`，且 `LQ_NCNN` 固定 `num_threads=1` 避免线程池抖动。
   - 发车前后台对 `/home/root/model_image_receive/model_image_*.jpg` 预推理，以 `(mtime_sec, mtime_nsec, file_size) + g_cache_generation` 写入缓存；环停时紧急队列 `g_jobs` 优先于后台队列出队，命中缓存直接跳过 `imread + Infer` 读出结果并触发蜂鸣（武器 `1` / 物资 `2` / 交通工具 `3` 声，每声 `180 ms` 响/`150 ms` 停）。
4. **相关源码**：[`ncnn_task.cpp:247-280`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/ncnn_task.cpp#L247-L280)、[`ncnn_task.cpp:430-512`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/app/src/ncnn_task.cpp#L430-L512)。
5. **30 秒口头版**：“NCNN 推理绑在 `SCHED_IDLE`、单线程的后台 worker 上，靠 `inotify` 在发车前就趁空闲跑完预推理。缓存校验 `mtime` 和文件大小双匹配后，靶环停下只需 0.1 毫秒查表读出类别，直接按武器 1、物资 2、交通工具 3 声播报蜂鸣。”
6. **1～2 分钟深入版**：讲清两个并发边界——第一，缓存命中是“跳过重复计算”（把 190 ms 提前在预推理支付了），绝不能叫“零延迟推理”；第二，`g_jobs` 优先只是队列调度优先，如果 worker 正在执行一次 `ExecutePreInfer()`，紧急任务不能中途抢占正在跑的那一次推理，得等它算完再立即插队，好在 `3000 ms` 恢复兜底远大于 200 ms。另外解释推理前后两次 `stat` 校验与 `g_cache_generation` 防止读到未写完的半截 JPEG。
7. **高频追问与参考回答**：
   - *Q1：如果裁判赛前刚换图但文件大小刚好一模一样怎么办？* → 键同时包含秒级与纳秒级修改时间 `st_mtim`（`mtime_sec + mtime_nsec`），且在 `MODEL_SIZE` 变更或系统启停时会递增 `g_cache_generation` 清空缓存。
   - *Q2：蜂鸣器响声过程如果触发了 Ctrl+C 急停会不会卡住退出？* → `Beep_Pattern` 按 `20 ms` 切片轮询 `&g_stop_requested`，一旦急停立即中断鸣叫并把 GPIO 拉低归零。
8. **最容易说错的细节**：① 把 `cache=1, ms=0.1` 吹成“NCNN 推理只要 0.1 ms 零延迟”；② 把紧急队列优先吹成“可抢占正在运行的 NCNN 推理”。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（R6 `ncnn-task`、`p1-ncnn-cache` 3 PASS）｜实车验证✓（Dec 8 两次环停 `weapon conf=0.9916 beeps=1 cache=1`、`supply conf=0.9140 beeps=2 cache=1`）。
10. **前置知识**：Linux `inotify` 事件机制、`stat` 元数据并发竞态、Linux 进程/线程调度策略（`SCHED_OTHER` vs `SCHED_IDLE`）。

---

### 10. LoongArch CMake 交叉编译、固化部署与离线回归验证

1. **技术名称**：x86→LoongArch64 交叉编译链、三端 SHA256 校验与分层回归测试
2. **解决的实际问题**：① 开发机 Windows / VM 与龙芯板卡异构架构不兼容；② 防止误编成 x86 库、误开 `-ffast-math` 破坏 `NaN` 卫兵、或误运行旧 `testall` 烧坏电机逻辑；③ 防止把未验证的实验线混上赛场。
3. **基本原理**：
   - `CMakeLists.txt` 首行 `include(cross.cmake)` 锁定 `loongarch64-linux-gnu-g++ 8.3` 与 `/opt/opencv_loongxin`（4.12.0），启用 `-O3 -flto -fno-math-errno -fno-trapping-math`（不开 `-ffast-math`），精准链接 `OpenCV + ncnn + pthread + m`。
   - 独立编译目录产物核对三端（VM / 本机 / 板卡）SHA256 完全一致，`race_p1c.sh` 上场前强校验 `testall` 进程、SHA256、模型文件及 `/dev/video0` 占用，默认 `--race --preset=610`（决赛选 `650`）。
   - 离线测试分两层：WSL 无 OpenCV 下用 ASan/UBSan/TSan 跑 9 套核心控制/并发/回放逻辑；Ubuntu VM 用原生 OpenCV 4.2.0 对实车 `aicar_frames.bin` 全量回放零误报校验。
4. **相关源码**：[`CMakeLists.txt:1-67`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/CMakeLists.txt#L1-L67)、[`cross.cmake:1-20`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/firmware/cross.cmake#L1-L20)、[`scripts/build-only.sh:1-6`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/scripts/build-only.sh#L1-L6)、[`scripts/test-offline.sh:1-7`](https://github.com/Nov0CA1nE-P/SmartCar_USTB/blob/main/scripts/test-offline.sh#L1-L7)。
5. **30 秒口头版**：“我们在 Windows 写码分析、Ubuntu VM 跑 LoongArch 交叉编译和 OpenCV 4.2.0 录像回放、龙芯板卡只跑三端 SHA256 核对一致的独立文件名产物。启动脚本 `race_p1c.sh` 会先扫描 `/proc` 拦截冲突的旧 `testall`、校完哈希和模型才按 `--race` 离线模式拉起。”
6. **1～2 分钟深入版**：解释 `cross.cmake` 里 `FIND_ROOT_PATH_MODE_PROGRAM=NEVER` 与 `LIBRARY/INCLUDE=ONLY` 的正反分工；解释为什么 VM 上用 OpenCV 4.2.0 跑回归、交叉链用 OpenCV 4.12.0；说明赛前如何用独立文件隔离 `P1C`、`R6`、`P1D` 并最终依据稳健回归证据拍板用 `P1C 650` 上场。
7. **高频追问与参考回答**：
   - *Q1：交叉编译完怎么在 Ubuntu VM 上验证编出来的程序没问题？* → 不能直接运行异架构 ELF（`ldd` 也会失效），要用 `file` / `readelf -h` 查 `e_machine=258 (LoongArch)`，用 `readelf -d | grep NEEDED` 核对动态库名，逻辑正确性则在 VM 本机 x86 下通过独立测试套与录像回放验证。
   - *Q2：直接执行 `./project-official-p1c-20261208` 不传参数和 `./race_p1c.sh` 有什么区别？* → 裸跑二进制默认是 `550` 档且开启 `WEB` 图传模式；而 `race_p1c.sh` 默认传 `--race --preset=610`，传入 `650` 或 `5` 才以 `--race --preset=650` 运行。
8. **最容易说错的细节**：① 说在 P1C `CMakeLists.txt` 用了 `add_library` / `target_include_directories`（实际未用，用的是 `aux_source_directory` + 全局目录）；② 混淆 VM 4.2.0 与板端 4.12.0 OpenCV 版本；③ 误把 `run-all-wsl-tests.sh` 默认目标说成 `p1c-source`（默认是 `original/car-source` 即 P1D）。
9. **实测证据与四态**：源码存在✓｜冠军版启用✓｜离线测试通过✓（`p1c-vm-build-20261208.log` 26 TU 全绿；R6 9/9 WSL + 13 录像回放）｜实车验证✓（三端 SHA256 `aeb7f4ac...160d75` 一致）。
10. **前置知识**：C++ 编译-汇编-链接流水线、ELF 动态链接与 `LD_LIBRARY_PATH`、CMake 工具链文件机制。

---

## 四、附录：缺失证据清单与面试前必补 10 个知识点

### 4.1 缺失证据与规则待确认项（面试绝不编造）
1. **12 月 13 日正式决赛（`26.733`）缺少原始二进制遥测、ROI 录像与 MobaXterm 逐字终端记录**；官方 `26.733` 独立记录，绝不再减去 `8 s`。
2. **缺乏同车同电量“开关直线走廊”单变量 A/B 圈速实测**，不能宣称走廊算法独立省了精确几秒。
3. **缺乏物理尺量的前轴距环心厘米数、后轴距终点米数、真实地面车速/滑移率、及赛场图片真值标签回核**。
4. **Git 主分支在 12 月 14 日集中入库**，无法单靠 `git log` 统计逐日代码增量与个人行数比例。
5. **待确认规则口径**：仓库 v2.1 写决赛前轴停环前 `1 m` 内，本人赛前另记有临场“环前 30 cm 至环后 1 m”，面试统一说明以现场裁判书面口径为准。

### 4.2 面试前最值得补习的 10 个知识点
1. 位置式与增量式 PID 推导（系数 `-2` 与先老后新移位写法）
2. 抗积分饱和（条件冻结、积分分离、硬限幅）与超速前馈淡出
3. 一阶指数低通滤波截止频率直觉与相位滞后权衡
4. 变周期 `dt` 对离散积分/微分的影响与异步采样门控
5. 无锁编程基础：SPSC 环形队列（`acquire/release`）与三缓冲交换机制
6. Linux 软实时（`SCHED_FIFO`、`mlockall`、`TIMER_ABSTIME`）与硬实时内核边界
7. C/C++ 编译链接（声明/定义、`extern`/`static`、`.o/.a/.so`、`-ffast-math` 对 `isfinite` 的破坏）
8. CMake 交叉编译原理（`cross.cmake` 根路径模式、`readelf -h/-d` 核查）
9. 图像二值化（全局 Otsu 类间方差 vs 积分图局部自适应）与连通搜线边界
10. 有限状态机防抖、跨局 `generation` 隔离与并发优先级仲裁
