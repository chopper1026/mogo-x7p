# X7pro 文件页三种传输

2026-12-22 CST，0.1.1-alpha.9。关联 F-FILES、F-TRANSFER、F-USB、F-CLOUDZAO。已完成主机验证、工程构建和局域网版单板启动，传输交互待验。

- [文件管理](../../../src/mogo/app/file_hub.c)固定三张传输卡，保留阅读同步和快捷目录。删除收件界面与路由，两种固件均排除收件任务和协议，保留电脑端旧版测试工具及独立回归。未清理设备文件。
- 从 E4P 移植[传输布局](../../../src/mogo/app/transfer_view.c)，按 X7pro 服务状态接入[页面交互](../../../src/ui/native/transfer_screen.c)。热点双码可点击或横滑切换，WiFi 沿用常驻服务和首次配对，USB 展示实际读卡器名称和 TTF 目录指引。
- [网页上传](../../../src/services/portal/portal_http.c)发布文件与进度快照。引入 E4P 工程使用的 Project Nayuki C 编码器，保留 MIT 许可。更新[镜像检查](../../../tools/check_x7p.py)、操作说明、文件页与传输回归。
- [架构](../ARCHITECTURE.md#文件传输) · [功能](../FEATURES.md) · [中英文预览及验证](../validation/20261222-x7p-transfer.md) · [开发入口](../INDEX.md)。未加入固件调试入口，模拟账号和热点数据仅用于主机测试。GitNexus 按配置停用，经用户授权快速刷入同机局域网包并确认 GRAY4 首帧，未提交或发布。
