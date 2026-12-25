# X7pro 设置页局部刷新与跨刷新横滑

2026-12-22 CST，0.1.1-alpha.9。关联 F-NAV、F-DISPLAY、F-TOUCH-REPLAY。

- [提交层](../../../src/ui/native/panel.c)让设置页内符合条件的局部更新直接使用列式画布。[产品驱动](../../../src/boards/epd_e0470a03_57x/reference57/epd_e0470a03.c)传入实际矩形给[灰阶合并](../../../src/mogo/display/gray_columns.h)。更新产品驱动摘要，保留原厂基线、波形和分区。
- [设置绘制](../../../src/mogo/app/settings_view.c)在测量字宽时让[字体层](../../../src/ui/native/font.c)缓存字形，减少边界计算和绘制重复读取。
- [输入队列](../../../src/ui/native/input.c)保留跨设置页刷新的横滑候选，在抬起后通过[页签切换](../../../src/ui/native/pages.c)验证。旧触点不能点击新页面的功能行。诊断包保留横滑、点选和底栏分段计时。
- [架构](../ARCHITECTURE.md#设置页横滑) · [功能](../FEATURES.md) · [验证记录](../validation/20261222-x7p-settings-fast.md) · [索引](../INDEX.md)。GitNexus 按配置停用，未提交、未发布。
