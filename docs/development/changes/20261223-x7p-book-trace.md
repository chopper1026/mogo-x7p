# X7pro 开书与关书计时

2026-12-23 +08:00，F-PROGRESS、F-DISPLAY、F-LAYOUT。[架构与字段](../ARCHITECTURE.md#开书与关书计时) · [验证](../validation/20261223-x7p-book-trace.md)

- [控制器](../../../src/ui/apps/app_home.c)区分开书准备、首屏、显示后的同步保存及离开阅读后的目标页面重扫。沿用现有进度提交顺序、翻页预绘与波形。
- [阶段计时](../../../src/mogo/book_trace.h)覆盖阅读状态、EPUB 书脊与目录、章节提取、首屏排版和保存。[输出](../../../src/ui/native/tab_trace.c)仅在工程配置启用，在计时结束后打印。
- [日志解析](../../../tools/tab_trace.py)增加 OPEN 和 CLOSE。[回归](../../../tests/tab_trace.py)覆盖回绕、显示后保存、重试、截断和失败。无书名、路径和正文入库。GitNexus 停用，未提交或发布。
