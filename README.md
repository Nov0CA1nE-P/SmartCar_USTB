# SmartCar_USTB

用于控制与图像队友协作的官方智能车工程。首次共享基线为2026-10-20的官方实体按键版，保留此前已跑圈版本的图像、转向和电机方向修正。

**本仓库是独立整理副本。原调车目录、当前上位机、板卡程序与原仓库remote均未因本次整理而修改。** `firmware/`中的130个文件保持原始字节，算法、参数和构建配置均未改写。

## 目录

| 目录 | 内容 |
|---|---|
| `firmware/` | 原车端C++工程：app、driver、ZF、CMake配置与原附带文件 |
| `upper/` | 官方web.html、run.js、package.json及运行环境中现有的pnpm锁文件 |
| `scripts/build-only.sh` | 新增的纯编译入口，不上传、不运行车端程序 |
| `scripts/test-offline.sh` | 新增的离线测试入口，为原测试脚本传入整理后的路径 |
| `scripts/windows-original/` | 原Windows启动与隧道脚本，内容未修改，依赖原机器环境 |
| `tests/` | 原图像/控制、实体按键测试源码和测试脚本 |
| `docs/` | 图像协作说明、环境要求、基线清单与验证记录 |

首次clone后先看[图像协作指南](docs/collaboration.md)，再看[环境与构建](docs/environment.md)。

## 图像队友从哪里开始

1. `firmware/app/src/image.cpp`：阈值处理、边线搜索、中线、转向中心和叠加图。
2. `firmware/app/inc/image.h`：数组、尺寸、点坐标含义和对外接口。
3. `firmware/app/src/main.cpp`：读取图像、把转向中心交给控制器、发送叠加图。
4. `firmware/app/src/control.cpp`：把图像偏差转换为舵机指令，并控制电机。

首次导入的文件完整性可在安装Node.js的电脑上验证：

```sh
node scripts/verify-baseline.cjs
```

在配置好官方编译依赖的Linux环境中，从仓库根目录执行：

```sh
bash scripts/test-offline.sh
bash scripts/build-only.sh
```

编译输出在`build/firmware/project`。这两个入口不会上传到板卡，也不会启动摄像头或电机。

**不要把`firmware/build.sh`当作纯编译命令。** 它是原样保留的旧脚本，包含清理构建目录和自动覆盖板卡`/home/root/project`的步骤。

## 官方Web

已有运行环境的锁文件保存在`upper/pnpm-lock.yaml`。在单独电脑或未占用端口的开发环境中安装依赖后启动：

```sh
cd upper
pnpm install --frozen-lockfile
pnpm start
```

页面端口8080，浏览器WebSocket端口3001，车端连接端口3000。直接本机启动时访问`http://127.0.0.1:8080/`。已有Windows+虚拟机方案通过隧道把网页映射到8768；详见环境说明。仅clone仓库不会自动部署、配置SSH或连接摄像头。

## 当前基线行为

- 启动后舵机跟随图像，电机初始STOP。
- 网页START立即发车；KEY_BEGIN按一次约2秒后发车。
- 网页STOP停止电机并取消已有按键倒计时。KEY_BEGIN不是停车键。
- 舵机P2/I0/D0，限位/中值1440/1600/1760；正基础PWM采用左负、右正映射。
- 程序启动基础PWM仍是样例2000，运行时参数不会自动保存为下次默认值。

用户曾确认按键改动前的motor版可以跑圈；按键版完成了电机断电状态下的按键、网页启停与输出回读验证。两者不能混同为按键版已重新完成全部落地验收。版本、已知限制和本次独立验证见[基线说明](docs/baseline.md)。

本仓库不包含solo-car、control-bringup、旧备份、虚拟机镜像、录像、原始调车日志或已部署可执行文件。官方及第三方库保持原文件和版权头；来源说明见[第三方来源](docs/third-party.md)。
