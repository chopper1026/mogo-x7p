# 20261222-x7p-typography

- 创建时间为 2026-12-22T01:05:00+08:00。工程版 0.1.0-alpha.16，涉及 P6、P7 的 F-READER-LINES、F-READER-PRESETS、F-READER-TOOLS。
- 采用 E4P 的 book_reading_line 五档参数、reader_typography_ui 阅读线区域、ui_reader_presets 五槽布局和 MGP1 存储顺序。接入现有 X7P 横排、字格映射、选区、键盘、卡会话及替换接口。板级驱动和分区不变。
- 统一写入活动排版记录，保留旧版最近阅读与九格控制的读取。TF 卡私有副本支持保存、改名、覆盖与删除。旧卡预设仅在确认后应用兼容字段，不改原件。
- 同步 [架构](../ARCHITECTURE.md#阅读线与排版预设)、[功能矩阵](../FEATURES.md)、[阶段计划](../plans/x7p.md)和 README。实测与限制见[验证记录](../validation/20261222-x7p-typography.md)。
- 正式保留合成兼容样本、触摸回归和像素检查，生成样本的临时程序与预览入口不进入固件。使用临时索引复核。本版仍需实板、真实旧卡、原版字体和高级排版对照。
