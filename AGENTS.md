<!-- tidy:start -->
## 项目开发治理

先读取 `.tidy.json` 与 `docs/development/INDEX.md`。提交信息遵守 `docs/development/COMMIT_CONVENTION.md`。
使用 `$tidy` 执行提交前文档/架构/功能检查；GitNexus 是否参与由项目配置决定。
tidy 更新后使用 `$tidy-rebuild` 评估并对齐现有治理；制定或维护自动化发版流程使用 `$tidy-release`。
本次记录放 `docs/development/changes/`；过程材料遵守已确认的可见性，不取消既有忽略边界。
普通计划、设计草稿、图片、过程决策和验收摘要放 `docs/development/` 对应分类；工具固定路径优先，稳定共享文档另按项目政策维护。
GitNexus 计划保留 `docs/plans/*gitnexus-plan*.md` 原路径与正文，tidy 只建索引，不搬迁、改名、复制或用符号链接替代。
本地过程策略与 `gitnexus-work` 的计划入库要求冲突时，先确认可见性与当前提交授权；不强制入库或擅自改变忽略规则。
提交前按规范归类全部实际变化并维护统一入口；仅暂存本任务内容。
现行操作说明与源码/配置对齐；变动涉及多语言、手册或备份边界时同步核对其权威入口。功能实现与验证证据分开维护，局部结果不追认为全量验收。
已配置 document_checks 时，check 同时核对文档引用；语义、测试执行与设备验收仍须各自证据。
每次提交前检查并清理本任务的临时日志、断点、测试入口及调试桩；保留正式日志/回归测试，清理后验证并运行 check --staged。
GitNexus 已停用：tidy 仍执行文档、架构、功能和暂存快照检查，不运行 GitNexus；需要时按项目决定重新启用。
不因治理流程获得 push、历史改写、发布或硬件操作授权。现有规则冲突先询问用户。
<!-- tidy:end -->

## X7pro 日常刷机

用户要求刷机时，同一台已配套的 X7pro 默认用 `./flash.command` 快速刷写，跳过 Flash 备份与整片回读，保留写后校验和自动重启。脚本的默认包是固定路径，刷新版时显式传入本次目标工程包，先用 `--dry-run` 核对串口、通道、版本和摘要。刷完检查启动与 GRAY4 首帧。配套不一致时停止，勿自动改为全片烧录。

### 串口防误复位红线（严禁再犯）

- **严禁直接调用 `serial.Serial(port, baud)`（带 `port` 参数构造打开）**：在 macOS 上直接打开 `/dev/cu.usbmodem*` 会默认拉高 DTR/RTS 触发硬件复位，导致 X7pro 反复重启与墨水屏持续闪屏。
- **严禁在刷机后反复开关串口轮询**：刷机完成后如需检查启动或 GRAY4 首帧，只允许打开串口**最多一次**，且必须按 `tools/dump_epd_screen.py` 的方式先构造未打开实例并显式置 `ser.dtr = False; ser.rts = False` 后再 `ser.open()`；如果无明确排障需要，刷机校验成功重启后不再随意开关串口打扰设备。
