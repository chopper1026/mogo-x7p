# 20261223-x7p-turn-steady

2026-12-23 +08:00，F-EPUB、F-LAYOUT、F-DISPLAY。[上一轮](../validation/20261223-x7p-turn-fast.md) · [设计](../ARCHITECTURE.md#阅读翻页优化) · [本轮验证](../validation/20261223-x7p-turn-steady.md)

- EPUB 排版只探测最多 4 KiB 的图片头。图片完整提取后校验 CRC，解码直接使用该缓冲。按书内规范路径和目标尺寸复用已缩放的插图。重新开书时清空图片缓存。
- 阅读排版复用字形度量。缩短空闲预绘之间的等待，保留最近两张通过预绘呈现的正文及选字映射。前台补画在私有画布完成，检查实时页眉边界后再复制。
- [计时工具](../../../tools/tab_trace.py)增加最近页命中标记。[控制器](../../../tests/mogo/reader_engine_cases.h)、[原生字体](../../../tests/mogo/native.c)及[计时解析](../../../tests/tab_trace.py)补充回归。未改波形、显示驱动、整章分页策略或进度格式。
- 保持本地工程包、原始串口记录和用户原书的忽略边界。GitNexus 停用，未提交或发布。
