# X7pro 手势操作验证

2026-12-24 +08:00，macOS arm64，0.1.1-alpha.9，F-GESTURES、F-SETTINGS。[变更](../changes/20261224-x7p-gestures.md) · [功能表](../FEATURES.md) · [架构](../ARCHITECTURE.md#手势操作)

以下为初版记录。当前刷新方式和对应测试见[边缘返回连续快刷](20261225-x7p-gesture-a2.md)。

## 主机回归与预览

执行 `python3 tests/run.py` 全部通过（含两组 CTest 的 53 项与 30 项，UBSan 零错误），并抽检中英文设置「个性」分页与「手势操作」子页（标准/宽档）GRAY4 预览图。

- [设置与持久化回归](../../../tests/mogo/settings_cases.c)：验证默认值（开启、标准 36 px）、总开关关闭后屏蔽宽度点按、重启重载、窄/标准/宽（24/36/52 px）切换、写入失败回滚与错误提示，以及 `settings_detail_back()` 返回逻辑。
- [边缘视觉回执回归](../../../tests/mogo/panel_cases.c)：验证左右边缘与顶/底裁边下的两帧 `EPD_DRAW_MODE_FAST` 脉冲加一帧 `EPD_DRAW_MODE_PARTIAL` 底图还原、像素逐字节复原，以及脉冲失败时跳过还原并标记全刷。
- [全局路由钩子回归](../../../tests/mogo/reader_controls.c)：验证首页、书架、文件主页、文件管理、阅读滑杆捕获、阅读弹层/正文退层及禁触拦截的 `home_gesture_capture`、`home_horizontal_zone` 与 `home_edge_back`。

## 固件编译与校验

执行 `bash tools/build_x7p.sh` 与 `tools/check_x7p.py` 全部通过：

- `outputs/mogo-x7p-0.1.1-alpha.9-engineering.zip` SHA-256：`8dd2b64e422979df4c83206cfc02ff69d67f8bac46a0ff1cb947f9da49aa4dc2`
- `main:1`：3,828,620 / 6,291,456 B（余 2,462,836 B），确认链接 `settings_gestures`、`settings_gesture_edge_px`、`pref_gestures_draw`、`edge_feedback_show`、`home_edge_back`、`home_horizontal_zone`、`home_gesture_capture` 及更新后的 `mogo_settings_icons`。

## 未验证项

尚未刷写到 X7pro 实机；实屏两帧边缘浅弧观感、连续滑动手感与真实 FT5446 触控边缘防误触仍待实机验收。
