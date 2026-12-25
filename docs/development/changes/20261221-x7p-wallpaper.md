# 20261221-x7p-wallpaper

- 创建时间为 2026-12-21T23:26:16+08:00。工程版 0.1.0-alpha.12，对应 P4 和 P5。涉及 F-LOCK-PICKER、F-BOOK-COVER-WALLPAPER、F-SHUTDOWN-ART 和 F-COVER。
- 参考 E4P 的 ui_lock_style、book_lock_cover、image_decode、ui_image_dither 和 ui_power_dialog 接入待机与关机双栏、独立设置、书封显示、预览、可选提示和默认关机图。设置页锁屏一行分为左侧立即锁屏和右侧壁纸入口。
- 增加保留比例的有界灰度解码与最近阅读封面预加载。卡会话和文件修订仍由原厂服务提供，电源过渡期间仅消费内存图像。未更换板级驱动或改动分区。
- 补充产品图标生成和链接检查、真实解码与主机控制器回归、原生字形预览。更新 README、[架构](../ARCHITECTURE.md)、[功能矩阵](../FEATURES.md)、[移植计划](../plans/x7p.md)和索引。
- 主机套件、堆检查、交叉构建、配套升级模拟见[验证记录](../validation/20261221-x7p-wallpaper.md)。验证样本在临时目录生成，预览仅保留在本地。没有增加设备调试入口。SDK 证书排序已恢复，使用临时 Git 索引复核。
- 实板未连接。渲染耗时、PSRAM 峰值、低电及休眠交接仍待上板验证，更多壁纸样式和完整备份兼容性继续跟踪。
