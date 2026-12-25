# X7pro 字体生效范围与字号验证

2026-12-22 CST，0.1.1-alpha.9，macOS 主机与 SF32LB57 交叉构建。[变更](../changes/20261222-x7p-font-scope.md) · [排版规则](../ARCHITECTURE.md#系统字体和阅读字体)

## 主机画面

原生 GRAY4 帧由测试数据生成。下图上排为 100%，下排为 200%，从左至右为文件管理、WiFi 传输、热点传输、USB 读卡。

![文件管理和传输字号对照](../assets/20261222-x7p-font-scope/transfer.png)

[200% 设置、WiFi、时间、组件、书架样式、背景、日志和升级](../assets/20261222-x7p-font-scope/settings.png) · [200% 目录、书签、排版与页眉页脚编辑](../assets/20261222-x7p-font-scope/reader.png)。部分画面单独调用内容绘制函数，省略状态栏、底栏或下层正文。预览中的网络名、地址、口令均为测试样本。

## 回归

- 完整执行 `python3 tests/run.py` 通过，含两组刷新回归 53/53 和 30/30。可将 `MOGO_SETTINGS_PREVIEW`、`MOGO_TRANSFER_PREVIEW` 指向已存在的输出目录，运行 `python3 tests/mogo/native.py` 复现 PGM。
- [字体与设置](../../../tests/mogo/settings_cases.c)用原生 CRF、Mogo SC、Emoji 和 SDK Lato，在仅切系统字体、同步阅读字体、放大系统字号三种操作前后比较像素。仅改系统字库时阅读工具改变，页眉、页脚和浮动章名不变。同步阅读字库后三处均改变。放大系统字号至 200% 后页眉页脚仍固定，正文分页测试的下一页偏移保持一致。
- 100%、150%、200% 下比较设置分类、WiFi 列表、目录与固定标题，检查长中英文混排文字在指定区域内。[注释编辑](../../../tests/mogo/native.c)确认 200% 时四行视窗与点按定位一致。固定度量的[主机替身](../../../tests/mogo/ui_text_stub.c)仅用于独立几何与输入测试。
- [传输](../../../tests/mogo/transfer_cases.c)核对两种语言、两档字号的页面、进度、热点双码、重试及 USB 交卡。初次检查发现 200% 的热点网址进入二维码底部留白 3 px，已将网址中心下移 6 px。修正后对同网、热点入网和网页三种二维码逐一比较中英文 100% 与 200% 帧，从 (222,330) 起的 240 × 240 像素六组完全一致。

## 工程包

两种通道均执行 `bash tools/build_x7p.sh`，通过链接、镜像与七段 Flash 范围检查。ZIP 完整性通过，分别与同通道的 x7p-fonts 工程包逐字节比较，仅主程序变化，六个配套镜像相同。保留 SDK 既有链接警告，核对 19 张证书内容无变化后恢复 SDK 原排序。

| 工程包（outputs 下） | 主程序字节 | ZIP SHA-256 |
| --- | ---: | --- |
| x7p-lab/x7p-font-scope-0.1.1-alpha.9-engineering.zip | 3368580 | `699bd6861ab7acdbb7399ba8cf7176b3b3f5cf0267e144691784058d55a97737` |
| x7p-font-scope-0.1.1-alpha.9-engineering.zip | 3367436 | `392f684bae5bf11001d268eb512783be4da9fa27ac6346bd55978b504247963e` |

## 单板刷写与启动

2026-12-22 23:33 +08:00，局域网包通过 `./flash.command --dry-run` 和指定[上次刷入的 x7p-fonts 局域网包](20261222-x7p-fonts.md#单板刷写与启动)为基线的预检，六个配套镜像一致。使用原串口以 1000000 波特率仅写入 `0x12020000` 处的主程序，SHA-256 为 `c07d5965b1992d906db7e8bd73f72e5f17a0457542ded8ef1bf34ebd8f1db6c4`。跳过 Flash 备份和整片回读，写入、校验与软复位共用时 37.2 秒。

复位后串口观察 24 秒，识别 GYD7N6、FT5446U 和 AIC8800，约 4.18 秒报告 `GRAY4 first frame complete`，共一次。未见 HardFault、断言、panic 或看门狗复位。仍有一次蓝牙绑定记录读取失败提示，蓝牙功能未测。

原卡两份字体、实屏字形、切页时延、触摸和实际传输待设备验收。未对 E4P 和 X7pro 全部页面进行逐像素比对。
