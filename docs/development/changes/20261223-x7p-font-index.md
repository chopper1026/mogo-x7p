# X7pro 外置字体索引与开书耗时

2026-12-23 +08:00，F-LAYOUT、F-PROGRESS。[机制](../ARCHITECTURE.md#开书与关书计时) · [验证](../validation/20261223-x7p-font-index.md)

- [字体引擎](../../../components/compute_reader_font/compute_reader_font.c)向主核提供已核验的表范围。[字体库](../../../src/ui/native/font_library.c)逐块保存外置正文字体的度量表和字框，沿用既有读取接口及字形解析。
- [首页和书架](../../../src/ui/apps/app_home.c)空闲时推进准备工作。切换字体、释放字体或清理缓存时丢弃索引。索引仅在内存中保留，不更改字体、书籍或阅读存档。
- [开书计时](../../../src/ui/native/tab_trace.c)与[解析器](../../../tools/tab_trace.py)增加可选字段 fontindex 和 fontreads，保留旧日志兼容性。
