# X7pro 关书后台保存与章首图分步预热

2026-12-23 +08:00，F-JOURNAL、F-PROGRESS、F-LAYOUT。[机制](../ARCHITECTURE.md#开书与关书计时) · [验证](../validation/20261223-x7p-book-overlap.md)

- [阅读控制器](../../../src/ui/apps/app_home.c)在关书返回帧后派发月度统计保存。书位、书签、摘录和阅读天数仍同步保存。保留原有卡会话和写入校验，在可能改变模型或释放资源前回收工作结果。下一次开书若紧接写入，仍可能等待。
- [工程计时](../../../src/ui/native/tab_trace.c)用 JWRITE 单独记录后台耗时、UI 等待和保存结果。CLOSE 的 post 反映界面同步收尾。
- [邻章预热](../../../src/mogo/app/reader_engine_view.c)提前到靠近边界的八页内，借用现有空闲时间和送屏时间分步处理已读入的 PNG。[解码器](../../../src/mogo/cover/thumbnail.c)在行边界保存进度。最近阅读恢复在无图的章中页时，也可预读同章首页的图片。
- 沿用原有书籍、统计文件格式和波形。工程诊断默认关闭。
