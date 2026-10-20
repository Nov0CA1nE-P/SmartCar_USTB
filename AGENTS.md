# SmartCar_USTB 协作约定

本仓库是2026-10-20官方实车按键版的独立共享副本。首次导入只整理目录，firmware全部130个文件、官方Web、原Windows入口和测试文件均按字节复制；清单见docs/baseline-manifest.json。

- 开始前阅读README.md、docs/collaboration.md、docs/environment.md并检查git状态。
- 当前开发入口为firmware/app/src/image.cpp；结合image.h、main.cpp及control.cpp理解接口。不要因整理目录或改图像而顺手修改电机方向、舵机参数、按键逻辑或通信协议。
- 新改动在独立功能分支上进行。需要创建功能分支时使用codex/前缀，除非用户另有命名要求。保留他人未提交改动，不执行reset --hard或强制推送。
- 用户要求共享或推送代码，不等于要求部署到板卡。离线验证使用scripts/build-only.sh与scripts/test-offline.sh；这些入口不连接板卡、不运行编译出的整车程序。
- firmware/build.sh是未改动的官方历史脚本，会清理构建目录并自动上传覆盖/home/root/project。为保持基线完整而保留，不用它做日常编译。
- scripts/windows-original中的脚本是原工作环境入口，可能启动车端进程。不得为了语法检查而执行它们；换电脑先核对docs/environment.md。
- 当前已验证参数：舵机P2/I0/D0、1440/1600/1760；正基础PWM映射为Motor_SetPwm(-pwmL,pwmR)；电机周期50000、中值25000。程序重启基础PWM2000不是已整定速度。
- KEY_BEGIN低电平有效，按一次约2秒发车；网页STOP取消既有倒计时。驱动read可能返回0但已向缓冲区写入有效字节，不能简单改成read必须返回1；不能把读失败当作按下。
- 不混用旧testall：其周期10000/中值5000与本程序不同。不要抢占摄像头、终止未知进程、覆盖/home/root/project或自动启动电机。
- docs/baseline-manifest.json是首次导入快照，不随日常改动重写。node scripts/verify-baseline.cjs用于确认原始版本；后续算法修改导致差异时应说明差异，不篡改快照来使检查通过。
- 不提交凭据、图片录像、运行日志、构建目录或旧方案备份。保留第三方来源和原文件版权头，不擅自替整个工程新增覆盖第三方内容的许可证。
- 功能改动完成后更新对应说明，报告实际执行的离线检查；不得把编译通过说成实车验收通过。
