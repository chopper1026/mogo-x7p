# X7pro 老黄历和万年历验证

2026-12-22，0.1.0-alpha.19。覆盖 F-CALENDAR、F-LOCK-PICKER、F-SHUTDOWN-ART。当前电脑没有识别开发板串口，未烧录，未写入实体卡。上一次实板证据见 [alpha.5](20261221-x7p-native.md)。

## 日期与像素

- 执行 `python3 tests/mogo/calendar_model.py --e4p ../mogo-e4p`。由 E4P 固定的 lunar-javascript 1.7.7 生成临时参考数据，并检查原仓库的生成表。对照 X7P 编译的 C 模型，2000 至 2099 年共 36525 天的农历、月日干支、宜忌及民俗字段通过。另以公历检查星期、首日和年干支，检查 2400 个节气当天的短标签和序号，拒收非法日期。标准回归使用固定摘要，无需 Node 或原仓库。
- [渲染测试](../../../tests/mogo/native.c)使用 Mogo SC 字体和 GRAY4 画布，核对 2026 年 12 月 22 日冬至高亮、2025 年 7 月 25 日农历闰六月、2026 年 8 月 31 日六行月历末行、未校时、关机提示两侧节气像素保留、双语和两种预览。已检查八幅主机图。英文界面按原版保留农历和部分民俗词条的中文。
- [控制器测试](../../../tests/mogo/reader_controls.c)模拟时间、电量和显示确认，覆盖待机与关机独立设置、重启读取、同日不重复全刷、跨年及手动改年请求重绘、顶部充电区域局刷和拔线后逐屏 CRC 恢复、关机不叠加电量。
- macOS arm64 的 `python3 tests/run.py`、UBSan、Guard Malloc 专项、MallocScribble 和 MallocGuardEdges 控制器回归通过。刷新模拟分别通过 53/53、30/30。模拟器依赖与交叉编译的固件链接分开检查。

## 工程

- `bash tools/build_x7p.sh` 和 `python3 tools/check_x7p.py` 通过。核对 SDK、95 个原厂文件、七段地址、双核无 LVGL、日历入口和 10310 B 数字黑段。19 份证书集合核对后恢复 SDK 原顺序，八个 E4P 工作区差异摘要不变。链接仍有 RWX 加载段警告。
- 对照 alpha.18，仅 ER_IROM1.bin 增加 82744 B，inventory.json 同步更新。主程序使用 3139548 / 6291456 B，余 3151908 B。固定资源余 418600 B，ACPU 余 144348 B。
- `python3 tools/package_dfu.py --all` 和 `python3 tests/dfu_host/verify_image.py` 完成未签名开发包与 C 加载器四镜像逐字节验证。工程包 SHA-256 为 `758f10b06d25cd2c5c9ace32bbac1dcaa6c0559004ea8714ca290c3f66b40027`，开发包为 `f67637f041542fdc925447c13189af11f0336684593d914d19e2a74ee8be7b73`。

## 限制

原厂深睡暂停 UI，未增加午夜唤醒。仍需实测跨日校时、局刷残影、栈与内存峰值、关机提示、真实按键触摸及长期功耗。老黄历关机提示为保留两侧节气使用较短文案。旧卡偏好和所有民俗词条字形仍须对照。
