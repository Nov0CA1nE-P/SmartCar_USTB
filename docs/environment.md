# 环境、构建与原启动入口

## 车端编译环境

本次目录整理未改CMakeLists.txt和cross.cmake。当前配置继续依赖以下原环境：

| 依赖 | 当前配置 |
|---|---|
| C++标准 | C++17 |
| 交叉编译器 | `/opt/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.3-1/bin/loongarch64-linux-gnu-g++` |
| 车端OpenCV CMake包 | `/opt/opencv_loongxin/lib/cmake/opencv4` |
| Boost头文件 | `/home/smartcar/boost` |
| ncnn头文件和库 | `firmware/ZF/zf_components/lqncnn/ncnn_install/`，随基线保留 |
| 离线测试 | 本机Linux g++、pkg-config、OpenCV开发包及ASan/UBSan运行库 |

已验证环境是原Ubuntu虚拟机，离线测试的宿主OpenCV版本为4.2.0。交叉编译SDK与宿主OpenCV用途不同。仓库不包含整个工具链、Boost目录或外部OpenCV SDK；队友需要准备这些依赖，不能只凭clone成功判断已经具备编译环境。

从仓库根目录运行：

```sh
bash scripts/test-offline.sh
bash scripts/build-only.sh
```

输出均在build目录中，不清理已有外部构建目录、不上传板卡、不运行整车可执行文件。默认编译并行数2，可用BUILD_JOBS调整。跨机器改工具链路径应作为单独、可评审的配置改动，不修改正在调车的旧目录。

## 官方Web

upper目录中的3个官方文件与原运行环境哈希一致；pnpm-lock.yaml也直接取自原虚拟机。原环境使用Node.js v22.20.0；依赖版本以锁文件为准，未在此次整理中升级。

从upper目录安装依赖并启动，以确保运行生成的image和data目录留在upper内。若复用现有虚拟机，请勿额外启动第二个服务占用3000、3001、8080端口。纯源码语法检查使用`node --check upper/run.js`即可，不需要启动服务。

## 原Windows入口

scripts/windows-original保存5个原样脚本。它们是当前机器的参考入口，尚未改写为任意电脑通用的安装器：

- SSH别名为aicar-vm，连接信息来自使用者自己的SSH配置；仓库不携带密钥或凭据。
- Windows电脑Wi-Fi地址为192.168.3.93；板卡为192.168.3.82。该电脑地址也写在firmware/driver/inc/board_config.h。
- VM上位机目录为`/home/smartcar/codex-build/official-upper`，Node路径为`/home/smartcar/.nvm/versions/node/v22.20.0/bin/node`。
- Windows端口8768转发VM网页8080；浏览器3001与车端3000也经SSH隧道转发。
- start.cmd会先连接上位机，再调用connect-car.ps1启动或复用板卡保存的按键版；它不会主动发送START。
- connect-car.ps1要求板卡上已有`/home/root/project-official-button-20261020`及匹配的SHA256。本仓库没有上传或安装该可执行文件的步骤。
- stop.cmd只关SSH隧道，不是电机停车命令。

换电脑先核对IP、SSH别名、VM目录、依赖及板卡保存版本，不直接运行这套脚本试图自动修复环境。对这些启动脚本的改动必须兼容start.cmd实际使用的Windows PowerShell 5.1。

原AICar目录及其日常入口继续保持原位；仅建立共享仓库不切换现场调车路径。
