window.SHOWCASE_DATA = {
  meta: {
    project: "SmartCar_USTB",
    team: "A10 突然的陀螺",
    competition: "第二十届智能汽车校内竞赛 · 雁过观碑",
    championPreset: "P1C · PRESET=650",
    finalScore: "26.733（赛道折合 100 · 综合 97.839 · 第 1 名特等奖）",
    runnerUpDiff: "领先第 2 名 A05 豆包队（28.556）1.823 s",
    platform: "龙芯 LS2K0300 (LoongArch64) · Linux · C++17 · OpenCV 4.12.0 · NCNN · CMake",
    sourceRoot: "firmware",
    boardBinary: "/home/root/project-official-p1c-20261208",
    sha256: "aeb7f4ac4c38226621bda1a52c2cc7ed3af4d61240431c011ab8b68f19160d75",
    githubRepo: "https://github.com/Nov0CA1nE-P/SmartCar_USTB",
    githubBranch: "main",
    defaultMacRoot: "/Users/novocaine/Documents/Competitions/Active/SmartCar_USTB",
    defaultWinRoot: "E:/VibeCoding/projects/AICar"
  },

  evidenceLegend: [
    { key: "inSource", label: "源码存在", cls: "badge-slate", desc: "已在冠军版 P1C 源码中核实函数与行号" },
    { key: "enabled", label: "冠军版启用", cls: "badge-blue", desc: "P1C PRESET=650 实际执行路径启用" },
    { key: "offlineTested", label: "离线测试通过", cls: "badge-amber", desc: "注明测于 R6 分支还是 P1D 基线（非 P1C 独立测试目录）" },
    { key: "vehicleVerified", label: "实车验证通过", cls: "badge-green", desc: "有实车日志、二进制遥测或赛场正式成绩支撑" }
  ],

  kpis: [
    {
      label: "校赛冠军成绩",
      value: "26.733",
      desc: "队伍 A10 突然的陀螺 · 赛道折合满分 100 · 综合 97.839 特等奖第一（领先第二名 1.823 s）"
    },
    {
      label: "冠军固化版本",
      value: "P1C · 650 档",
      desc: "板端 /home/root/project-official-p1c-20261208 · 三端 SHA256 aeb7f4ac...160d75（区别于实验线 R6/P1D）"
    },
    {
      label: "实车计算架构",
      value: "~52 FPS + 200 Hz",
      desc: "视觉主循环 52.36 FPS（Dec 8 实测）+ 5 ms 控制线程（有效跑圈 P99=5064 µs, max=5237 µs, drops=0）"
    },
    {
      label: "个人核心职责",
      value: "控制 · 集成 · 调参",
      desc: "负责运动控制、系统集成、实车调试与日志分析；如实区分个人工程决策与 AI 编码/脚本辅助"
    }
  ],

  pipelineNodes: [
    { id: "cam", title: "摄像头采集", sub: "160×120 MJPG · ~52 FPS", target: "s1", x: 16, y: 26, w: 126, h: 66 },
    { id: "vision", title: "图像处理与走廊", sub: "ROI 97×160 · Otsu · 25斜率", target: "m4", x: 164, y: 26, w: 146, h: 66 },
    { id: "snap", title: "三缓冲快照与状态机", sub: "LatestSnapshot · 环/斑马线", target: "m5", x: 332, y: 26, w: 158, h: 66 },
    { id: "steer", title: "非线性 PD 转向", sub: "1.85e + 0.018e|e| + 帧D", target: "m1", x: 512, y: 26, w: 144, h: 66 },
    { id: "speed", title: "速度规划与 FF+PI", sub: "650档 · 差速 · 抗饱和/制动", target: "m2", x: 678, y: 26, w: 156, h: 66 },
    { id: "act", title: "电机 / 舵机输出", sub: "PWM 50k ns · 舵机 1440~1760", target: "m6", x: 856, y: 26, w: 148, h: 66 }
  ],

  contributionBoundary: {
    verifiedPersonal: [
      "现场识别并反馈“正指令倒车 / 转向极性 / 小 S 弯外漂 / 首环停车偏远”等真实物理问题。",
      "主导“图传-转向-动力-按键”分层验收与硬件隔离方案（PWM 50000 vs 10000 隔离、左负右正符号边界、0xff 哨兵检验）。",
      "基于 5 ms 遥测与 10 Hz 日志设计排查假设：通过 W2 第 52/54 行证实小 S 弯振荡源于上游视觉中心而非舵机 Kp 过激；定位 580 档受限于 5500 PWM 上限。",
      "制定赛前多版本梯度策略（R6 580 → R6 610 → P1C 650），在 AI 建议主力使用 R5 610 时拍板选用经过完整全圈回归的 P1C 650 夺冠。"
    ],
    aiRole: [
      "Codex / Antigravity 辅助起草直线走廊、前馈 PI、无锁队列等 C++ 实现代码与 Python 遥测解码脚本。",
      "所有关键改动均经本人实车跑圈、日志核对或战略取舍验收。"
    ],
    pendingConfirmation: [
      "Git 提交于 12 月 14 日集中入库（main 仅含 c529c0b 与 e38a6a8），无法仅凭 git log 统计每日/每人代码行数。",
      "12 月 13 日决赛 26.733 未留存板端原始遥测/ROI 录像与 MobaXterm 逐字终端记录；26.733 独立记录，绝不套用 12 月 8 日调试圈的 -8s 满奖推算。",
      "决赛靶环停车区口径：仓库 v2.1 规则记为“前轴停在环心前 1 m 内”，个人赛前另有临场“环前 30 cm 至环后 1 m”记录，以现场裁判书面口径为准。"
    ]
  },

  modules: [
    {
      id: "m1",
      code: "01",
      category: "primary",
      title: "非线性 PD 方向控制与按帧滤波微分",
      tagline: "解决“小偏差不抖、大弯打得进”与 52 FPS / 200 Hz 异步采样下的微分尖峰问题",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 650 启用；R6 image/elements/servo 离线测试与 Dec 8 实车验证通过（650 全圈 NoLine=0）",
      problem: [
        "纯线性 P 在小偏差时调高会引起直道高频摆动，调低则入急弯转向力矩不足、容易外漂冲出赛道。",
        "视觉主循环约 52 FPS（每 ~19 ms 更新一次中心），而控制线程为 200 Hz（每 5 ms 执行一次）。若控制拍每 5 ms 直接对未更新的误差做差分，连续 3 拍 D=0、换帧那一拍突发尖峰。"
      ],
      principle: [
        "非线性比例：引入带符号二次项 Kp2 * e * |e|（e = center_f - 80），小误差时斜率接近 Kp=1.85 保持直道稳定，大误差时二次项迅速放大输出打足转向。",
        "按新帧触发微分（center_seq 门控）：仅当视觉快照帧号变化时，以累计真实帧间隔 dt_frame = clamp(elapsed, 1ms, 50ms) 计算 raw_d = clamp((e - e_last) / dt_frame, -1000, 1000)，再经 0.75/0.25 一阶低通滤波。",
        "丢帧衰减与走廊加宽死区：连续 >10 拍（>50 ms）无新视觉帧时每拍将 d_filt 乘以 0.75 衰减；直线走廊激活时死区从 4 放宽到 7 抑制微振，最终限幅至 [-160, +160] 映射到脉宽 [1440, 1760]。"
      ],
      formulas: [
        "e = turning_center_f - 80",
        "u = 1.85 * e + 0.018 * e * |e| + 0.032 * d_filt   (PRESET=650, Ki=0)",
        "新帧时: raw_d = clamp((e - e_last) / clamp(elapsed, 0.001, 0.050), -1000, 1000);  d_filt = 0.75 * d_filt + 0.25 * raw_d",
        "断帧 >10 拍: d_filt *= 0.75;   pulse = clamp(1600 - round(u_deadband), 1440, 1760)"
      ],
      implementationNotes: [
        "冠军版启用路径：P1C 所有预设均走非线性分支（servo_kp2=0.018, servo_deadband=4）。",
        "源码保留但未启用：Pid_CalcPosition（control.cpp:488）仅在 servo_kp2<=0 && servo_deadband<=0 时进入；g_servo_pid.ki=0、integral_limit=0，积分项实际贡献恒为 0。",
        "R6 差异（非 P1C）：R6 在 650 二环制动时新增软化舵角限幅与 1400*dt 速率限制，P1C 无此逻辑。"
      ],
      demos: ["demo-nl-p", "demo-lpf"],
      codeRefs: [
        {
          file: "firmware/app/src/control.cpp",
          func: "Control_ServoByTurningCenter",
          startLine: 480,
          endLine: 537,
          anchorLine: 480,
          keyword: "g_servo_frame_elapsed",
          trackedOnGitHub: true,
          snippet: `if (new_frame) {
    const float frame_dt = static_cast<float>(std::clamp(g_servo_frame_elapsed, double{0.001f}, double{0.050f}));
    const float raw_d = clamp_float((error - g_servo_pid.last_error) / frame_dt, -1000.0f, 1000.0f);
    g_servo_d_filt = 0.75f * g_servo_d_filt + 0.25f * raw_d;
    g_servo_pid.last_error = error;
    g_applied_center_seq = frame_seq;
    g_ticks_since_center_frame = 0;
    g_servo_frame_elapsed = 0.0;
} else if (g_ticks_since_center_frame > 10u) {
    g_servo_d_filt *= 0.75f;
}
output = g_servo_pid.kp * error +
         config.servo_kp2 * error * std::fabs(error) +
         g_servo_pid.ki * g_servo_pid.integral +
         g_servo_pid.kd * g_servo_d_filt;
const float eff_deadband = in_corridor
    ? static_cast<float>(std::max(config.servo_deadband, 7))
    : static_cast<float>(config.servo_deadband);
if (std::fabs(output) < eff_deadband) output = 0.0f;
output = clamp_float(output, SERVO_MID_VALUE - SERVO_MAX_VALUE, SERVO_MID_VALUE - SERVO_MIN_VALUE);
g_servo_pulse = SERVO_MID_VALUE - static_cast<int>(std::lround(output));`
        }
      ],
      evidence: [
        "参数来源：control.cpp:1242-1244（Kp=1.85, Ki=0, Kd=0.032, Kp2=0.018, deadband=4）。注意日志摘要将其四舍五入打印为 1.9/0.018/0.03。",
        "Dec 8 实车 P1C 650（docs/logs/p1c-650-full-20261208/）：4,565 驱动拍零丢线（NoLine=0），走廊激活时 pulse 稳态 1600。",
        "局限性：舵机自身无电位器角度回读，属于视觉外环闭环；对剧烈曝光闪烁仍依赖上游二值化稳定。"
      ],
      qas: [
        {
          q: "为什么视觉 52 FPS、控制 200 Hz 不直接每 5 ms 算一次微分？",
          a: "200 Hz / 52 FPS ≈ 3.85，约每 4 拍才来 1 帧新图。如果每 5 ms 都算差分，前 3 拍误差完全没变（D=0），第 4 拍突然出现阶跃差分脉冲。用 center_seq 门控只在视觉新帧到达时除以累计真实帧间隔（1~50 ms）并做 0.75/0.25 滤波，就能消除假尖峰。"
        },
        {
          q: "摄像头突然卡顿或连续丢帧 60 ms 怎么办？",
          a: "g_ticks_since_center_frame 计数超过 10 拍（>50 ms）后，每拍执行 g_servo_d_filt *= 0.75f 让旧阻尼平滑衰减；若采图直接失败，主循环调 Control_InvalidateVision() 清空远弯和走廊标志但保留最后有效中心且不推进 center_seq。"
        },
        {
          q: "为什么不加舵机积分项 Ki？",
          a: "机械转向存在回正惯性与舵机响应延迟，在高速赛道上积分累积极易引起过弯滞后和 S 弯画龙。因此所有预设将 servo Ki 置 0，稳态小偏由直道精度和足够 Kp 解决。"
        }
      ]
    },

    {
      id: "m2",
      code: "02",
      category: "primary",
      title: "前馈 + 抗饱和 PI 轮速闭环与电子差速",
      tagline: "解决高速提档掉速、PWM 饱和积分 windup 与弯道内外轮干涉",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 650 启用（MAX_CLOSED_PWM=8500）；R6 p1-ff-pi（5 项）与 P1D p1-ff-pi（6 项）均离线通过",
      problem: [
        "纯开环受电池掉压和地面摩擦影响大；早期纯增量/PI 在提速至 580 档（上限 5500）时加速 PWM 达 5369/5500 接近触顶且响应滞后。",
        "PWM 饱和期间若继续正向积分，超调后需要多拍吐光多余积分；而在超速入弯时若不撤销正向前馈，反而会在减速瞬间继续向前推车。"
      ],
      principle: [
        "前馈 + 位置式 PI 复合控制：先由 u_ff = 650 + 6.2*r + 0.25*clamp(dr/dt, -2000, 2000) 直接估算稳态与加减速所需基础占空比，再由 Kp=8.0, Ki=15.0 的位置式 PI 补偿电压波动与负载扰动。",
        "四层抗积分饱和与超速防护：① 高/低端饱和条件积分（pre_clamp>=cap && e>0 时冻结）；② 大误差积分分离（ff_active && e>45 冻结积分由 FF+P 快速拉起）；③ 积分总贡献硬限幅 ±1500 PWM（|I|<=100）；④ 超速 e<-15 时 2.5 倍加快积分退减，超速 >28 清零正积分，超速 8~36 线性淡出正向前馈。",
        "电子差速与弯道反刹：按归一化打角 s=(1600-pulse)/160 计算 target_L/R = v_des * (1 ± 0.20*s)（diff 限 ±0.30，单轮硬限 700）；入弯允许且超速 >36、实际速度 >60 时触发 -(overspeed-36)*11.5 反刹（P1C 650 上限 2400）。"
      ],
      formulas: [
        "u_ff_raw = 650 + 6.2 * r + 0.25 * clamp((r_k - r_{k-1}) / dt, -2000, +2000)   (r > 10)",
        "s_ff = clamp(1 - (overspeed - 8) / 28, 0, 1)   (overspeed = v - r > 8);   u_ff = u_ff_raw * s_ff",
        "u_wheel = clamp(u_ff + 8.0 * e + 15.0 * I, 0, cap)   (cap=8500, |15*I|<=1500, e>45 积分分离)",
        "diff = clamp(0.20 * s, -0.30, +0.30);   target_L/R = clamp(v_des * (1 ± diff), 0, 700)"
      ],
      implementationNotes: [
        "明确区分：源码存在 Pid_CalcIncremental（control.cpp:207），但 P1C 650 实际运行调用链为 Control_MotorBySpeed -> ComputeClosedWheelPwm（0 处调用 Pid_CalcIncremental）。",
        "源码保留未启用：motor_pid.kd=0 且 ComputeClosedWheelPwm 未读取 kd；speed_ramp_step=0（斜坡关闭，仅在命令行 SPEED_RAMP>0 时激活）。",
        "物理驱动符号：上层左右正值均为前进，仅在 Control_MotorBySpeed 返回与最终驱动层映射为 Motor_SetPwm(-pwm_l, pwm_r)。"
      ],
      demos: ["demo-ff-pi", "demo-block", "demo-diff"],
      codeRefs: [
        {
          file: "firmware/app/src/control.cpp",
          func: "ComputeClosedWheelPwm",
          startLine: 553,
          endLine: 652,
          anchorLine: 612,
          keyword: "kOverspeedFfFadeStart",
          trackedOnGitHub: true,
          snippet: `const float error = target - actual;
const bool ff_active = (ff.u0 > 0.0f || ff.kv > 0.0f);
const float ff_scale = (ff_active && overspeed > kOverspeedFfFadeStart)
    ? clamp_float(1.0f - (overspeed - kOverspeedFfFadeStart) / (kOverspeedFfFadeEnd - kOverspeedFfFadeStart), 0.0f, 1.0f)
    : 1.0f;
const float u_ff_raw = (target > kMinActiveTarget) ? (ff.u0 + ff.kv * target + ff.ka * dtarget_dt) : 0.0f;
const float u_ff = (u_ff_raw > 0.0f) ? (u_ff_raw * ff_scale) : u_ff_raw;
const float p_term = pid->kp * error;
const float ki_eff = (error < -15.0f) ? (pid->ki * 2.5f) : pid->ki;
const float pre_clamp = u_ff + p_term + pid->ki * pid->integral;
if (pid->ki > 0.0f) {
    const bool sat_high = (pre_clamp >= cap && error > 0.0f);
    const bool sat_low = (pre_clamp <= 0.0f && error < 0.0f);
    const bool sep_freeze = (ff_active && error > kIntegralSeparationErr);
    if (!sat_high && !sat_low && !sep_freeze) new_integral += (ki_eff / pid->ki) * error * dt;
    const float max_i = kMaxIntegralTerm / pid->ki;
    new_integral = clamp_float(new_integral, -max_i, max_i);
    if (overspeed > 28.0f && new_integral > 0.0f) new_integral = 0.0f;
}`
        },
        {
          file: "firmware/app/src/control.cpp",
          func: "Control_MotorBySpeed",
          startLine: 654,
          endLine: 737,
          anchorLine: 693,
          keyword: "eff_corner_brake",
          trackedOnGitHub: true,
          snippet: `const float diff = clamp_float(config.motor_closed_diff_k * steer, -0.30f, 0.30f);
const float target_left = clamp_float(desired_speed * (1.0f + diff), 0.0f, MAX_CLOSED_SPEED);
const float target_right = clamp_float(desired_speed * (1.0f - diff), 0.0f, MAX_CLOSED_SPEED);
const int eff_corner_brake = (eff_curve_steer <= 0.0f && !obstacle_slow && !finish_approach) ? 0 : config.corner_brake_max_pwm;
...
int pwm_l = ComputeClosedWheelPwm(&g_motorL_pid, g_motorL_ff, config.motor_ff, target_left,
                                  encoder.left.speed_f, eff_corner_brake, cap_left);
int pwm_r = ComputeClosedWheelPwm(&g_motorR_pid, g_motorR_ff, config.motor_ff, target_right,
                                  encoder.right.speed_f, eff_corner_brake, cap_right);`
        }
      ],
      evidence: [
        "PRESET=650 参数核自 control.cpp:1277-1284：base=650, curve_slow_k=0.47, diff_k=0.20, corner_brake=2400, ring_brake=5000, closed_max_pwm=8500。",
        "离线仿真单测：R6 tests/p1_ff_pi_tests.cpp（5/5 PASS，见 final-wsl.log）：0->610 上升时间 0.320s、超调 4.75%、稳态误差 2.51。",
        "局限性：u0/kv/ka 为经验标定前馈模型，电池压降或不同赛道摩擦变化仍依赖 PI 实时补偿；工程单位 650 未标定到真实 m/s。"
      ],
      qas: [
        {
          q: "为什么面试常手写增量式 PID，而 P1C 实车却改用前馈 + 位置式 PI？",
          a: "标准增量式 PID（Control_UpdateTick 里其实根本没调用 Pid_CalcIncremental）在 650 档从低速拉起或出弯急加速时，纯靠误差累加建立 PWM 太慢。前馈直接给出 650 + 6.2r 的工作点，PI 只补摩擦和压降小误差，响应快且抗饱和逻辑更清晰。"
        },
        {
          q: "大误差为什么冻结积分（积分分离）？",
          a: "当车从静止起步 target=650、actual=0 时，误差高达 650，若允许积分持续累加，等实际速度追上 650 时积分器已攒满正值导致严重超调。在 error > 45 时冻结积分，完全依靠前馈和 P 项快速拉起，接近目标后再由积分消除稳态误差。"
        },
        {
          q: "为什么超速 8~36 区间要淡出正向前馈？",
          a: "入弯瞬间目标速度 r 骤降（如从 650 降到 450），此时 r 依然 > 10，前馈仍会输出正向推力（650+6.2*450=3440）阻碍减速。随着实际速度高于目标超过 8，线性把前馈淡出到 0，超速超过 36 且允许弯刹时直接切换反向电制动。"
        }
      ]
    },

    {
      id: "m3",
      code: "03",
      category: "primary",
      title: "实车日志分析与系统级故障定位",
      tagline: "用“现象 → 竞争假设 → 可证伪日志验证”破案，不靠盲猜调参数",
      status: { inSource: true, enabled: true, offlineTested: false, vehicleVerified: true },
      statusNote: "全部数据直接核自本地归档实车日志与 200Hz 二进制遥测（Dec 7 W2 / Dec 8 P1C 650 / Oct 20 排查文档）",
      problem: [
        "调车现场极易陷入“哪抖调哪、越调越乱”：看到车扭就减舵机 Kp，看到跑不快就硬拉目标速度，结果在真急弯出界或触顶饱和。",
        "10 Hz 串口文本打印会掩盖瞬态峰值、也无法对齐视觉像素帧与控制节拍；同时早期还遇到过正指令倒车和旧进程引发狂转。"
      ],
      principle: [
        "分层归因方法论：每次遇到异常先列出至少 2~3 个互相竞争的假设（硬件极性 / 上游视觉目标 / 控制器增益 / 执行器饱和 / 机械抓地），再找出能推翻错误假设的遥测字段。",
        "全圈 200 Hz 遥测与 ROI 录像双轨对齐：160 B 定长 TelemetryRecord（43 字段）与 160×97 灰度 ROI 帧通过 frame_id 与单调时间戳精确关联。"
      ],
      formulas: [
        "Dec 8 P1C 650 四组跑圈计时（docs/logs/p1c-650-full-20261208/official-control-650-full.log）:",
        "  WAIT_START(4344198) -> FINISH_APPROACH(4368562) = 24.364 s",
        "  LEAVING_START(4344451) -> FINISH_APPROACH(4368562) = 24.111 s",
        "  LEAVING_START(4344451) -> STOP_REQUESTED(4369038)  = 24.587 s  (最公平跨圈口径，扣双环 2.030s 后纯行车约 22.557s)"
      ],
      implementationNotes: [
        "工具链复用：decode_telemetry.py（解析 AICRTEL1 160B 遥测）、inspect_roi_recording.py（解析 AICRROI1 160×97 录像）。",
        "统计口径隔离：必须把“发车前/停机后空闲等待段”与“有效跑圈窗口（tick 22048..27018）”拆开统计，否则会把未发车阶段的调度毛刺误算作行进期抖动。"
      ],
      demos: [],
      realCases: [
        {
          title: "案例 1（10/20）：正指令倒车与 PWM 周期冲突排查",
          source: "docs/电机PWM排查-2026-10-20.md & 电机方向修正-2026-10-20.md（本地归档）",
          detail: "旧程序 testall 用 period=10000ns/中值 5000ns，而官方用 50000ns/25000ns；写 period 失败后残留 duty=5000 导致异常狂转。隔离旧进程后，断电核查 sysfs 读回确认左负右正（Motor_SetPwm(-pwmL, pwmR)），按键驱动 read 返回 0 故加 0xff 哨兵（实测按下到 PWM 输出 2060 ms）。"
        },
        {
          title: "案例 2（12/04）：550 提档到 580 反而更慢的饱和瓶颈",
          source: "docs/决赛提速优化规划-2026-12-04.md（本地归档）",
          detail: "550 档实跑 25.33~25.84 s，提至 580 档跑出 25.92 s 并未变快。核对当时加速 PWM 已达 5369 / 5500（接近 5500 上限触顶），后续 W0 放开电容上限至 6000/7000（650 档三圈跑出 18.80→17.69→16.77 s 净时），P1C 进一步升至 8500 并上 FF+PI。"
        },
        {
          title: "案例 3（12/07）：W2 小 S 弯振荡破案（第 52 vs 54 行）",
          source: "docs/logs/w2-session2-610.log（本地归档）",
          detail: "相邻仅 0.2 s 的两行日志：L52 center=112 (err +32), pulse=1509, ref=547/435, enc=598/509, pwm_cmd=+50/-227（反刹）→ L54 center=48 (err -32), pulse=1692, ref=433/545。证实视觉中心本身 0.2 s 甩了 64 px，不能盲降舵机 Kp，催生直线走廊。"
        }
      ],
      telemetryTable: {
        caption: "Dec 8 P1C 650 全圈实车遥测分层口径对照（来源：docs/logs/p1c-650-full-20261208/aicar_telemetry.bin，12.0 MB）",
        headers: ["统计口径 / 分母", "拍数", "drops", "period_us (mean / P99 / max)", "exec_us (mean / P99 / max)", "关键结论"],
        rows: [
          ["全文件（含待机与停机后）", "75,038", "0", "5000.77 / 5059 / 26754", "51.04 / 123 / 225", "max 26754 µs 发生在 tick=297 未发车态"],
          ["有效跑圈（tick 22048..27018）", "4,971", "0", "4999.50 / 5064 / 5237", "57.44 / 139 / 225", "含双环驻留 2.030s，行进中 max 仅 5.237 ms"],
          ["纯驱动态（TEL_DRIVE != 0）", "4,565", "0", "4999.50 / 5062 / 5237", "57.73 / 139 / 225", "NoLine=0；走廊激活 1,549 拍（33.93%）"]
        ]
      },
      codeRefs: [
        {
          file: "tests/decode_telemetry.py",
          func: "AICRTEL1 Struct & Decoder",
          startLine: 11,
          endLine: 39,
          anchorLine: 11,
          keyword: "AICRTEL1",
          trackedOnGitHub: true,
          snippet: `HEADER = struct.Struct("<8sIIQQ")
RECORD = struct.Struct("<QIIIffi6Iii4fii5fI6fd9B7x")
assert HEADER.size == 32 and RECORD.size == 160
FIELDS = (
    "timestamp_us", "tick_seq", "period_us", "exec_us",
    "center", "pid_output", "pulse",
    "full_l", "full_r", "low_l", "low_r", "ctrl_l", "ctrl_r", "dir_l", "dir_r",
    "enc_l", "enc_r", "ref_l", "ref_r", "pwm_l", "pwm_r",
    "raw_l", "raw_r", "dist_l", "dist_r", "far_curve_error", "frame_id",
    "far_res", "min_clr", "slope", "raw_center", "target_col", "out_center",
    "error", "flags", "corridor_state", "reject", "obs_rows", "far_rows", ...
)`
        }
      ],
      evidence: [
        "Dec 8 650 调试圈 ROI 录像（aicar_frames.bin）：1,300 帧全部 valid，avg_fps=52.36，drops=0，走廊标记 500 帧，环 2 帧，斑马线 28 帧。",
        "Dec 8 去重驱动走廊 403 帧均值：平均绝对偏心 |center - 80| 从 10.725 px 降至 10.293 px；典型帧 tick 25867/fid 6714 从 103.59 拉回 83.635（pulse=1600, ref=650/650）。",
        "诚实边界：仓库缺乏同车同电量仅开关走廊的单变量 A/B 圈速实验，无法给出“走廊省了几秒”的精确数字；且 26.733 决赛圈未归档 bin/log。"
      ],
      qas: [
        {
          q: "为什么不能只看全文件 period max=26754 µs 就断定实时性失控，也不能只看均值 5000.77 µs 说实时性完美？",
          a: "均值会掩盖尾部抖动，而全文件 75,038 拍里前 22,000 拍是未发车空转等待。切出有效跑圈 4,971 拍后，period P99=5064 µs、max=5237 µs，所有 >22 ms 的毛刺全在待机态。必须先按业务状态切片再看分布分位数。"
        },
        {
          q: "12 月 8 日算出来的 16.587 s 和决赛 26.733 s 是什么关系？",
          a: "16.587 s 是 12 月 8 日调试圈（LEAVING_START->STOP_REQUESTED 24.587 s）假定零罚时、双环满奖 -8 s 后的理论折算；但日志不能测量前轴距环心厘米数与后轴距终线米数。12 月 13 日决赛 26.733 是独立记录，绝对不能再减 8 秒。"
        }
      ]
    },

    {
      id: "m4",
      code: "04",
      category: "primary",
      title: "小 S 弯可行域直线走廊与远近前瞻速度规划",
      tagline: "不盯扭曲的逐行中线，而用 25 斜率多行净空交集判断能否安全直穿",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 650 核心创新；Dec 8 实车 403 驱动帧验证；R6 13 组实车录像回放零误报通过",
      problem: [
        "连续小 S 弯道总宽度足够车体直线斜穿，但逐行左右边界中点随 S 弯左右摆动，直接追中线会导致反复打舵与频繁触发弯道减速/反刹。",
        "如果强行把中线做低通平滑或直接拉直，又会在遇到前方真急弯时把弯吃掉导致冲出赛道。"
      ],
      principle: [
        "可行域直线走廊：取第 6~76 行观测边界，近段（<=50 行）扣 max(5, 0.16*est_w) 余量，远段（51~76 行）扣 max(3, 0.11*est_w) 余量；要求近段 >=26 行、远段 >=14 行且非十字/障碍/斑马/靶环路段。",
        "25 组候选斜率区间求交：对 b ∈ [-0.48, +0.48]（步长 0.04），反解直线 x(r) = a + b*(r - 40) 在每一行允许通过的截距区间 [lo, hi] 并取交集。要求可达性 x_near ∈ [25, 135]、a_pick ∈ [45, 115]、半宽净空 clr >= 2.0 px，连续 2 帧成立才激活（遇到真急弯交集为空立即 1 帧退出）。",
        "远近前瞻与控制解耦：走廊激活时用平滑截距 a_out 替代 turning_center_f、视觉端清零 far_curve_error，控制端豁免近端弯减和弯道反刹（仍保留差速保护）；非走廊时，近端打角 |steer|>0.20 与远端弯道偏差 far_err>26 px（52~76 行）取较大值驱动 curve_scale = clamp(1 - 0.47*q, 0.35, 1)，纯远端提示只收油不反刹。"
      ],
      formulas: [
        "直线模型: x(r) = a + b * (r - 40),   b = -0.48, -0.44, ..., +0.48 (共 25 组)",
        "行约束求交: lo = max(lo, l + margin - b*(r-40)),   hi = min(hi, r - margin - b*(r-40))",
        "选优: clr = 0.5*(hi - lo) >= 2.0;   score = clr - w_b * |b - b_ref| - 0.08 * |a - a_ref|",
        "远端前瞻: far_steer = clamp((far_err - 26) / 44, 0, 0.75);   v_des = eff_speed * clamp(1 - 0.47 * max(eff_curve_steer, far_steer), 0.35, 1)"
      ],
      implementationNotes: [
        "P1C 主链完全运行在 160×97 ROI 像素坐标下，未使用全图逆透视变换（IPM）；单侧贴边丢线时仅跳过被裁剪侧约束。",
        "R6 实验差异（非 P1C）：R6 新增 far_ring_candidate 远环候选与 590 首环预减速、obstacle_pass 530 限速，P1C 均不含这些逻辑。"
      ],
      demos: ["demo-corridor"],
      codeRefs: [
        {
          file: "firmware/app/src/image.cpp",
          func: "calcTurningCenter",
          startLine: 3023,
          endLine: 3093,
          anchorLine: 3024,
          keyword: "g_straight_corridor_hold",
          trackedOnGitHub: true,
          snippet: `// 扫描候选斜率 b in [-0.48, +0.48]，步长 0.04（25 组），基准行 r0 = 40
for(int bi = -12; bi <= 12; ++bi)
{
    const double b = static_cast<double>(bi) * 0.04;
    double lo = 0.0, hi = static_cast<double>(IMG_W - 1);
    for(int idx = 0; idx < total_rows; ++idx)
    {
        const auto &c = rows[idx];
        const double t = static_cast<double>(c.row) - 40.0;
        if(c.l_obs) lo = std::max(lo, static_cast<double>(c.l) + c.margin - b * t);
        if(c.r_obs) hi = std::min(hi, static_cast<double>(c.r) - c.margin - b * t);
        if(lo > hi) break;
    }
    if(lo > hi) continue;
    const double clr = 0.5 * (hi - lo), a_pick = 0.5 * (lo + hi);
    const double x_near = a_pick - 34.0 * b;
    if(x_near < 25.0 || x_near > 135.0 || a_pick < 45.0 || a_pick > 115.0) continue;
    if(clr < 2.0) continue;
    ...
}`
        }
      ],
      evidence: [
        "Dec 8 P1C 650 实车走廊单帧日志（tick 25867, fid 6714）：raw_center=103.59 → out_center=83.635, min_clr=7.475 px, slope=-0.48, pulse=1600, ref=650/650。",
        "Dec 8 全圈走廊拒接统计（4,565 驱动拍）：Ok=1,549, HardOutside=1,211（真弯安全退出）, FarCountLow=1,028, NotPlainRoad=514, Confirming=126, ClearanceLow=85, NoLine=0。",
        "局限性：依赖 51~76 行远端边界观测（需 far_cnt>=14）；若远端全丢或大反光遮挡会立即退出走廊退回普通加权中心。"
      ],
      qas: [
        {
          q: "为什么直线走廊敢把斜穿角度放开到 ±0.48，又怎么保证不把真急弯吞掉？",
          a: "因为小 S 弯经常斜向贯通视野，固定零斜率会把可直穿路段判死；通过 25 个斜率搜索最大净空直线并在近段扣 16%、远段扣 11% 车体余量，同时强制要求 far_cnt>=14（第 51~76 行远端必须看清门框）、clr>=2 px 且连续 2 帧可行才接入。一旦前方出现真急弯，区间交集立刻为空，1 帧内瞬时退出恢复正常过弯。"
        },
        {
          q: "直线走廊接管时，为什么不把差速也一并关掉？",
          a: "control.cpp:670 只把 eff_curve_steer 置 0（豁免弯道减速和反刹），而下方的 diff = clamp(diff_k * steer, -0.3, 0.3) 依然正常计算——因为走廊可能带斜率把中心拉向一侧或退出口时舵机仍有微角，保留温和差速有利于姿态顺滑且单轮受 700 硬上限保护。"
        }
      ]
    },

    {
      id: "m5",
      code: "05",
      category: "primary",
      title: "200Hz 软实时控制与三缓冲 / 环形队列并发架构",
      tagline: "视觉 ~52 FPS 与控制 200 Hz 异步解耦，读端零互斥锁、写端串行保护",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 全架构核心；R6 p0-rt / button ASan+TSan 通过；Dec 8 实车 200Hz 周期 P99=5064 µs",
      problem: [
        "OpenCV 读图+搜线耗时 ~19 ms（~52 FPS）且受光照、元素复杂度波动，如果把控制和 PWM 输出放在主循环里，控制周期将严重抖动导致轮速闭环失稳。",
        "多变量直接裸读会出现“一半新帧中心 + 一半旧帧走廊标志”的数据撕裂；串口打印或写盘若放在 5 ms 控制线程里则会阻塞控制节拍。"
      ],
      principle: [
        "双循环 + 尽力而为软实时调度：Pit_timer::timerLoop（zf_driver_pit.cpp:67-117）尝试设置 PR_SET_TIMERSLACK=1、SCHED_FIFO(60) 与 mlockall(MCL_CURRENT|MCL_FUTURE)，用 clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME) 绝对时间唤醒，超限不突发追赶而是跳拍对准，并用实际 period_us 限幅 [1ms, 50ms] 传入 dt。",
        "LatestSnapshot<T> 三缓冲（latest_snapshot.h）：维护 3 块槽位 slots_[3] 与原子 middle_（低 2 位索引 + bit2 kDirty），Publish 与 Read 使用 memory_order_acq_rel / acquire 原子交换槽位。5 ms 控制端 100% 无锁读取，写端多写者（主循环与 Web 指令）由外部互斥锁串行化。",
        "TelemetryRing SPSC 无锁环形队列（telemetry_ring.h）：2048 槽（约 10.24 s 缓冲），head_/tail_/drops_ 按 64 B 缓存行对齐防伪共享。5 ms 控制拍非阻塞 Push 160 B 定长结构体，低优先级消费线程每 100 ms 批量落盘。"
      ],
      formulas: [
        "LatestSnapshot<T>::Publish: slots_[back_] = v;  back_ = middle_.exchange(back_ | kDirty, acq_rel) & 3",
        "LatestSnapshot<T>::Read: if (middle_.load(acquire) & kDirty) front_ = middle_.exchange(front_, acq_rel) & 3; return slots_[front_]",
        "StartButtonController: state_ = (generation << 2) | kPending(2) | kRunning(1), 单个 32 位原子 CAS 实现发车倒计时与 STOP 优先级仲裁"
      ],
      implementationNotes: [
        "严格术语边界①：SCHED_FIFO(60) 与 mlockall 返回值被 (void) 忽略，且控制拍内有同步文件/sysfs I/O，属于标准用户态 Linux 的尽力而为软实时（best-effort soft-RT），绝非硬实时保证。",
        "严格术语边界②：LatestSnapshot 读端无锁、TelemetryRing SPSC 无锁，但视觉写端用 g_vision_writer_mutex、配置写端用 g_mailbox_mutex、运行态切换用 g_run_mutex，属于局部无锁设计而非全系统绝对无锁。",
        "跨局隔离：g_run_generation 在每次 START/STOP/按键启动/编码器故障时递增，抓图前采样并在元素状态机复核，彻底防止上一局残留元素跨局误触发。"
      ],
      demos: ["demo-triple-buf", "demo-timeline"],
      codeRefs: [
        {
          file: "firmware/app/inc/latest_snapshot.h",
          func: "LatestSnapshot<T>::Publish / Read",
          startLine: 11,
          endLine: 40,
          anchorLine: 19,
          keyword: "middle_.exchange(back_ | kDirty",
          trackedOnGitHub: true,
          snippet: `template <class T>
class LatestSnapshot {
public:
    static_assert(std::is_trivially_copyable<T>::value, "Snapshot payload must be trivially copyable");
    static_assert(std::atomic<uint32_t>::is_always_lock_free, "Snapshot index must be lock-free");
    void Publish(const T &value) {
        slots_[back_] = value;
        back_ = middle_.exchange(back_ | kDirty, std::memory_order_acq_rel) & kIndexMask;
    }
    T Read() {
        if (middle_.load(std::memory_order_acquire) & kDirty) {
            front_ = middle_.exchange(front_, std::memory_order_acq_rel) & kIndexMask;
        }
        return slots_[front_];
    }
};`
        },
        {
          file: "firmware/ZF/zf_driver/zf_driver_pit.cpp",
          func: "ConfigureRealtimeThread / timerLoop",
          startLine: 67,
          endLine: 117,
          anchorLine: 67,
          keyword: "PR_SET_TIMERSLACK",
          trackedOnGitHub: true,
          snippet: `void ConfigureRealtimeThread()
{
    (void)prctl(PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
    const int min_priority = sched_get_priority_min(SCHED_FIFO);
    const int max_priority = sched_get_priority_max(SCHED_FIFO);
    if (min_priority >= 0 && max_priority >= min_priority) {
        sched_param param{};
        param.sched_priority = std::clamp(60, min_priority, max_priority);
        (void)sched_setscheduler(0, SCHED_FIFO, &param);
    }
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
}`
        },
        {
          file: "firmware/app/inc/telemetry_ring.h",
          func: "TelemetryRing::Push / Pop",
          startLine: 65,
          endLine: 108,
          anchorLine: 72,
          keyword: "kCapacity = 2048",
          trackedOnGitHub: true,
          snippet: `bool Push(const TelemetryRecord &record) {
    const uint32_t head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) == kCapacity) {
        drops_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    records_[head & (kCapacity - 1u)] = record;
    head_.store(head + 1u, std::memory_order_release);
    return true;
}`
        }
      ],
      evidence: [
        "Dec 8 P1C 650 实车遥测：有效跑圈 4,971 拍（24.85s）period_us mean=4999.50, P99=5064, max=5237 µs; exec_us mean=57.44, P99=139, max=225 µs; drops=0。",
        "离线并发/实时性验证：R6 tests/final-wsl.log 中 p0-rt（6 PASS, 100 拍 drops=0）与 button（ASan/UBSan + TSan 双 PASS）。",
        "局限性：5 ms 拍内直接同步调用 sysfs write/lseek 写电机/舵机，遇到内核或闪存高负载时仍存在毫秒级内核阻塞风险。"
      ],
      qas: [
        {
          q: "为什么敢说配置了 SCHED_FIFO(60) 和 mlockall，却不能说自己是硬实时系统？",
          a: "一是因为代码里通过 (void) 忽略了 sched_setscheduler 和 mlockall 的返回值，在无 CAP_SYS_NICE 权限时会静默退回普通调度；二是标准 Linux 内核没有 PREEMPT_RT 确定性保证，且控制回调内部直接做同步文件/sysfs I/O。它提供的是尽力而为的低抖动软实时，并用 ClampControlDt(1~50ms) 容忍偶发抖动。"
        },
        {
          q: "为什么 LatestSnapshot 用三缓冲而不是双缓冲或读写锁？",
          a: "读写锁会让 5 ms 控制线程在视觉写数据时短暂等待甚至发生优先级反转；双缓冲无法保证读写端各占一块独立内存同时无冲突交换；三缓冲通过 middle_ 原子交换保证读端永远无锁拿到完整一致的最近快照，写端永远不阻塞。"
        },
        {
          q: "如果在 2 秒发车倒计时期间用户点 STOP 或拔掉按键怎么仲裁？",
          a: "StartButtonController 把 (generation<<2)|kPending|kRunning 打包进单一 std::atomic<uint32_t> state_。2 秒到期启动时必须用 CAS 验证 token 未变才能切入 kRunning；任何 STOP 或读取错误都会立刻递增 generation 并清零标志位，CAS 必然失败从而无条件取消发车。"
        }
      ]
    },

    {
      id: "m6",
      code: "06",
      category: "primary",
      title: "主动电制动、低速释压与编码器故障保护",
      tagline: "靶环/终点快速停稳不滑出奖励区，同时防止低速反拖倒车与传感器失灵失控",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 650 启用；Dec 8 实车双环稳停+终点停机验证通过；与 P1D/R6 制动分支清晰区分",
      problem: [
        "650 档高速冲到靶环或终点时若仅靠滑行（PWM=0）停不进 1 米奖励区；但若持续输出满额反转制动力矩，轮子抱死停转后车模会直接开始高速倒车。",
        "如果编码器硬件断线或 GPIO 读取异常，闭环反馈会突然变 0 或乱跳，控制器会误以为车没动而输出满 PWM 狂飙。"
      ],
      principle: [
        "靶环与终点统一电制动（control.cpp:860-946）：前 8 拍（40 ms）将制动上限从 0.60625 线性爬坡至 1.0 * ring_brake_max_pwm（P1C 650 为 5000），避免瞬间冲击打滑。",
        "逐轮低速释压与 3 拍确认：按轮速分段施加制动力矩（>100 增益 22、下限 1300；<=100 增益 18、下限 750）；一旦单轮滤波速度降到 <=15.0 或检测到 stalled，该拍立即释放制动力（mag=0），连续 3 拍（15 ms）<=15 才永久锁死该轮完成标志。双侧均在制动时施加 ±900 平衡限幅防止左右偏刹甩尾；硬超时 180 拍（900 ms）。",
        "编码器采集与“停滞 vs 失效”隔离：原始速度 10^8/(full*100)*dir_sign*2.0 经 0.35/0.65 低通滤波。脉冲停滞 >=16 拍（80 ms）仅标 stalled=1（合法静止，raw.valid 保持 1）；只有硬件未就绪或 GPIO 方向非 0/1 才判 invalid，在闭环驱动态立即触发 StopForEncoderFault 急停并记录故障代号。",
        "双检查 TOCTOU 保护：在调用 Motor_SetPwm 前后各校验一次 shutdown / run_token / stop_generation，中途失效立即补 Motor_Stop() 归零（duty=25000）。"
      ],
      formulas: [
        "前 8 拍爬坡: ramp = 0.55 + 0.05625 * ticks   (ticks=1..8 -> 0.606..1.000)",
        "单轮反刹力矩: mag = clamp(v * (v>100 ? 22 : 18), min(v>45 ? 1300 : 750, max_brake), max_brake)",
        "双侧对称防甩尾: mag_L = min(orig_L, orig_R + 900);  mag_R = min(orig_R, orig_L + 900);  释放阈值 v <= 15.0 (连续3拍)",
        "编码器测速与滤波: v_raw = clamp(1e8 / (full * 100) * dir_sign * 2.0, -2000, 2000);   v_f = 0.35 * v_raw + 0.65 * v_f_prev"
      ],
      implementationNotes: [
        "严格术语边界：该方案基于轮速传感器低于 15 立即释压并防偏刹，没有车体对地真实速度或独立滑移率估计，不能等同于完整汽车 ABS。",
        "版本差异（绝不混淆）：P1D（original/car-source）把这段换成了基于参考减速度 1450 的滑移率制动；R6（p1c-ring6-source）则在 580/610 档第 8 拍后增加了最高 +400 的中低速增刹；P1C 冠军版均不含这两项。"
      ],
      demos: [],
      codeRefs: [
        {
          file: "firmware/app/src/control.cpp",
          func: "Control_UpdateTick (Active Braking & TOCTOU)",
          startLine: 880,
          endLine: 980,
          anchorLine: 882,
          keyword: "kBrakeStopSpeed",
          trackedOnGitHub: true,
          snippet: `constexpr unsigned int kMaxBrakeTicks = 180; // 180 * 5ms = 900ms 硬超时保护
constexpr float kBrakeStopSpeed = 15.0f;
const float ramp = (g_brake_ticks <= 8u) ? (0.55f + 0.05625f * static_cast<float>(g_brake_ticks)) : 1.0f;
// 左轮为例：
if (!g_brake_done_l) {
    if (encoder.left.stalled) { g_brake_done_l = true; }
    else if (encoder.left.speed_f <= kBrakeStopSpeed) {
        if (++g_brake_low_ticks_l >= 3u) g_brake_done_l = true; // 单拍<=15立即释压(mag_l=0)
    } else {
        g_brake_low_ticks_l = 0;
        const float gain = spd > 100.0f ? 22.0f : 18.0f;
        const float min_brake = spd > 45.0f ? 1300.0f : 750.0f;
        const float max_brake = static_cast<float>(tick.config.ring_brake_max_pwm) * ramp;
        mag_l = static_cast<int>(std::lround(clamp_float(spd * gain, std::min(min_brake, max_brake), max_brake)));
    }
}
if (mag_l > 0 && mag_r > 0) {
    const int orig_l = mag_l, orig_r = mag_r;
    mag_l = std::min(orig_l, orig_r + 900);
    mag_r = std::min(orig_r, orig_l + 900);
}
output.pwm_left = mag_l;   // 左轮前进为负，刹车为正
output.pwm_right = -mag_r; // 右轮前进为正，刹车为负`
        },
        {
          file: "firmware/driver/src/encoder_driver.cpp",
          func: "SampleChannel / Encoder_UpdateDt",
          startLine: 68,
          endLine: 115,
          anchorLine: 68,
          keyword: "ENCODER_STALL_TIMEOUT_TICKS",
          trackedOnGitHub: true,
          snippet: `if (!channel.ready || Encoder_ReadSample(&channel.device, &sample.raw) != 0 || !sample.raw.valid) {
    ResetFeedback(channel);
    return sample;
}
if (channel.unchanged_ticks >= ENCODER_STALL_TIMEOUT_TICKS) {
    sample.stalled = 1;
    channel.filtered_speed_f = 0.0f;
    channel.filter_initialized = 0;
    return sample; // 注意：停滞时 sample.raw.valid 保持 1，不会触发无效故障急停
}
const float speed = static_cast<float>(Encoder_CalcSpeedFromSample(&sample.raw) * channel.dir_sign * channel.scale);
sample.raw_speed_f = std::clamp(speed, -ENCODER_MAX_ABS_SPEED, ENCODER_MAX_ABS_SPEED);
sample.speed_f = ENCODER_SPEED_FILTER_ALPHA * sample.raw_speed_f;
if (channel.filter_initialized) sample.speed_f += (1.0f - ENCODER_SPEED_FILTER_ALPHA) * channel.filtered_speed_f;`
        }
      ],
      evidence: [
        "Dec 8 P1C 650 实车遥测：双环均正常完成制动与恢复（Ring 1 tick 23652..23854, 1.015s；Ring 2 tick 26505..26707, 1.015s），未触发 180 拍超时。",
        "Oct 20 断电验证：Motor_Stop 输出占空比精确归中至 25000 ns（周期 50000 ns）。",
        "局限性：无实测前轴距环心厘米数记录，低速释压后的余速滑行距离受场地摩擦影响。"
      ],
      qas: [
        {
          q: "为什么连续 3 拍 <=15 才锁死完成标志，单拍 <=15 就必须立刻撤掉刹车？",
          a: "单轮速度降到 15 以下的瞬间如果不立即把制动力归零，下一拍就能把车轮反拖倒转；但编码器可能因单次采样波动短暂跌到 15 以下，所以“单拍先释压保证不倒拖，连续 3 拍（15 ms）确认才永久锁死结束”。"
        },
        {
          q: "车辆起步前轮子静止，编码器一直没脉冲，为什么不会触发 StopForEncoderFault？",
          a: "encoder_driver.cpp 严格区分了“合法静止停滞（stalled=1, raw.valid=1）”与“传感器失效（!ready 或 GPIO 读取非 0/1 导致 raw.valid=0）”。闭环驱动只对 raw.valid==0 触发故障急停。"
        }
      ]
    },

    {
      id: "s1",
      code: "S1",
      category: "supplemental",
      title: "补充：视觉预处理、搜线重建与靶环/斑马线状态机",
      tagline: "160×97 灰度镜像+手算 Otsu、两遍连通搜线、11×11 积分图靶环与防误触双状态机",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 启用；R6 在此基础上新增远环候选与 580/650 避障辅助（非 P1C）",
      problem: [
        "OpenCV cv::threshold(OTSU) 需再遍历一遍像素，且全图固定/全局二值化容易漏掉靶环内部低对比小孔洞。",
        "起跑线和终点线外观都是斑马线，同一个靶环在停稳起步时也会连续多帧留在视野里，必须靠状态机防止起步即停或同环连停两次。"
      ],
      principle: [
        "单遍镜像 + 全局 Otsu：CopyMirroredGrayRow 水平镜像（列 c -> 159-c，补偿倒装相机）同时统计 256 级直方图，ComputeOtsuThreshold 最大化类间方差求 T，严格 pixel > T 判白（130 仅为开机初始值）。",
        "两遍搜线与特殊路段修复：ScanWhiteBlocks 每行缓存白块；find_edges(true) 预扫供十字检测；find_edges(false) 精搜结合 6 行 OLS 主路锚点与前瞻评分；支持六级十字拼接、右侧贝塞尔急弯重建（左弯镜像复用）、透视行宽学习与 2 帧确认避障（free_fraction < 0.58 触发 50% 减速）。P1C 主链无全图 IPM。",
        "靶环局部检测与状态机：在候选 ROI 用 11×11 积分图局部均值减 3 提取亮孔，经形状、4 向射线壳层与对比度（>=18）确认；RingStopTracker 触发后立即排队 NCNN 推理，在有效帧上满足 hold>=1000ms && 制动完成 && !NCNN忙 恢复（兜底 3000 ms），进 2500 ms 冷却；ZebraFinishTracker 经 WAIT_START -> LEAVING_START -> RUNNING -> FINISH_APPROACH(限速320) -> STOP_REQUESTED（P1C 默认延时 0 ms），支持 3500 ms 漏起线回退与终点绝对优先权。"
      ],
      formulas: [
        "Otsu 类间方差: sigma^2(T) = q1(T) * q2(T) * (mu1(T) - mu2(T))^2;   白像素: IMG[r][c] > T",
        "靶环局部自适应: local_white = (pixel * area > sum_11x11 - 3 * area)",
        "Ring 恢复条件: (frame_valid && hold_elapsed >= 1000ms && BrakeDone && !NcnnBusy) || hold_elapsed >= 3000ms"
      ],
      implementationNotes: [
        "坐标陷阱：cv::Mat 按 (row, col) 索引，而 ImagePoint.x 存逻辑行（0=最贴近车头，96=最远）、ImagePoint.y 存列。",
        "R6 新增内容（非 P1C）：far_ring_candidate.h 远环候选、580/650 避障扩展与 zebra stop_delay_ms=120ms。"
      ],
      demos: [],
      codeRefs: [
        {
          file: "firmware/app/inc/image_preprocess.h",
          func: "ComputeOtsuThreshold / CopyMirroredGrayRow",
          startLine: 10,
          endLine: 53,
          anchorLine: 10,
          keyword: "CopyMirroredGrayRow",
          trackedOnGitHub: true,
          snippet: `for(int level = 0; level < 256; ++level) {
    const double probability = hist[level] * scale;
    mean1 *= q1; q1 += probability;
    const double q2 = 1.0 - q1;
    if(std::min(q1, q2) < epsilon || std::max(q1, q2) > 1.0 - epsilon) continue;
    mean1 = (mean1 + level * probability) / q1;
    const double mean2 = (mean - q1 * mean1) / q2;
    const double variance = q1 * q2 * (mean1 - mean2) * (mean1 - mean2);
    if(variance > best_variance) { best_variance = variance; threshold = static_cast<uint8_t>(level); }
}`
        },
        {
          file: "firmware/app/inc/ring_detector_fast.h",
          func: "DetectTargetRingsFast (11x11 Integral Box)",
          startLine: 198,
          endLine: 215,
          anchorLine: 200,
          keyword: "kRadius = 5",
          trackedOnGitHub: true,
          snippet: `constexpr int kRadius = 5; // 11x11 box
constexpr int kC = 3;
for (int y = 0; y < rh; ++y) {
    const int y0 = std::max(0, y - kRadius), y1 = std::min(rh - 1, y + kRadius);
    const uint8_t *src = img[roi.r0 + y] + roi.c0;
    for (int x = 0; x < rw; ++x) {
        const int x0 = std::max(0, x - kRadius), x1 = std::min(rw - 1, x + kRadius);
        const int32_t area = (y1 - y0 + 1) * (x1 - x0 + 1);
        const int32_t sum = sat[y1 + 1][x1 + 1] - sat[y0][x1 + 1] - sat[y1 + 1][x0] + sat[y0][x0];
        local_white[y][x] = (static_cast<int32_t>(src[x]) * area > sum - kC * area) ? 1u : 0u;
    }
}`
        }
      ],
      evidence: [
        "R6 tests/final-wsl.log 中 p1-vision-fast 12/12 PASS（5,000 帧零误报，ASan 下 78.92 µs/帧）；replay.log 13 组实车录像共 19,949 帧（含 P1C 650 1,300 帧）回放通过。",
        "Dec 8 P1C 650 实车环停与终点停机全部准确触发，未出现起跑线误停或同环重触发。"
      ],
      qas: [
        {
          q: "为什么主赛道用全局 Otsu，靶环检测却改用 11×11 积分图局部自适应？",
          a: "主赛道整体黑白反差大、要求速度极快；而靶环位于赛道内部，在略过曝或偏暗光照下全局 Otsu 容易把黑环内的小白芯吞掉，因此先定位小块候选 ROI，再用 O(1) 复杂度的积分图做 11×11 局部均值对比。"
        }
      ]
    },

    {
      id: "s2",
      code: "S2",
      category: "supplemental",
      title: "补充：NCNN 异步推理、预推理缓存与蜂鸣播报",
      tagline: "低优先级单线程推理隔离 CPU 抢占，利用元信息缓存实现环停后 0.1 ms 查表",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "P1C 启用；Dec 8 实车两次环停均 cache=1 耗时 0.1 ms；R6 p1-ncnn-cache 3/3 PASS",
      problem: [
        "在龙芯 2K0300 上跑一次 64×64 NCNN 分类约需 185~200 ms（12/04 实测），若在控制线程或等完全停稳后再同步推理，既会卡死 5 ms 周期又会延长驻留耗时。",
        "若不限制 NCNN 线程数，OpenMP 默认多线程会与 52 FPS 视觉和 200 Hz 控制抢 CPU。"
      ],
      principle: [
        "低优先级与线程隔离：g_worker 与 g_watcher 设为 nice +10 与 SCHED_IDLE，LQ_NCNN 强制 num_threads=1 关闭 Vulkan，防止多线程上下文争抢。",
        "WatchLoop 预推理 + 双队列优先级：启动时扫描并借助 Linux inotify（IN_CLOSE_WRITE | IN_MOVED_TO）监听 /home/root/model_image_receive/model_image_*.jpg，在发车前或巡航空闲期后台预推理。环停到来时主线程立即把紧急任务推入 g_jobs（优先于 g_preinfer_jobs 出队）。",
        "文件元数据缓存：以 FileStatKey{mtime_sec, mtime_nsec, file_size} 搭配 g_cache_generation 为键，推理前后复核文件属性一致后写入 g_infer_cache，匹配后直接读取类别并按 武器 1 / 物资 2 / 交通工具 3 声蜂鸣播报（每声 180 ms 响 + 150 ms 停）。"
      ],
      formulas: [
        "Cache Key = (image_path, st_mtime_sec, st_mtime_nsec, st_size, g_cache_generation)",
        "类别映射: weapon(武器) -> 1 声;   supply(物资) -> 2 声;   vehicle(交通工具) -> 3 声"
      ],
      implementationNotes: [
        "严格术语边界①：缓存命中（cache=1, ms=0.1）只是跳过 imread 与 Infer 重复计算，真正的计算成本已在后台预推理期间支付，绝不是“零延迟推理”。",
        "严格术语边界②：g_jobs 优先于 g_preinfer_jobs 仅是队列出队优先级，单工作线程不能抢占已经在执行中的一次 ExecutePreInfer()。"
      ],
      demos: [],
      codeRefs: [
        {
          file: "firmware/app/src/ncnn_task.cpp",
          func: "ExecuteJob / WorkerLoop",
          startLine: 247,
          endLine: 280,
          anchorLine: 247,
          keyword: "StatFileKey",
          trackedOnGitHub: true,
          snippet: `FileStatKey stat_key;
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
...
const bool ok = cache_hit ? true : (infer_fn
    ? infer_fn(job.image_path, raw_label, confidence, error)
    : RunDefaultInfer(job.image_path, raw_label, confidence, error));`
        }
      ],
      evidence: [
        "Dec 8 P1C 650 日志：Ring 1 weapon(武器) conf=0.9916 ms=0.1 beeps=1 cache=1；Ring 2 supply(物资) conf=0.9140 ms=0.1 beeps=2 cache=1。",
        "离线测试：R6 tests/final-wsl.log 中 ncnn-task 与 p1-ncnn-cache（3 PASS：覆盖缓存命中、mtime/size 变更失效、MODEL_SIZE 变更失效）。"
      ],
      qas: [
        {
          q: "如果裁判赛前刚替换了图片但还没完成后台预推理，车就已经触发环停怎么办？",
          a: "缓存未命中会立即正常执行 RunDefaultInfer()（约 190 ms），而 RingTracker 的恢复门控会等待 hold>=1000 ms && !NcnnTask_IsBusy()，最长兜底 3000 ms，因此既不会漏识别也不会超过规则 5 秒原地停滞上限。"
        }
      ]
    },

    {
      id: "s3",
      code: "S3",
      category: "supplemental",
      title: "补充：LoongArch 交叉编译、版本边界与固化部署体系",
      tagline: "三端环境分工、CMake 交叉编译、三端 SHA256 一致性检验及 P1C / R6 / P1D 清晰界限",
      status: { inSource: true, enabled: true, offlineTested: true, vehicleVerified: true },
      statusNote: "p1c-vm-build-20261208.log 26 个编译单元全绿通过，三端 SHA256 完全一致",
      problem: [
        "Windows 宿主机与 x86 Ubuntu VM 都无法直接执行龙芯 LoongArch64 机器码；而实验期同时存在 W 系列、P1C、R6、P1D 多个分支，极易误传或误讲混功能。"
      ],
      principle: [
        "三端职责分离：Windows 编辑代码/跑 Node 上位机（3000/3001/8768）与日志归档；Ubuntu VM 承载 loongarch64-linux-gnu-g++ 8.3.0 交叉编译（链接 OpenCV 4.12.0 + NCNN）与原生 OpenCV 4.2.0 视觉回归；龙芯 2K0300 运行独立命名固化产物。",
        "CMake 关键序：include(cross.cmake) 必须在 project() 之前锁定交叉链；-O3 -flto -fno-math-errno -fno-trapping-math 保留 std::isfinite 保护而不开 -ffast-math；只选 ZF 3 个源文件避免符号冲突。",
        "固化发布门禁（race_p1c.sh）：启动前强制扫描 /proc 拦截 testall、校验 SHA256=aeb7f4ac...160d75、检查模型文件与 /dev/video0 占用，默认 --race --preset=610（赛场传 650 或 5）。"
      ],
      formulas: [
        "CMake 构建序: include(cross.cmake) -> cmake_minimum_required -> project -> Release Flags (无 fast-math) -> find_package(OpenCV) -> add_executable(26 TU) -> target_link_libraries(OpenCV, ncnn, pthread, m)"
      ],
      implementationNotes: [
        "P1C 冠军版（p1c-source）：默认终点延时 0 ms，单环持标志 bool，含基本避障与速度分段 ABS 制动。",
        "R6 后期实验线（p1c-ring6-source）：新增 far_ring_candidate.h 远环候选、650 二环转向柔化与首环预减速 590、580/610 环刹增力 +400、580/650 避障辅助、终点延时 120 ms。",
        "P1D 后期实验线（original/car-source）：将 control.cpp 制动改写为参考轮速滑移率控制，也是 tests/run-all-wsl-tests.sh 默认测试目标。"
      ],
      demos: [],
      codeRefs: [
        {
          file: "firmware/CMakeLists.txt",
          func: "Build & Cross Toolchain Config",
          startLine: 1,
          endLine: 67,
          anchorLine: 1,
          keyword: "include(cross.cmake)",
          trackedOnGitHub: true,
          snippet: `include(cross.cmake)
cmake_minimum_required(VERSION 3.5)
project(project VERSION 0.1.0 LANGUAGES C CXX)
...
# Keep finite-value guards intact; do not enable fast-math.
# LS2K0300 has no LSX/LASX, so keep the toolchain's baseline ISA.
set(RELEASE_FLAGS "-O3 -flto -ffunction-sections -fdata-sections -fvisibility=hidden -fno-math-errno -fno-trapping-math")
...
add_executable(\${PROJECT_NAME} \${SRC} \${ZF_SRC})
target_link_libraries(\${PROJECT_NAME} \${OpenCV_LIBS} ncnn pthread m)`
        },
        {
          file: "scripts/build-only.sh",
          func: "Pure Offline Cross-Build Entry",
          startLine: 1,
          endLine: 6,
          anchorLine: 1,
          keyword: 'cmake -S "$root/firmware"',
          trackedOnGitHub: true,
          snippet: `#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cmake -S "$root/firmware" -B "$root/build/firmware"
cmake --build "$root/build/firmware" --parallel "\${BUILD_JOBS:-2}"
printf 'Built only: %s\nNo upload or execution was performed.\n' "$root/build/firmware/project"`
        }
      ],
      evidence: [
        "VM 构建日志（p1c-vm-build-20261208.log，本地归档）：26 个翻译单元零错误编译，输出 SHA256=aeb7f4ac4c38226621bda1a52c2cc7ed3af4d61240431c011ab8b68f19160d75。",
        "R6 完整回归日志（p1c-ring6-source/tests/*.log，本地归档）：WSL 9/9 套（含 TSan）+ OpenCV image/elements/replay（13 组实车录像 19,949 帧）+ 4,876 拍舵机/制动回放全通过。"
      ],
      qas: [
        {
          q: "为什么在 CMakeLists.txt 中显式强调不开 -ffast-math？",
          a: "我们在控制律多处使用 std::isfinite() 防止 NaN/Inf 扩散到电机或舵机输出；-ffast-math 默认启用 -ffinite-math-only，编译器可能直接优化掉 std::isfinite() 判断使保护失效。"
        },
        {
          q: "为什么测试日志大多数在 p1c-ring6-source/tests 或默认跑 original/car-source，而冠军版选用了 P1C？",
          a: "赛前窗口期里 P1C 已在 12 月 8 日跑完零丢线 650 档全圈实车回归与完整遥测/录像校验，而 R6（12 月 12 日）和 P1D 属于追求更激进上限的新分支，现场稳定压倒一切，我们按既定梯度策略最终使用最稳的 P1C 650 夺冠。"
        }
      ]
    }
  ],

  vscodeStops: [
    {
      order: 1,
      title: "非线性舵机 PD 与按帧滤波微分",
      file: "firmware/app/src/control.cpp",
      line: 480,
      endLine: 537,
      func: "Control_ServoByTurningCenter",
      keyword: "g_servo_frame_elapsed",
      trackedOnGitHub: true,
      showWhat: "非线性二次项 Kp2*e*|e|、center_seq 帧门控 D 项、0.75/0.25 滤波、断帧衰减与走廊加宽死区。",
      firstSentence: "“为了解决 52 FPS 视觉与 200 Hz 控制拍不同步导致的微分尖峰，我们只在快照帧号 center_seq 变化时才以累计真实帧间隔更新 D 项并做低通滤波。”"
    },
    {
      order: 2,
      title: "轮速前馈 + 四层抗饱和 PI",
      file: "firmware/app/src/control.cpp",
      line: 553,
      endLine: 652,
      func: "ComputeClosedWheelPwm",
      keyword: "kOverspeedFfFadeStart",
      trackedOnGitHub: true,
      showWhat: "u0 + kv*r + ka*dr/dt 前馈模型、超速 8~36 线性淡出前馈、大误差 >45 积分分离与条件抗饱和。",
      firstSentence: "“在 650 档高速下我们没有用源码里保留的增量式 PID，而是用前馈先给出基础占空比，再用抗饱和位置式 PI 消除电池压降与地面摩擦误差。”"
    },
    {
      order: 3,
      title: "弯道减速、远瞻解耦、差速与防打滑",
      file: "firmware/app/src/control.cpp",
      line: 654,
      endLine: 737,
      func: "Control_MotorBySpeed",
      keyword: "eff_corner_brake",
      trackedOnGitHub: true,
      showWhat: "走廊豁免近端弯减、远端 >26 px 仅收油不反刹的解耦、电子差速与直道轮差 >45 两级限幅。",
      firstSentence: "“这段把转向角度、远端前瞻、直线走廊豁免和电子差速串联起来，并且专门区分了‘远端前瞻只收油’与‘实打实大打角才允许弯刹’。”"
    },
    {
      order: 4,
      title: "冠军 P1C 650 档精确参数配置表",
      file: "firmware/app/src/control.cpp",
      line: 1241,
      endLine: 1286,
      func: "ApplyConfigCommandLocked (PRESET=650)",
      keyword: "g_mailbox.closed_max_pwm = 8500.0f",
      trackedOnGitHub: true,
      showWhat: "500~650 五档完整参数表与最终夺冠 650 档位（PWM 上限 8500、弯刹 2400、环刹 5000）。",
      firstSentence: "“这里是校赛冠军版 650 档的全部真实调参落地值，和启动日志打印的四舍五入摘要不同，精确控制逻辑直接读这组参数。”"
    },
    {
      order: 5,
      title: "小 S 弯 25 斜率可行域直线走廊",
      file: "firmware/app/src/image.cpp",
      line: 2939,
      endLine: 3109,
      func: "calcTurningCenter",
      keyword: "g_straight_corridor_hold",
      trackedOnGitHub: true,
      showWhat: "6~76 行车体余量内缩、[-0.48, +0.48] 25 组斜率交集求解、最小净空 >=2 px 与真急弯 1 帧退避。",
      firstSentence: "“面对 W2 日志证实的小 S 弯上游视觉摆动，我们没有盲目降 Kp，而是在 25 个斜率上对安全区间求交集，只对确认可安全直穿的路段接管直线中心。”"
    },
    {
      order: 6,
      title: "无锁三缓冲快照 LatestSnapshot<T>",
      file: "firmware/app/inc/latest_snapshot.h",
      line: 11,
      endLine: 40,
      func: "LatestSnapshot<T>::Publish / Read",
      keyword: "middle_.exchange(back_ | kDirty",
      trackedOnGitHub: true,
      showWhat: "仅 30 行实现 200 Hz 读端完全无锁、整包发布防数据撕裂的三缓冲结构。",
      firstSentence: "“这是视觉线程与 5 ms 控制线程之间的无锁边界，通过 middle_ 的 dirty bit 原子交换保证控制拍随时无阻塞拿到整包一致快照。”"
    },
    {
      order: 7,
      title: "5 ms 软实时定时线程与 SCHED_FIFO",
      file: "firmware/ZF/zf_driver/zf_driver_pit.cpp",
      line: 67,
      endLine: 117,
      func: "ConfigureRealtimeThread / timerLoop",
      keyword: "PR_SET_TIMERSLACK",
      trackedOnGitHub: true,
      showWhat: "SCHED_FIFO 60、mlockall、TIMER_ABSTIME 绝对休眠及超限跳拍不突发机制。",
      firstSentence: "“我们在标准 Linux 上用 TIMER_ABSTIME 和尽力而为 SCHED_FIFO/mlockall 压低控制节拍抖动，实测运行期 P99 周期为 5064 µs。”"
    },
    {
      order: 8,
      title: "200 Hz 主控制拍、主动制动与 TOCTOU 防护",
      file: "firmware/app/src/control.cpp",
      line: 826,
      endLine: 996,
      func: "Control_UpdateTick",
      keyword: "kBrakeStopSpeed",
      trackedOnGitHub: true,
      showWhat: "靶环/终点统一电制动、<=15 单拍立即释压与 3 拍确认、双侧 ±900 防甩尾、写 PWM 前后双校验。",
      firstSentence: "“这是每 5 ms 跑一次的控制核心，把环停与终点制动统一收口在这里，并且做了单拍低速释压防倒拖以及写 PWM 前后的并发双检查。”"
    },
    {
      order: 9,
      title: "200 Hz 无锁 SPSC 遥测环形队列",
      file: "firmware/app/inc/telemetry_ring.h",
      line: 65,
      endLine: 108,
      func: "TelemetryRing::Push / Pop",
      keyword: "kCapacity = 2048",
      trackedOnGitHub: true,
      showWhat: "160 B 定长结构体、64 B 缓存行隔离、200 Hz 零阻塞写盘与溢出计数。",
      firstSentence: "“为了拿到全圈 200 Hz 真值而不拖慢控制周期，我们把 160 字节遥测通过缓存行对齐的 SPSC 环形队列异步刷到文件。”"
    },
    {
      order: 10,
      title: "编码器滤波、停滞与失效隔离保护",
      file: "firmware/driver/src/encoder_driver.cpp",
      line: 68,
      endLine: 115,
      func: "SampleChannel / Encoder_UpdateDt",
      keyword: "ENCODER_STALL_TIMEOUT_TICKS",
      trackedOnGitHub: true,
      showWhat: "0.35/0.65 指数滤波、16 拍停滞归零但保持 valid=1、仅硬件异常才判失效停机。",
      firstSentence: "“编码器驱动把‘停车没脉冲的合法停滞’和‘传感器断线/读取错误’严格分开，避免发车前或刹停后误触发故障急停。”"
    },
    {
      order: 11,
      title: "NCNN 异步队列与元数据预推理缓存",
      file: "firmware/app/src/ncnn_task.cpp",
      line: 247,
      endLine: 280,
      func: "ExecuteJob / WorkerLoop",
      keyword: "StatFileKey",
      trackedOnGitHub: true,
      showWhat: "inotify 预推理队列与 (mtime, size) 缓存查表，使环停现场读取结果降至 0.1 ms。",
      firstSentence: "“推理线程以 SCHED_IDLE 低优先级运行且锁定单线程，发车前后台预推理并校验 mtime 和文件大小，环停时直接跳过重复计算。”"
    }
  ],

  routes: [
    {
      id: "60s",
      name: "60 秒快速介绍",
      goal: "30 秒建立成果与平台印象，30 秒用首页数据流讲清架构与个人定位。",
      steps: [
        { view: "overview", time: "0:00–0:30", focus: "成果与角色：A10 26.733 校赛第一 · P1C 650 固化版 · LS2K0300 运动控制/集成/排障担当" },
        { view: "overview", time: "0:30–1:00", focus: "点击首页数据流 SVG：摄像头 52 FPS → 25 斜率走廊 → 三缓冲快照 → 非线性 PD + FF+PI → 200Hz 闭环与制动" }
      ]
    },
    {
      id: "3m",
      name: "3 分钟核心作品展示",
      goal: "突出运动控制深度、实车日志破案能力与工程取舍意识。",
      steps: [
        { view: "overview", time: "0:00–0:30", focus: "首页总览：成果 26.733、三端 SHA256 与双循环数据流" },
        { view: "m1", time: "0:30–1:10", focus: "模块 1 + 演示 1A：非线性 PD 曲线与按 center_seq 帧门控微分" },
        { view: "m2", time: "1:10–1:55", focus: "模块 2 + 演示 2A/2C：前馈+抗饱和 PI 与电子差速算例" },
        { view: "m3", time: "1:55–2:35", focus: "模块 3 + 模块 4 演示：用 W2 52/54 行证明小 S 弯上游摆动，展示 25 斜率直线走廊交互" },
        { view: "m5", time: "2:35–3:00", focus: "模块 5/6 一句话收尾 + 赛前弃用实验线选用稳态 P1C 650 夺冠" }
      ]
    },
    {
      id: "8m",
      name: "5–8 分钟技术深入展示",
      goal: "逐项展开六大核心模块，联动 VS Code 打开 3~5 处关键源码，并坦诚交代边界与待补项。",
      steps: [
        { view: "overview", time: "0:00–0:45", focus: "总览 + 数据流 + 个人与 AI 分工诚实说明" },
        { view: "m1", time: "0:45–1:45", focus: "非线性 PD + 按帧 D + 一阶低通滤波交互演示（联动 VS Code #1）" },
        { view: "m2", time: "1:45–3:00", focus: "前馈+PI 抗积分饱和 + 差速减速计算器（联动 VS Code #2 #4）" },
        { view: "m3", time: "3:00–4:15", focus: "三段真实排障（PWM 50k/10k、580 饱和、W2 S弯）+ Dec 8 分层遥测表" },
        { view: "m4", time: "4:15–5:20", focus: "25 斜率直线走廊几何演示 + 远弯只收油不反刹（联动 VS Code #5）" },
        { view: "m5", time: "5:20–6:30", focus: "三缓冲 LatestSnapshot 步进演示 + 52FPS/200Hz 时间轴 + 软实时边界（联动 VS Code #6 #7）" },
        { view: "m6", time: "6:30–7:30", focus: "电制动单拍<=15释压防倒拖 + 编码器停滞/失效隔离（联动 VS Code #8 #10）" },
        { view: "routes", time: "7:30–8:00", focus: "总结版本冻结决策、缺失证据诚实清单与入队后改进方向" }
      ]
    }
  ],

  missingEvidence: [
    "12 月 13 日正式决赛（26.733）未归档板端 /tmp/aicar_telemetry.bin、aicar_frames.bin 与 MobaXterm 逐字终端记录。",
    "缺乏同车同电量仅开关“直线走廊”的单变量 A/B 圈速对照测试，因此不宣称走廊独立省下精确几秒。",
    "缺乏物理卷尺实测的前轴距环心厘米数、后轴距终点斑马线米数、真实车速/滑移率传感器读数与赛场下发图片原标签核验。",
    "仓库主分支在 12 月 14 日集中入库（仅 2 次提交），不能以 git log 提交者统计逐日代码贡献量。",
    "p1c-source 目录未单设 tests/ 子目录，当前成套离线回归日志（final-wsl/image/elements/replay/servo）分别对应 R6 或 P1D。"
  ],

  top10StudyTopics: [
    "1. 位置式与增量式 PID 的数学等价推导（系数 -2 由来与先老后新移位写法）",
    "2. 抗积分饱和（条件积分 clamping、反算回退、积分分离）与超速前馈淡出",
    "3. 一阶指数低通滤波 y[k]=(1-α)y[k-1]+αx[k] 的截止频率近似与相位滞后权衡",
    "4. 离散化视角下采样周期 dt 变化对积分和微分物理增益的影响及中心差分防尖峰",
    "5. 生产者-消费者无锁结构：SPSC 环形队列（acquire/release）与三缓冲 LatestSnapshot",
    "6. Linux 软实时基础：SCHED_FIFO 优先级、mlockall 锁页、TIMER_ABSTIME 与硬实时的本质边界",
    "7. C/C++ 编译链接模型（声明/定义、extern/static、.o/.a/.so、LTO 与 -ffast-math 陷阱）",
    "8. CMake 交叉编译原理（toolchain 变量、FIND_ROOT_PATH_MODE 隔离宿主机与目标机库、ELF readelf 检查）",
    "9. 经典图像二值化（全局 Otsu 最大类间方差 vs 积分图局部自适应阈值）与连通域搜线边界处理",
    "10. 有限状态机防抖与跨局隔离（generation 代号防跨局误触发、超时兜底与互斥优先级仲裁）"
  ]
};
