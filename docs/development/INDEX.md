# mogo-x7p 开发指南

- [公开版诊断上传与自愿升级回报](changes/20261230-opt-in-receipts.md)
- [已签名固件交付官网草稿](changes/20261230-platform-draft.md)

| 需要了解的内容 | 查阅位置 |
| --- | --- |
| 目标硬件、模块边界、工具链和构建入口 | [项目架构](ARCHITECTURE.md) |
| 当前能力、实现状态和验收证据 | [功能全景](FEATURES.md) |
| 提交标题、分类顺序和验证要求 | [提交规范](COMMIT_CONVENTION.md) |
| X7pro 0.1.1-beta.7 | [更新日志与验证范围](changes/20270101-x7p-beta7.md) · [发布流程](validation/20261225-x7p-beta.md) |
| X7pro 小米 MiMo 听书 | [主机验证](validation/20270101-x7p-mimo.md) · [固件画面](assets/20270101-x7p-mimo/firmware.png) · [完整移植方案](plans/20270101-x7p-mimo.md) · [可点击原型](assets/20270101-x7p-mimo/index.html) · [15 幅界面](assets/20270101-x7p-mimo/overview.png) · [E4P 文案对照](validation/20270101-x7p-mimo-copy.md) · [核对记录](changes/20270101-x7p-mimo.md) |
| X7pro 0.1.1-beta.6 | [更新日志与验证范围](changes/20261230-x7p-beta6.md) · [发布流程](validation/20261225-x7p-beta.md) |
| X7pro Wi-Fi 连接失败与重试 | [变更](changes/20270101-x7p-wifi.md) · [模拟与设备验证](validation/20270101-x7p-wifi.md) |
| X7pro Wi-Fi 重连与热点传书 | [变更](changes/20261230-x7p-wireless.md) · [故障模拟与实机待验](validation/20261230-x7p-wireless.md) · [无线切换](ARCHITECTURE.md#无线重连与热点切换) |
| X7pro 书架切页减闪与墨框纸影 | [变更](changes/20261230-x7p-shelf-fade.md) · [逐拍验证与实机边界](validation/20261230-x7p-shelf-fade.md) · [主页水波纹](ARCHITECTURE.md#主页水波纹) |
| X7pro 波形温区与自动测温 | [主程序固定 21 ℃](changes/20261230-x7p-temperature.md) · [跨区复现与修复验证](validation/20261230-x7p-temperature.md) |
| X7pro 大图缩放与按页翻页 | [变更与试验撤回](changes/20261230-x7p-motion.md) · [按页翻页回归](validation/20261230-x7p-motion.md#恢复按页翻页) · [图片缩放对照](validation/20261230-x7p-motion.md#图片缩放) · [阅读翻页与图片缩放](ARCHITECTURE.md#阅读翻页与图片缩放) |
| X7pro 松手时旧轮廓闪现 | [收尾修复](changes/20261230-x7p-settle.md) · [键盘和亮度条的逐相位对照](validation/20261230-x7p-settle.md) |
| X7pro 前光、连续输入与快刷恢复 | [第三、四阶段变更](changes/20261230-x7p-interaction.md) · [前光曲线、键盘预览与回归](validation/20261230-x7p-interaction.md) · [快刷与灰阶恢复](ARCHITECTURE.md#连续输入与灰阶恢复) |
| X7pro 快刷、触摸和连续阅读优化 | [原厂提交与取舍](changes/20261230-x7p-response.md) · [主机回归、工程包与实机首帧](validation/20261230-x7p-response.md) · [实现边界](ARCHITECTURE.md#快刷触摸与内存调度) |
| X7pro 设置页图标对齐 | [变更](changes/20261230-x7p-settings-align.md) · [四页预览与像素对照](validation/20261230-x7p-settings-align.md) · [布局与命中](ARCHITECTURE.md#设置主页与个人资料) |
| X7pro 0.1.1-beta.5 | [更新日志与验证范围](changes/20261228-x7p-beta5.md) · [发布流程](validation/20261225-x7p-beta.md) |
| X7pro 系统升级与 DFU 升级页重设计 | [变更](changes/20261227-x7p-ota-ui.md) · [画面与验证](validation/20261227-x7p-ota-ui.md) · [升级与恢复](ARCHITECTURE.md#升级与恢复) |
| X7pro 快捷栏三档色温分段条 | [变更](changes/20261227-x7p-quick-tone.md) · [画面与验证](validation/20261227-x7p-quick-tone.md) · [快捷栏与截屏](ARCHITECTURE.md#快捷栏与截屏) |
| X7pro OTA 第二阶段与 DFU 配套迁移 | [变更](changes/20261227-x7p-ota2.md) · [验证](validation/20261227-x7p-ota2.md) · [发布策略](ARCHITECTURE.md#dfu-配套迁移和精简下载) |
| X7pro OTA 第一阶段 | [变更](changes/20261227-x7p-ota.md) · [页面与验证](validation/20261227-x7p-ota.md) · [升级与恢复](ARCHITECTURE.md#升级与恢复) |
| X7pro 划线快刷与注释菜单 | [变更](changes/20261227-x7p-highlights.md) · [画面与验证](validation/20261227-x7p-highlights.md) · [选区绘制](ARCHITECTURE.md#划线注释和摘录) |
| X7pro 长按电源键菜单 | [变更](changes/20261227-x7p-power-dialog.md) · [界面与验证](validation/20261227-x7p-power-dialog.md) · [按键与显示](ARCHITECTURE.md#长按电源键) |
| X7pro 自动锁屏与待机方式 | [变更](changes/20261227-x7p-standby.md) · [界面与验证](validation/20261227-x7p-standby.md) · [锁屏与计时](ARCHITECTURE.md#自动锁屏与待机方式) |
| X7pro 夜间正文翻页与手动全刷 | [变更](changes/20261227-x7p-night.md) · [波形与验收](validation/20261227-x7p-night.md) · [刷新策略](ARCHITECTURE.md#夜间正文刷新) |
| X7pro 阅读背景预览与快捷退出 | [变更](changes/20261227-x7p-reader-paper.md) · [界面与耗时对照](validation/20261227-x7p-reader-paper.md) · [预览缓存](ARCHITECTURE.md#阅读背景预览) |
| X7pro 0.1.1-beta.4 | [更新日志与验证范围](changes/20261227-x7p-beta4.md) · [发布流程](validation/20261225-x7p-beta.md) |
| X7pro 阅读仿真翻页试验（已回滚） | [变更](changes/20261226-x7p-page-curl.md) · [主机预览、实机试验与回滚](validation/20261226-x7p-page-curl.md) |
| X7pro 主页水波纹减闪试验（已回滚） | [变更](changes/20261226-x7p-home-ripple.md) · [试验与回滚验证](validation/20261226-x7p-home-ripple.md) · [主页水波纹](ARCHITECTURE.md#主页水波纹) |
| X7pro 快速切页后书架误报为空 | [变更](changes/20261226-x7p-shelf-return.md) · [回归与构建](validation/20261226-x7p-shelf-return.md) · [缓存条件](ARCHITECTURE.md#书架切页优化) |
| X7pro TXT 目录、排版、存储锁与 Wi-Fi 缓冲 | [变更](changes/20261226-x7p-adaptive.md) · [回归与构建](validation/20261226-x7p-adaptive.md) · [实现边界](ARCHITECTURE.md#阅读与平台优化) |
| X7pro 阅读与切页优化收尾 | [诊断清理](changes/20261226-x7p-reader-clean.md) · [无诊断构建与回归](validation/20261226-x7p-reader-clean.md) |
| X7pro 跨章大图预读、字体表复用和长章跳转 | [变更](changes/20261226-x7p-reader-retry.md) · [验证](validation/20261226-x7p-reader-retry.md) · [预绘](ARCHITECTURE.md#阅读翻页优化) |
| X7pro 进度跳转后双向预绘与恢复定位 | [变更](changes/20261226-x7p-reader-seek.md) · [验证](validation/20261226-x7p-reader-seek.md) · [排版](ARCHITECTURE.md#长章渐进排版) |
| X7pro 同章 PNG 预读、回翻和慢帧输入 | [变更](changes/20261226-x7p-reader-art.md) · [验证](validation/20261226-x7p-reader-art.md) · [预绘](ARCHITECTURE.md#阅读翻页优化) |
| X7pro 图文与竖排渐进分页、同章跳转 | [变更](changes/20261226-x7p-reader-mixed.md) · [验证](validation/20261226-x7p-reader-mixed.md) · [排版边界](ARCHITECTURE.md#长章渐进排版) |
| X7pro 合集目录与长章渐进排版 | [变更](changes/20261226-x7p-reader-large.md) · [验证](validation/20261226-x7p-reader-large.md) · [排版边界](ARCHITECTURE.md#长章渐进排版) |
| X7pro 冷绘、换向和连续点击 | [变更](changes/20261226-x7p-reader-first.md) · [验证](validation/20261226-x7p-reader-first.md) |
| X7pro 阅读缓存与字形调度 | [变更](changes/20261226-x7p-reader-balance.md) · [验证](validation/20261226-x7p-reader-balance.md) · [调度](ARCHITECTURE.md#副核字形预热) |
| X7pro 首页大图分段预热 | [变更](changes/20261226-x7p-png-idle.md) · [验证](validation/20261226-x7p-png-idle.md) · [分段预热](ARCHITECTURE.md#首页大图分段预热) |
| X7pro 副核字形预热 | [变更](changes/20261226-x7p-acpu.md) · [验证](validation/20261226-x7p-acpu.md) · [调度](ARCHITECTURE.md#副核字形预热) |
| X7pro 主核扩容与副核分工 | [变更](changes/20261226-x7p-heap-plus.md) · [实机容量](validation/20261226-x7p-heap-plus.md) · [原厂对照及方案](plans/20261226-x7p-acpu.md) |
| X7pro 的 16 MiB PSRAM 去向 | [排查结论](changes/20261226-x7p-psram.md) · [分区、休眠和离线扩容对照](validation/20261226-x7p-psram.md) |
| X7pro 章首回翻与内存诊断 | [应用堆内存诊断](ARCHITECTURE.md#应用堆内存诊断) · [验证](validation/20261226-x7p-reader-boundary.md) · [变更](changes/20261226-x7p-reader-boundary.md) |
| X7pro 跨章预排与字体索引 | [阅读翻页优化](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261226-x7p-reader-priority.md) · [变更](changes/20261226-x7p-reader-priority.md) |
| X7pro 关书后切页缓存复用 | [题头保留条件](ARCHITECTURE.md#题头缓存与后台补刷) · [空闲计数](ARCHITECTURE.md#主页空闲预热与目录计数) · [验证](validation/20261226-x7p-page-return.md) · [变更](changes/20261226-x7p-page-return.md) |
| X7pro 主页切换提速第三阶段 | [书架预热](ARCHITECTURE.md#主页空闲预热与目录计数) · [题头局部更新](ARCHITECTURE.md#题头缓存与后台补刷) · [验证](validation/20261226-x7p-page-idle.md) · [变更](changes/20261226-x7p-page-idle.md) |
| X7pro 主页切换提速第二阶段 | [预热与计数](ARCHITECTURE.md#主页空闲预热与目录计数) · [验证](validation/20261226-x7p-page-warm.md) · [变更](changes/20261226-x7p-page-warm.md) |
| X7pro 主页切换提速 | [题头缓存与后台补刷](ARCHITECTURE.md#题头缓存与后台补刷) · [验证](validation/20261226-x7p-page-fast.md) · [变更](changes/20261226-x7p-page-fast.md) |
| X7pro 子页与返回耗时 | [优化方案](plans/20261226-x7p-page-latency.md) · [历史计时说明](ARCHITECTURE.md#子页及返回计时) · [诊断验证](validation/20261226-x7p-page-trace.md) · [变更](changes/20261226-x7p-page-trace.md) |
| X7pro 前光 0.3 秒渐变、票根封面恢复与残影排查 | [刷新分析、主机验证与实机首帧](validation/20261226-x7p-fade-cover.md) · [变更](changes/20261226-x7p-fade-cover.md) |
| X7pro 前光渐变、锁屏首帧与引导字体下载 | [主机验证、预览与实机首帧](validation/20261226-x7p-light-lock-font.md) · [变更](changes/20261226-x7p-light-lock-font.md) |
| X7pro 官网烧录界面与公开测试通道 | [构建与核验](validation/20261225-x7p-beta.md) · [变更](changes/20261225-x7p-beta.md) |
| X7pro 从未知固件切换（离线候选） | [迁移方案](plans/20261225-x7p-cross-flash.md) · [离线验证](validation/20261225-x7p-cross-flash.md) · [记录](changes/20261225-x7p-cross-flash.md) |
| X7pro 移植与交付 | [阶段计划](plans/x7p.md) · [本地验证](validation/20261221-x7p.md) · [变更](changes/20261221-x7p-port.md) |
| X7pro TF 卡与诊断日志 | [文件与清理指南](../TF_CARD.md) · [空卡和构建验证](validation/20261225-x7p-tf-clean.md) · [变更](changes/20261225-x7p-tf-clean.md) |
| X7pro 阅读与锁屏耗电 | [判读与短测](validation/20261225-x7p-power.md) · [变更](changes/20261225-x7p-power.md) |
| X7pro 题头、菜单栏与官网天气 | [设计与边界](ARCHITECTURE.md#主题背景) · [对照图与联调](validation/20261225-x7p-official-themes.md) · [变更](changes/20261225-x7p-official-themes.md) |
| X7pro 边缘返回连续快刷 | [机制](ARCHITECTURE.md#手势操作) · [六帧预览与回归](validation/20261225-x7p-gesture-a2.md) · [变更](changes/20261225-x7p-gesture-a2.md) |
| X7pro 手势刷新优化（中间版） | [机制](ARCHITECTURE.md#手势操作) · [面板回归与预检](validation/20261224-x7p-gesture-swipe.md) · [变更](changes/20261224-x7p-gesture-swipe.md) |
| X7pro 手势操作与初版边缘返回回执 | [机制](ARCHITECTURE.md#手势操作) · [预览与回归](validation/20261224-x7p-gestures.md) · [变更](changes/20261224-x7p-gestures.md) |
| X7pro 无线网络、蓝牙翻页器和日期与时间 | [预览与回归](validation/20261224-x7p-connect.md) · [变更](changes/20261224-x7p-connect.md) |
| X7pro 页眉页脚固定间距 | [像素回归](validation/20261224-x7p-chrome-gap.md) · [变更](changes/20261224-x7p-chrome-gap.md) |
| X7pro 阅读工具、开关书全刷、字号和资料页 | [预览与回归](validation/20261224-x7p-reader-ui.md) · [变更](changes/20261224-x7p-reader-ui.md) |
| X7pro 阅读快速换向 | [接纳规则](ARCHITECTURE.md#阅读跨刷新短按) · [换向回归](validation/20261223-x7p-turn-reverse.md) · [变更](changes/20261223-x7p-turn-reverse.md) |
| X7pro 阅读连续短按 | [接纳规则](ARCHITECTURE.md#阅读跨刷新短按) · [时序回归](validation/20261223-x7p-turn-tap.md) · [变更](changes/20261223-x7p-turn-tap.md) |
| X7pro 阅读跨刷新短按 | [规则](ARCHITECTURE.md#阅读跨刷新短按) · [回归与边界](validation/20261223-x7p-turn-lift.md) · [变更](changes/20261223-x7p-turn-lift.md) |
| X7pro 阅读页漏点击诊断 | [采集字段](ARCHITECTURE.md#阅读页漏点击诊断) · [复现与判读](validation/20261223-x7p-reader-touch.md) · [变更](changes/20261223-x7p-reader-touch.md) |
| X7pro 跨章后的相邻页预绘 | [机制](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-page-first.md) · [变更](changes/20261223-x7p-page-first.md) |
| X7pro 邻章预热内存与目录复用 | [机制](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-edge-budget.md) · [变更](changes/20261223-x7p-edge-budget.md) |
| X7pro 跨章内存诊断 | [字段](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-edge-memory.md) · [变更](changes/20261223-x7p-edge-memory.md) |
| X7pro 开书与翻页期间的双向邻章预热 | [机制](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-neighbor.md) · [变更](changes/20261223-x7p-neighbor.md) |
| X7pro 关书后台保存与章首图分步预热 | [机制](ARCHITECTURE.md#开书与关书计时) · [验证](validation/20261223-x7p-book-overlap.md) · [变更](changes/20261223-x7p-book-overlap.md) |
| X7pro 外置字体索引与开书耗时 | [机制](ARCHITECTURE.md#开书与关书计时) · [验证](validation/20261223-x7p-font-index.md) · [变更](changes/20261223-x7p-font-index.md) |
| X7pro 最近阅读预热与关书保存顺序 | [机制](ARCHITECTURE.md#开书与关书计时) · [验证](validation/20261223-x7p-book-fast.md) · [变更](changes/20261223-x7p-book-fast.md) |
| X7pro 开书与关书耗时 | [字段](ARCHITECTURE.md#开书与关书计时) · [验证](validation/20261223-x7p-book-trace.md) · [变更](changes/20261223-x7p-book-trace.md) |
| X7pro EPUB 跨章首屏、连续翻页与外置字体缓存 | [机制](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-turn-boundary.md) · [变更](changes/20261223-x7p-turn-boundary.md) |
| X7pro 刷屏期间预绘与邻章预排 | [设计](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-turn-overlap.md) · [变更](changes/20261223-x7p-turn-overlap.md) |
| X7pro 连续翻页及跨章 | [预绘与插图复用](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-turn-steady.md) · [变更](changes/20261223-x7p-turn-steady.md) |
| X7pro 阅读翻页优化 | [缓存与绘制](ARCHITECTURE.md#阅读翻页优化) · [验证](validation/20261223-x7p-turn-fast.md) · [变更](changes/20261223-x7p-turn-fast.md) |
| X7pro 阅读翻页计时 | [计时字段](ARCHITECTURE.md#阅读翻页计时) · [普通与水波纹实测](validation/20261223-x7p-turn-trace.md) · [变更](changes/20261223-x7p-turn-trace.md) |
| X7pro EPUB 长篇目录和静态 WebP | [目录逐项核对与封面验证](validation/20261223-x7p-epub.md) · [变更](changes/20261223-x7p-epub.md) |
| X7pro 阅读背景 | [整页对照和局刷验证](validation/20261223-x7p-paper.md) · [变更](changes/20261223-x7p-paper.md) |
| X7pro 首页与阅读状态栏 | [日夜像素对照与局刷验证](validation/20261223-x7p-status.md) · [变更](changes/20261223-x7p-status.md) |
| X7pro 字体生效范围与字号 | [分区规则](ARCHITECTURE.md#系统字体和阅读字体) · [大小字号对照](validation/20261222-x7p-font-scope.md) · [变更](changes/20261222-x7p-font-scope.md) |
| X7pro 系统与阅读字体 | [字体与字重](ARCHITECTURE.md#系统字体和阅读字体) · [验证与预览](validation/20261222-x7p-fonts.md) · [变更](changes/20261222-x7p-fonts.md) |
| X7pro 传书网页 | [免配对工作台、浏览器及接口验证](validation/20261222-x7p-web.md) · [变更](changes/20261222-x7p-web.md) |
| X7pro 文件传输 | [WiFi、热点和 USB 预览与验证](validation/20261222-x7p-transfer.md) · [变更](changes/20261222-x7p-transfer.md) |
| X7pro 设置页局部刷新 | [按列合并和横滑保留](ARCHITECTURE.md#设置页横滑) · [测试和实测](validation/20261222-x7p-settings-fast.md) · [变更](changes/20261222-x7p-settings-fast.md) |
| X7pro 设置页横滑 | [绘制范围](ARCHITECTURE.md#设置页横滑) · [计时与验证](validation/20261222-x7p-settings-swipe.md) · [变更](changes/20261222-x7p-settings-swipe.md) |
| X7pro 底栏跨刷新 | [按下保留与抬起确认](ARCHITECTURE.md#底栏跨刷新) · [漏点回归](validation/20261222-x7p-tab-cross.md) · [变更](changes/20261222-x7p-tab-cross.md) |
| X7pro 底栏漏点击 | [触摸诊断](ARCHITECTURE.md#底栏触摸诊断) · [判读与验证](validation/20261222-x7p-touch-trace.md) · [变更](changes/20261222-x7p-touch-trace.md) |
| X7pro 最近阅读与亚克力挡板 | [首页和书架绘制](ARCHITECTURE.md#最近阅读首帧与挡板灰阶) · [对照与实测](validation/20261222-x7p-home-art.md) · [变更](changes/20261222-x7p-home-art.md) |
| X7pro 书架切页优化 | [绘制与缓存](ARCHITECTURE.md#书架切页优化) · [验证对照](validation/20261222-x7p-shelf-fast.md) · [变更](changes/20261222-x7p-shelf-fast.md) |
| X7pro 主页切页优化 | [优化路径](ARCHITECTURE.md#主页切页优化) · [实测对照](validation/20261222-x7p-tab-fast.md) · [变更](changes/20261222-x7p-tab-fast.md) |
| X7pro 主页切页耗时 | [诊断方法](ARCHITECTURE.md#主页切页计时) · [实测与逐次分解](validation/20261222-x7p-tab-trace.md) · [变更](changes/20261222-x7p-tab-trace.md) |
| X7pro 主页水波纹 | [分带与模式](ARCHITECTURE.md#主页水波纹) · [测试和设置预览](validation/20261222-x7p-ripple.md) · [变更](changes/20261222-x7p-ripple.md) |
| X7pro 设置 | [19 个入口逐项对照、四页及子页预览](validation/20261222-x7p-settings-clean.md) · [变更](changes/20261222-x7p-settings-clean.md) |
| X7pro 设置初版 | [四页预览、资料与子页验证](validation/20261222-x7p-settings.md) · [变更](changes/20261222-x7p-settings.md) |
| X7pro 快速刷机 | [使用说明](../../README.md#同一台-x7pro-快速刷主程序) · [脚本和单板刷写验证](validation/20261222-x7p-fast-flash.md) · [变更](changes/20261222-x7p-fast-flash.md) |
| X7pro 连续刷新 | [等待时间、打包与构建](validation/20261222-x7p-response.md) · [变更](changes/20261222-x7p-response.md) |
| X7pro 阅读同步 | [配对、合并与异常处理](validation/20261222-x7p-reading-sync.md) · [变更](changes/20261222-x7p-reading-sync.md) |
| X7pro 升级回执 | [失败与重试](validation/20261222-x7p-receipt.md) · [变更](changes/20261222-x7p-receipt.md) |
| X7pro 文件页历史，收件已移除 | [接收、回读与重试](validation/20261222-x7p-inbox.md) · [变更](changes/20261222-x7p-inbox.md) |
| X7pro 主题同步失败 | [返回、分阶段错误与逐张暂存](validation/20261222-x7p-theme-retry.md) · [变更](changes/20261222-x7p-theme-retry.md) |
| X7pro 主题与实板升级 | [多系列背景、签名备用线路和实板续传](validation/20261222-x7p-themes.md) · [变更](changes/20261222-x7p-themes.md) |
| X7pro 日志修复 | [负错误码与开关显示](validation/20261222-x7p-logfix.md) · [变更](changes/20261222-x7p-logfix.md) |
| X7pro 升级恢复 | [25% 停屏复现与恢复](validation/20261222-x7p-dfu-resume.md) · [变更](changes/20261222-x7p-dfu-resume.md) |
| X7pro 日志直传 | [发送与回执](validation/20261222-x7p-logsend.md) · [变更](changes/20261222-x7p-logsend.md) |
| X7pro 局域网测试 | [隔离服务与签名升级](validation/20261222-x7p-lab.md) · [变更](changes/20261222-x7p-lab.md) |
| X7pro 本机诊断 | [开关、轮转、卡会话与故障](validation/20261222-x7p-syslog.md) · [变更](changes/20261222-x7p-syslog.md) |
| X7pro 实板切换 | [alpha.5 至 alpha.28](validation/20261222-x7p-board.md) · [变更](changes/20261222-x7p-version.md) |
| X7pro 升级版本 | [版本约束与恢复验证](validation/20261222-x7p-version.md) · [变更](changes/20261222-x7p-version.md) |
| X7pro 电源统计 | [电量曲线、分时明细与记录恢复](validation/20261222-x7p-energy.md) · [变更](changes/20261222-x7p-energy.md) |
| X7pro 忙帧输入 | [触摸轨迹、页签与同向翻页](validation/20261222-x7p-replay.md) · [变更](changes/20261222-x7p-replay.md) |
| X7pro 独立数据 | [本机预设与统计隔离](validation/20261222-x7p-independent.md) · [变更](changes/20261222-x7p-independent.md) |
| 历史功能，已取消 | [alpha.24 设置备份实验](validation/20261222-x7p-backup.md) · [变更](changes/20261222-x7p-backup.md) |
| X7pro 前光滑杆 | [预览、局刷与回退](validation/20261222-x7p-light-drag.md) · [变更](changes/20261222-x7p-light-drag.md) |
| X7pro 主页与快捷栏 | [状态栏、七日书脊与前光](validation/20261222-x7p-home-bars.md) · [变更](changes/20261222-x7p-home-bars.md) |
| X7pro 菜单栏 | [主题与导航验证](validation/20261222-x7p-nav.md) · [变更](changes/20261222-x7p-nav.md) |
| X7pro 阅读页面 | [六槽栏与分页验证](validation/20261222-x7p-chrome.md) · [变更](changes/20261222-x7p-chrome.md) |
| X7pro 阅读输入 | [自动翻页、按键和关闭触摸验证](validation/20261222-x7p-input.md) · [变更](changes/20261222-x7p-input.md) |
| X7pro 截屏与快捷栏 | [灰度 PNG 和存储交接验证](validation/20261222-x7p-screenshot.md) · [变更](changes/20261222-x7p-screenshot.md) |
| X7pro 日历锁屏 | [逐日对照、老黄历和万年历验证](validation/20261222-x7p-calendar.md) · [变更](changes/20261222-x7p-calendar.md) |
| X7pro 锁屏时钟 | [横竖屏、局刷和充电提示验证](validation/20261222-x7p-clock.md) · [变更](changes/20261222-x7p-clock.md) |
| X7pro 图片与轮换 | [浏览、壁纸与卡交接验证](validation/20261222-x7p-images.md) · [变更](changes/20261222-x7p-images.md) |
| X7pro 阅读排版 | [阅读线和五槽预设验证](validation/20261222-x7p-typography.md) · [变更](changes/20261222-x7p-typography.md) |
| X7pro 天气 | [四种卡片、HTTPS 和缓存验证](validation/20261222-x7p-weather.md) · [变更](changes/20261222-x7p-weather.md) |
| X7pro 多月统计 | [阅读日历、打卡和 TF 历史验证](validation/20261222-x7p-journal.md) · [变更](changes/20261222-x7p-journal.md) |
| X7pro 首页 | [布局、书匣和书摘验证](validation/20261221-x7p-dashboard.md) · [变更](changes/20261221-x7p-dashboard.md) |
| X7pro 待机与关机 | [书封壁纸验证](validation/20261221-x7p-wallpaper.md) · [变更](changes/20261221-x7p-wallpaper.md) |
| X7pro 封面和书架样式 | [图片解码、缓存和显示验证](validation/20261221-x7p-covers.md) · [变更](changes/20261221-x7p-covers.md) |
| X7pro 书架 | [搜索、分类和批量修改验证](validation/20261221-x7p-shelf.md) · [变更](changes/20261221-x7p-shelf.md) |
| X7pro 划线与注释 | [输入、TF 导出和网页预览验证](validation/20261221-x7p-highlights.md) · [变更](changes/20261221-x7p-highlights.md) |
| X7pro 阅读状态 | [书位、书签、计时与背景验证](validation/20261221-x7p-state.md) · [变更](changes/20261221-x7p-state.md) |
| X7pro 章节与目录 | [TXT、EPUB 与跳转验证](validation/20261221-x7p-chapters.md) · [变更](changes/20261221-x7p-chapters.md) |
| X7pro 阅读操作 | [底栏、手势与排版验证](validation/20261221-x7p-reader.md) · [变更](changes/20261221-x7p-reader.md) |
| X7pro 原生绘制 | [双核去除 LVGL 验证](validation/20261221-x7p-native.md) · [变更](changes/20261221-x7p-native.md) |
| X7pro 首次实板检查 | [硬件核对与实测](validation/20261221-x7p-board-check.md) · [变更](changes/20261221-x7p-board-check.md) |
| X7P 配套升级与旧状态隔离 | [升级约定](plans/x7p.md#p9-与-p10-同布局升级) · [验证](validation/20261221-x7p-paired-dfu.md) · [变更](changes/20261221-x7p-paired-dfu.md) |
| X7P v2 分区与升级边界 | [布局](ARCHITECTURE.md#产品与资源分区) · [容量与验证](validation/20261221-x7p-layout.md) · [变更](changes/20261221-x7p-layout.md) |
| 固定页面与资源清理 | [设计依据](ARCHITECTURE.md#产品与资源分区) · [工程验证](validation/20261221-x7p-product.md) · [变更](changes/20261221-x7p-product.md) |
| 历次变更、设计和验证资料 | [分类索引](CATALOG.md) |

## 提交前检查

1. 核对源码和差异，清理本次调试遗留的临时日志、断点和测试入口。保留正式诊断和回归测试。
2. 用 tidy 的 `record` 在 `docs/development/changes/` 下建立记录。写明实际变化、验证环境、结果和未验证项。按影响更新架构和功能表。
3. 运行 `sync` 更新分类索引，再运行 `check` 核对工作区。只暂存本次变更和相关记录。
4. 复核 `git diff --cached`，运行 `check --staged` 检查暂存内容。文档检查、固件编译和板上验证分别记录。

## 资料范围

共享经过整理的记录。计划、设计、决策、附件及验证摘要分别放在本目录的 `plans/`、`designs/`、`decisions/`、`assets/` 和 `validation/` 下，按需创建。

本机索引 `docs/local/tidy/INDEX.md` 由 `sync` 生成。手动运行 `post-commit` 后可在 `docs/local/tidy/COMMITS.md` 查看本地回执。两者均不入库。项目停用 GitNexus，分析以源码、构建配置和实测证据为准。
