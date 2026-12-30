# 20261230-platform-draft · 官网草稿交付

2026-12-30，Asia/Shanghai。F-OTA。保留原正式打包流程与维护者签名，新增 tools/submit_platform.py 读取已有归档。核对 Ed25519 清单、包签名、产品、板型、布局、来源及两份 ZIP 摘要，按官网约定交付三项文件。默认只做本地检查，提交需要显式 --submit 与设备专用凭据。仅创建草稿。

[维护步骤](../validation/20261225-x7p-beta.md#维护步骤)已补充使用方式。python3 tests/submit_platform_test.py 通过，覆盖临时密钥、模拟 HTTPS 提交、文件变化和错误签名。已离线核对 beta.6 正式归档。未上传、发布、重建固件、操作 CNB 或设备。

提交前复核完成。保留命令行工具的交付元数据和草稿编号输出，凭据只从环境读取。未发现临时调试入口。
