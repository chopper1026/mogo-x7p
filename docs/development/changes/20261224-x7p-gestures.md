# X7pro 手势操作与边缘返回回执

2026-12-24 +08:00，0.1.1-alpha.9，F-GESTURES、F-SETTINGS。[验证记录](../validation/20261224-x7p-gestures.md) · [功能表](../FEATURES.md) · [架构](../ARCHITECTURE.md#手势操作)

对照 E4P 的 `app_input.c`、`app_edge_feedback.c`、`settings.c` 与 `app_device_settings.c`，将全局手势操作移植到 X7pro 原生 GRAY4 界面。

- [设置存储与界面](../../../src/ui/native/settings_screen.c)新增 `/flash/mogo/gestures.bin` 持久化与 `PREF_GESTURES` 子页，[设置绘制](../../../src/mogo/app/settings_view.c)在「个性 → 交互与布局」新增「手势操作」入口（图标 `maximize_2`），子页含总开关、窄/标准/宽（24/36/52 px）三档宽度、按屏宽比例绘制的两侧热区示意及手势说明。
- 初版边缘返回回执（后由[目标页刷新](20261224-x7p-gesture-swipe.md)替代）与[面板提交](../../../src/ui/native/panel.c)实现两帧快速局刷（29 px → 42 px 白底黑线浅弧及内指折角）与原底图局部还原，失败时回退整屏全刷。
- [全局触摸路由](../../../src/ui/native/pages.c)、[主页与阅读钩子](../../../src/ui/apps/app_home.c)、[书架判定](../../../src/mogo/app/shelf.c)与[传输返回](../../../src/ui/native/transfer_screen.c)接入按下起点归属判定、滑杆与选区手柄优先捕获、边缘延迟按下与点按/长按/纵拖重放、逐层 `edge_back`、四主页空白区循环横滑及壁纸总览内部切签。

本机配置独立保存在内部卷，不改动板级文件或 TF 卡数据格式。已完成主机回归、预览检查与固件打包校验，未刷入真机。
