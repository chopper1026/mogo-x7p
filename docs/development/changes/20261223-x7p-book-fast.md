# X7pro 最近阅读预热与关书保存顺序

2026-12-23 +08:00，F-PROGRESS、F-DISPLAY、F-LAYOUT。[机制](../ARCHITECTURE.md#开书与关书计时) · [验证](../validation/20261223-x7p-book-fast.md)

- [首页和阅读控制器](../../../src/ui/apps/app_home.c)在松手时执行阅读卡片操作。首页空闲时准备最近一本 EPUB 的目录、字形度量和图片。主动退出只保留一个可丢弃的目录和图片缓存。开书重新读取持久书位并校验文件。
- [ZIP](../../../src/mogo/reader_engine/re_zip_archive.c)和 [EPUB](../../../src/mogo/book/book_epub.c)为空闲读取增加取消检查。[阅读引擎](../../../src/mogo/app/reader_engine_view.c)用临时排版定位待准备的插图。[图片解码](../../../src/mogo/cover/thumbnail.c)支持可中断的非透明有损 WebP 预读。
- 退出时先保存书位、书签和摘录，目标画面同步提交返回后再写阅读天数和日志。沿用失败重试和翻页波形。未修改存档格式、书籍或字体文件。
