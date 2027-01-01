# 小米 MiMo 听书 / MiMo read-aloud

X7pro 从 0.1.1-beta.7 起支持小米 MiMo 听书。固件不附带 API Key，用户配置后可通过 Wi-Fi 直连小米。已发布的旧版请以各自的更新说明为准。
X7pro supports Xiaomi MiMo read-aloud starting with 0.1.1-beta.7. Supply your own API key to connect to Xiaomi over Wi-Fi. Check the release notes for previously published versions.

## 设置与使用 / Setup and playback

1. 在「设置 → 连接 → 小米听书密钥」打开配置页，也可以从未配置密钥的听书播放器进入。网页使用 HTTP，仅在可信网络中操作。也可在 Mac 运行 `tools/tts/set-mimo-key.command` 将个人 API Key 保存到钥匙串。不要把密钥放在源码、构建参数或日志中。
2. 如使用 Mac 写卡，在阅读器打开「文件管理 → USB传输」，核对 Mac 上的 TF 卡卷名。执行 `python3 -I tools/tts/write-mimo-key.py "/Volumes/实际卷名"`，按系统提示允许读取钥匙串。脚本只在指定外置 USB FAT 卷根目录新建 `mimo.key` 并回读核对，文件已存在时停止。弹出卷再退出传输。
3. 连上 Wi-Fi，校准时间。打开有可提取文字的书，点屏幕中间 → 更多 → 听书。中文可选茉莉、冰糖、苏打、白桦，英文可选 Chloe、Mia、Milo、Dean。「默认」使用小米集群的 `mimo_default`。初始选中茉莉，音量为 40%。
4. 点播放器中央的播放键开始。正文会分段发给小米，最多预读下一页。发往小米前会自动净化精排文本，剥离会误触内联标签的括号、`U+FFFC` 图片占位符、纯符号分隔行、框线与屏蔽块（如 `███` 跳过留短停顿），不改动原始页偏移。返回正文后继续播放，手动翻页会在翻页操作结束后从新页续播。暂停会释放外放和联网资源，再次播放从当前句开始，可能重读句首。切换音色或排版变化也可能重新合成。可定时暂停或在本章末暂停。
5. 音量可按 10 个百分点增减，范围 0% 到 100%。静音仍会请求合成。倍速支持 0.8×、1.0×、1.25×、1.5×、1.75×、2.0× 六档（默认 1.0×），由本机 16 kHz 定点变速不变调实时处理，播放中切换即时生效且不重发网络请求。点「关闭」、退出书籍或锁屏取消后续请求。已发送的请求无法撤回。防误触待机仍继续听书。

**密钥在卡上为明文**，能读卡的人也能使用它。不要分享卡、导出密钥或连同卡内容一起备份。卡丢失时请在小米平台撤销密钥。请先核对[官方价格](https://mimo.mi.com/docs/zh-CN/price/pay-as-you-go)，限免可能结束。

Use the device key setup page only on a trusted network. The macOS scripts can also copy a personal key from Keychain to the TF card. The file is plaintext. Revoke the key if the card is lost. Tap Play to start sharing text with Xiaomi. The reader prepares at most one page ahead. Returning to the book keeps playback active. Pause releases audio and Wi-Fi resources. Resuming can repeat the current phrase. Muting does not cancel synthesis.

## X7pro 按键与工具

播放器和听书防误触待机页使用两枚侧键。单击上键增加音量，单击下键减小音量，每次 10 个百分点。双击和长按无操作。翻页、播停、返回正文使用播放器的屏幕按钮。播放时短按电源键进入或退出防误触待机。屏上保留 E4P 原说明，X7pro 没有独立的中键和左右键。

两份 Mac 工具与 E4P 共用钥匙串条目，终端标题仍显示 MOGO E4 Plus。确认替换时会更新这一个条目。写卡工具不会覆盖卡上已有的文件。

## 跨章朗读 / Chapter transitions

精排 EPUB 和 TXT 在本章最后一页朗读时，可能提前把下一章第一页发给小米合成。设置本章结束后停止时不会新发跨章请求，已经发出的请求无法撤回。首屏没有可朗读文字、资源不足或网络较慢时，跨章仍可能等待。其他书籍格式沿用翻章后合成。

With EPUB and TXT layout, playback may request the first page of the next chapter while the last page is playing. The end-of-chapter timer prevents new requests for the next chapter. It cannot recall a request already sent. Image-only pages, limited memory or slow networks can still cause a pause.

## 开发验证 / Development

用 `python3 tests/tts/run.py` 运行离线测试。用 `bash tools/build_x7p.sh` 构建工程包。设备运行情况和测试边界见[验证记录](../../docs/development/validation/20270101-x7p-mimo.md)。
