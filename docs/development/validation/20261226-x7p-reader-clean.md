# X7pro 移除临时诊断后的验证

2026-12-26 · [变更记录](../changes/20261226-x7p-reader-clean.md) · [功能状态](../FEATURES.md)

## 验证范围

基于 6681d77 单独应用本次阅读和切页变更，排除工作区原先暂存的前光、锁屏和封面等改动。SDK 使用项目固定版本及本机已安装的 epd-sdcard 1.0.0。工程版使用默认副核字形预热，未传入计时或串口诊断参数。

- python3 tests/run.py 通过。图文横排 75 页分 25 批，竖排 91 页分 30 批，均覆盖反向重建。还覆盖触摸回放、书架缓存恢复和失效、跨章插图、字体封包与 63 个字形像素及度量对照。两组刷新测试分别通过 53 项和 30 项。
- 工程版 0.1.1-beta.3 构建通过。tools/check_x7p.py 检查主核应用池 11403264 B，静态段末距副核边界 482112 B，七段刷写布局通过。主程序第一段 3911204 B。该独立构建包的 SHA-256 为 3d56920b029a39e2020ef88a5524902a28ba0263df1ac2e42e008c36780623ea。
- 检查两段主程序和副核镜像，未发现本轮的 HEAP、PAGE TRACE、REPAINT、WARM、AFONT、AFPLAN、AFCHK、AFHIT、IMGIO、PNGSTEP、FONTIDX、FONTDROP 输出格式。主核 ELF 保留 font_prefetch_submit 和 font_prefetch_take，未链接分配追踪与堆快照函数。原平台计算服务的异常报告仍保留。
- 清理后未刷机，没有复测启动首帧、持续翻页、温升或功耗。此前[串口实测](20261226-x7p-reader-retry.md)来自诊断版，不能据此推算清理后的实机耗时。
