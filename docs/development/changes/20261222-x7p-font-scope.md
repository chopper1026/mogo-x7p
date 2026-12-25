# X7pro 字体生效范围与字号适配

2026-12-22 CST，0.1.1-alpha.9，关联 F-SETTINGS、F-FILES、F-TRANSFER、F-CHROME、F-LAYOUT 和 F-HIGHLIGHT。局域网版已刷入同一台 X7pro，写后校验与 GRAY4 首帧通过，实屏字体效果待验。

- 问题修复。文件管理、WiFi、热点、USB、设置子页及阅读工具接入系统字号。页眉页脚和悬浮章名使用阅读字体，保留系统状态栏。正文分页、网页、配对机制和设置存储格式保持原样。
- 重构。参考 E4P 的 ui_kit、app_files、app_device_settings、reader_chrome 和 reader_controls_ui，将原生字体度量、缩放、按框适配、换行和省略集中到[界面排版](../../../src/mogo/app/ui_text.c)。保留既有点击区域。为避免 200% 文字侵入二维码底部留白，热点地址中心在原有基础上下移 6 px。
- 文档。同步[操作说明](../../../README.md)、[架构](../ARCHITECTURE.md#系统字体和阅读字体)、[功能表](../FEATURES.md)与[入口](../INDEX.md)。
- 测试。保留真实 TTF 像素比较、触摸定位与二维码回归。固定字形替身仅用于主机几何测试，固件和原生像素测试使用实际字库。无设备调试入口或临时日志入库。项目停用 GitNexus。[验证与未验证项](../validation/20261222-x7p-font-scope.md)。
