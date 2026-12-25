# X7pro 四页设置

2026-12-22 +08:00，0.1.1-alpha.9，macOS arm64 与 sf32lb57-epd-gyd7n6_hcpu。关联 [F-SETTINGS、F-TIME 和阅读背景](../FEATURES.md)及[本次变更](../changes/20261222-x7p-settings.md)。

## 主机原生预览

以下为固件的 Mogo SC 和 GRAY4 画布输出。时钟、网络、电池和设置值由主机测试提供。每个单屏为 684 × 1216，外侧灰边用于分隔画面。中文使用标准字号，英文用 120% 验证较长标签。可在运行 python3 tests/mogo/native.py 时把 MOGO_SETTINGS_PREVIEW 设为已有临时目录，获得各屏 PGM。

![连接、显示、个性、系统](../assets/20261222-x7p-settings/zh.png)

![书架样式和快捷栏管理](../assets/20261222-x7p-settings/details.png)

[英文四页](../assets/20261222-x7p-settings/en.png)

## 回归和构建

- python3 tests/run.py 通过。含 UBSan、原生字形、控制器与两套刷新模拟 53/53 和 30/30。
- [设置用例](../../../tests/mogo/settings_cases.c)运行实际设置绘制和控制器。逐行检查首末像素、卡片外侧、分段栏、不同活动位置下的圆点中心、底栏边界及首尾横滑。检查切页损伤范围、独立书架开关、快捷栏排序热区、头像中心裁剪与恢复、时间控制、开关保存失败和阅读选项。RTC、无线、存储及页面切换使用主机替身。
- [首页用例](../../../tests/mogo/nav_cases.h)检查从设置进入组件和菜单编辑后退出、首页强刷不随普通重绘重复、阅读背景与输入保存失败时不覆盖旧值、重建页面后的读回。
- 使用 tools/build_x7p.sh 的离线 SCons 流程，单独命名输出以保留原工程包。python3 tools/check_x7p.py 通过，含 95 份原厂输入、资源比对、双核无 LVGL 和七个镜像范围。核对 SDK 重排前后 19 份证书内容一致并恢复原顺序。
- 本机包 `outputs/x7p-settings-0.1.1-alpha.9-engineering.zip`，SHA-256 为 `1b909eafa8b343b056d12da38a591f1be3adce5ac0f494ec9821c8b52a13862d`。ZIP 完整性通过。与[响应优化版](20261222-x7p-response.md)离线包逐项比较，仅 ER_IROM1.bin 和 inventory.json 变化。主程序增加 26288 字节，现为 3326204 / 6291456 字节。

## 边界和待验

- 原版设备专属项按现有服务替换。没有新增 4G、触摸震动、蓝牙翻页器配对、锁屏 PIN、充电档位或电量校准。设置备份仍排除。系统字体使用 Mogo SC 的五档缩放。Wi-Fi、前光、传输等继续调用现有子页。
- 未刷写设备。待实测屏幕残影、快速连续切页、编辑后休眠再唤醒、TF 换卡、时区与 RTC、联网校时及无线状态。未做 E4P 与 X7pro 实屏逐像素比对。
