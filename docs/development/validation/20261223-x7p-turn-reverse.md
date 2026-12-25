# X7pro 阅读快速换向验证

2026-12-23 +08:00，0.1.1-alpha.9，F-TOUCH-REPLAY。[变更](../changes/20261223-x7p-turn-reverse.md) · [机制](../ARCHITECTURE.md#阅读跨刷新短按) · [上版实机记录](20261223-x7p-turn-tap.md#同机连续翻页实测)

## 主机回归

在旧代码上按第 61 次触摸的相对时序复现，首次轮询时等待抬起的断言失败。改动后完整运行 `python3 tests/run.py` 通过，包含阅读控制器、诊断解码及两组显示模拟 53/53、30/30。补入同毫秒和时钟回绕用例后单独重跑 `python3 tests/touch_trace.py` 通过。原始日志未记录正文坐标，以下均使用合成正文点与模拟显示。

- [控制器](../../../tests/mogo/replay_cases.h)按两个方向分别滑动翻一页。在输入截止点前 21 毫秒按下反向翻页区，截止后 9 毫秒首次处理，截止后 154 毫秒抬起。松手前仅滑动生效，松手后恰好翻回原章节和偏移，500 毫秒后再次处理无额外翻页。
- [章节边界](../../../tests/mogo/reader_engine_cases.h)从后一章首页滑到前一章末页，跨刷新反向短按返回原章首页。原有同向跨章测试通过。
- 同向和反向分别检查 25 像素移出折返、越界、499 与 500 毫秒、抬手延迟 301 毫秒、清空、失败帧、新整帧、触摸锁、按键抢占、溢出、后续触摸和已排队的抬起。
- [模拟触摸队列](../../../tests/mogo/touch_trace_cases.c)与[解码断言](../../../tests/touch_trace.py)验证反向按下在目标不可用时取消，截止点同毫秒抬手不能换向，时钟回绕后晚 1 毫秒抬手仍可换向。新解码器复查上版实机日志得到 89 次阅读触摸、88 次成功、第 61 次 batch_reverse，旧日志未填充 press_dir。

## 工程包

沿用同机局域网通道和 TAB_TRACE、TOUCH_TRACE、TURN_TRACE。七镜像检查通过，与 turn-tap 包相比仅 ER_IROM1.bin 和清单变化，SDK 证书文件与构建前一致。分别使用本机配套记录和 turn-tap 基准包执行 `./flash.command` 预检通过，未打开串口。

- `x7p-turn-reverse-0.1.1-alpha.9-engineering.zip` 的 SHA-256 为 `87bef9e998d3ceabf633b193d7d106eff1d2c9d2a4ab64beed608e10addd85d7`。
- 主程序 3656796 字节，SHA-256 为 `6bdbebd389c797ac8a626aea1162cd2b1f513cd60547f8c24f2fbab0eaa58411`。

尚未刷入本版。实机需复查快速换向、跨章往返和停手后的页数，特别检查换向时 press_dir 与 window_dir 相反、direction 与 press_dir 相同且仅有一次成功提交。主机回归不能推算实机漏点率。
