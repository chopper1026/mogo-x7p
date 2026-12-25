# X7pro 设置页横滑绘制与计时

2026-12-22 CST，0.1.1-alpha.9，关联 F-NAV、F-DISPLAY。

- [设置页正文](../../../src/mogo/app/settings_view.c)在已提交的竖屏设置页之间切换时按列清空共同绘制范围。保留抬起判断、触摸截止规则、局部打包和方向波纹。
- [切页计时](../../../src/ui/native/tab_trace.c)区分设置页横滑、页签点按及主页底栏。新增[解码选项](../../../tools/tab_trace.py)、[计时回归](../../../tests/tab_trace.py)和[中英文画面比对](../../../tests/mogo/settings_cases.c)。
- [架构](../ARCHITECTURE.md#设置页横滑) · [功能](../FEATURES.md) · [验证记录](../validation/20261222-x7p-settings-swipe.md) · [索引](../INDEX.md)。原始串口记录仅保留在忽略目录内。GitNexus 按配置停用，未提交或发布。
