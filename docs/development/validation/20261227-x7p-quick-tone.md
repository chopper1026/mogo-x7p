# X7pro 快捷栏三档色温验证

2026-12-27 +08:00 · [变更](../changes/20261227-x7p-quick-tone.md) · [实现边界](../ARCHITECTURE.md#快捷栏与截屏)

![原生 GRAY4 主机预览，上排为中文冷光、混合、暖光完整快捷栏，下排为英文三档色温条](../assets/20261227-x7p-quick-tone/tone.png)

## 主机已验证

- 原生 C 渲染预览直接链接 [quick.c](../../../src/ui/native/quick.c)、[ui_text.c](../../../src/mogo/app/ui_text.c) 与 `font/MogoSC-Medium.ttf`，核对中英文三档（冷光 / 混合 / 暖光，`Cool / Mixed / Warm`）的灰槽、白块黑边、雪花/半圆/太阳图标与文字垂直居中。
- `python3 tests/run.py` 全量通过（含 UBSan 及两套刷新驱动 30/30）。
  - [前光回归](../../../tests/mogo/frontlight_cases.c)核对三等分边界（`243/244`、`439/440`）的实时色温预览、拖动期间不触发 A2 连续滑条传输、取消回滚、提交保存及保存拒绝回退。
  - [快捷栏回归](../../../tests/mogo/screenshot_cases.h)核对三等分命中边界、`quick_preview_slider(Q_TEMPERATURE)` 拒绝、单次 `604 × 80` 局部刷新以及中英文三态的 GRAY4 灰阶像素（选中项 `15`、未选项 `12`）。
- `./tools/build_x7p.sh` 通过源码扫描、SConscript 构建、七段镜像和符号检查，生成 `outputs/mogo-x7p-0.1.1-beta.4-engineering.zip`（SHA-256 `fc7f0d332494a8877ec56c0968818eba3b52130780779ffa5473eddd6a1ba60f`），构建后已恢复 SDK 证书文件原始顺序。
- 本次任务未在仓库内引入临时日志、断点或调试入口。

## 设备待验

尚未刷入 X7pro 实板。待实机核对三档点击手感、横划预览与松手单次 GRAY4 局刷残影、不同系统字号缩放下的图标与文字观感以及中英文切换表现。
