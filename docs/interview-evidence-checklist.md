# 面试前证据清单

## 已在 Windows 工程中找到

- `夺冠录像.mp4`，位于 `E:\VibeCoding\projects\AICar\夺冠录像.mp4`。文件约 64 MB，未复制到公开仓库。
- P1C 650 全圈遥测 `docs/logs/p1c-650-full-20261208/aicar_telemetry.bin`。
- P1C 650 全圈 ROI 录像 `docs/logs/p1c-650-full-20261208/aicar_frames.bin`。
- 关键视觉帧和序列图位于该归档的 `vision_frames/`。
- 小 S 弯和障碍相关 PGM 帧位于 `p1c-ring4-track-20261212` 与 `p1c-ring5-track-20261212`。

## 已复算的派生结果

- 75,038 条 AICRTEL1 v1 记录。
- 4,565 条 `TEL_DRIVE` 记录。
- 遥测队列丢包 0。
- 驱动期 `period_us` 中位数 4,999 µs，p95 5,033 µs，p99 5,062 µs。
- 驱动期 `exec_us` 平均 57.731 µs，p95 112 µs，最大 225 µs。

这些数字来自 `tests/analyze_interview_telemetry.py`，并写入 `presentation/data/evidence.json`。它们不是圈速检测，也不把编码器单位换算成 SI 速度。

## 面试前由本人确认

- 从夺冠视频中选择一段 20–40 秒的无敏感画面，现场用展示页文件选择器加载。
- 选择一张真实 ROI 帧，确认是否能清楚说明小 S 弯。若无法确认算法历史输出，口述时继续标为教学演示。
- 若 Mac 本地没有视频，把视频放在 Mac 本地目录，不提交公开仓库。
- 现场核对前轴距靶环中心、后轴距终点线、真实标签和碰撞/出界情况。日志本身不能证明这些裁判口径。
