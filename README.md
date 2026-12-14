# SmartCar_USTB · P1C 冠军版

本分支的 [firmware](firmware/) 对应 2026-12-08 的 P1C 车端工程。比赛程序 `project-official-p1c-20261208` 的归档 SHA256 为 `aeb7f4ac4c38226621bda1a52c2cc7ed3af4d61240431c011ab8b68f19160d75`。仓库保留源码和离线测试，比赛可执行文件、模型权重和录像另存。

建议从 [主循环](firmware/app/src/main.cpp) 开始，依次阅读 [视觉搜线](firmware/app/src/image.cpp)、[方向与速度闭环](firmware/app/src/control.cpp)、[靶环停车](firmware/app/src/ring_tracker.cpp) 和 [终点判定](firmware/app/src/zebra_finish.cpp)。上位机及 Windows 脚本沿用共享仓库原有版本。

## 目录

| 目录 | 内容 |
|---|---|
| `firmware/` | P1C 车端 C++ 工程，含 app、driver、ZF 与 CMake 配置 |
| `upper/` | 官方web.html、run.js、package.json及运行环境中现有的pnpm锁文件 |
| `scripts/build-only.sh` | 新增的纯编译入口，不上传、不运行车端程序 |
| `scripts/test-offline.sh` | 新增的离线测试入口，为原测试脚本传入整理后的路径 |
| `scripts/windows-original/` | 原Windows启动与隧道脚本，内容未修改，依赖原机器环境 |
| `tests/` | P1C 离线测试、5 ms 遥测解码与 ROI 录像检查 |
| `docs/` | 图像协作说明、环境要求、基线清单与验证记录 |

首次clone后先看[图像协作指南](docs/collaboration.md)，再看[环境与构建](docs/environment.md)。

## 图像队友从哪里开始

1. `firmware/app/src/image.cpp`：阈值处理、边线搜索、中线、转向中心和叠加图。
2. `firmware/app/inc/image.h`：数组、尺寸、点坐标含义和对外接口。
3. `firmware/app/src/main.cpp`：读取图像，通过 `Control_PublishVisionSnapshot` 发布视觉结果，协调靶环与终点状态。
4. `firmware/app/src/control.cpp`：把图像偏差转换为舵机指令，并控制电机。

## 离线检查

在 WSL 中运行 9 套无需 OpenCV 的测试。首次导入的 `scripts/verify-baseline.cjs` 只适用于历史提交 `2475c54`。

```sh
bash tests/run-all-wsl-tests.sh
```

在配置好原生 OpenCV 和交叉编译工具链的 Linux 环境中，从仓库根目录执行

```sh
bash scripts/test-offline.sh
bash tests/run-vision-elements-tests.sh
bash scripts/build-only.sh
```

编译输出在`build/firmware/project`。以上入口不会上传到板卡，也不会启动摄像头或电机。

**不要把`firmware/build.sh`当作纯编译命令。** 它是原样保留的旧脚本，包含清理构建目录和自动覆盖板卡`/home/root/project`的步骤。

## 官方Web

已有运行环境的锁文件保存在`upper/pnpm-lock.yaml`。在单独电脑或未占用端口的开发环境中安装依赖后启动：

```sh
cd upper
pnpm install --frozen-lockfile
pnpm start
```

页面端口8080，浏览器WebSocket端口3001，车端连接端口3000。直接本机启动时访问`http://127.0.0.1:8080/`。已有Windows+虚拟机方案通过隧道把网页映射到8768；详见环境说明。仅clone仓库不会自动部署、配置SSH或连接摄像头。

## P1C 控制与选档

- 启动后舵机跟随图像，电机初始STOP。
- 网页START立即发车；KEY_BEGIN按一次约2秒后发车。
- 网页STOP停止电机并取消已有按键倒计时。KEY_BEGIN不是停车键。
- 方向采用非线性 PD，舵机限位与中值为 1440/1600/1760。左右轮分别使用前馈与 PI 闭环，电机输出采用左负、右正映射。
- `--preset` 支持 500、550、580、610 和 650。直接运行程序时默认 550，外部比赛脚本可另行传入档位。

2026-10-20 原始按键版的说明和验证记录见[首次导入基线](docs/baseline.md)。P1C 的同步范围见[开发记录](docs/dev-log.md)。

本仓库不包含solo-car、control-bringup、旧备份、虚拟机镜像、录像、原始调车日志或已部署可执行文件。官方及第三方库保持原文件和版权头；来源说明见[第三方来源](docs/third-party.md)。
