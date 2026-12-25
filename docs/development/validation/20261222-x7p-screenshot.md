# 下拉快捷栏和截屏验证

2026-12-22，0.1.0-alpha.20。主机为 macOS arm64，目标为 sf32lb57-epd-gyd7n6_hcpu。未连接到实板串口，未烧录。

## 主机证据

- [截屏专项](../../../tests/mogo/screenshot_cases.h)用确定性噪声覆盖 4 个方向。逐块校验 PNG 签名、尺寸、位深、灰度类型和 CRC，解压后核对每个像素。测试同一秒四次保存、无时钟递增、跳过八位数字、写入冲突、无可用卡、USB 中途交接、关闭失败、换卡和目标抢占。旧目标未被覆盖，跨会话未误删路径。
- 核对敏感页面白名单边界、下拉起点和方向、按钮命中、面板提交失败以及菜单和提示显隐前后的整屏校验值。使用 Mogo SC 与现有首页样例生成中英文预览，观察快捷栏、提示条和干净底图。测试使用主机文件系统及模拟面板，未复现真实触摸和物理按键时序。
- python3 tests/run.py、UBSan、Guard Malloc 专项、MallocScribble 与 MallocGuardEdges 控制器回归通过。刷新模拟通过 53/53、30/30。

## 工程与配套升级

- bash tools/build_x7p.sh 和 python3 tools/check_x7p.py 通过。95 个原厂文件、SDK 版本、双核无 LVGL、五枚 44 px 图标链接字节及七段布局通过检查。构建后核对 19 份证书并恢复 SDK 原顺序，八个 E4P 工作区指纹一致。仍有 SDK 编译警告和 RWX 加载段警告。
- 相对 alpha.19，仅主程序 ER_IROM1.bin 增长 10008 B，清单同步变化。主程序使用 3149556 / 6291456 B，余 3141900 B，固定资源余 418600 B，ACPU 余 144348 B。
- python3 tools/package_dfu.py --all 和 python3 tests/dfu_host/verify_image.py 通过 C 加载器四镜像逐字节核对与清理。工程包 SHA-256 为 ee1a0a4b446535b1fdffd0699fa446d7c3bf9e51cc99ea69b7644a6eefecea47，未签名开发包为 68eb6ce90aa2110c6e22ae88ab778650b8fbcfd5bf788b2cf0f508e4b08ec0e4。

## 待验收

首轮快捷栏为五项固定排列，截屏直接可见，前光进入亮度页。完整自定义、更多快捷项、前光胶囊、BLE 截屏和旧设置迁移待接。需在板上核对触控仲裁、按键保持、无卡和满卡、前光及 Wi-Fi、保护页、USB、意外掉电、真实刷新残影、内存峰值和保存延迟。写入期间 UI 线程同步编码，未校时时扫描截图目录，需用大目录测延时。
