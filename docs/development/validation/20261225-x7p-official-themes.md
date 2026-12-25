# X7pro 背景管理与官网组件验证

2026-12-25 +08:00，macOS 主机，X7pro 0.1.1-alpha.9。[变更](../changes/20261225-x7p-official-themes.md) · [天气线路](../ARCHITECTURE.md#天气) · [主题背景](../ARCHITECTURE.md#主题背景)

## 界面对照

[六组原尺寸对照](../assets/20261225-x7p-official-themes/compare.png)中每组左侧是 E4P，右侧是 X7pro。覆盖题头总览、春夏节气、城市建筑、菜单栏总览、内置精选和黑白淡墨。在标准中文的六组 684 × 1216 灰度帧中，逐像素比较均无差异。

[对照程序](../../../tests/mogo/theme_reference.py)从本机 E4P 工作区 8c5334f 的 main/apps/app_components.c 读取几何和页面绘制函数，临时编译到主机。两侧共享 X7pro 的原生画布、文字与图标、状态栏、预览合成、翻译和测试状态。此比较检验页面布局和绘制分支，不覆盖两台设备的底层渲染差异。图中使用官网立春、雾渡等实际图片，安装计数、城市勾选、进度与时钟均为测试数据。

- [英文大字号](../assets/20261225-x7p-official-themes/english.png)检查标题、按钮、标签和翻页。活动节气使用缩写避免重叠。官网图片名称、节气名称和副标题保留原文。
- [关闭、空清单、下载进度与错误](../assets/20261225-x7p-official-themes/states.png)使用同一绘制路径。测试覆盖两种语言和标准、最大系统字号，背景页字号按 E4P 上限缩放。
- [四个主页](../assets/20261225-x7p-official-themes/tabs.png)采用官网立春和雾渡，检查题头渐隐、书脊、状态栏、头像、文字边缘和底栏选中标记。设置页局部切换后题头及底栏抽样点不变。

复测时在工程根目录运行以下命令。默认使用可重复生成的灰阶测试图。可将 MOGO_THEME_SAMPLES 设为本地 GRAY8 文件绝对路径，依次拼接一张 684 × 200 和四张 684 × 104 的原始灰度数据。通过固件的色调曲线与抖动转换为 GRAY4。E4P 参考程序按当前源码区间提取，上游调整行号后需复核。

```sh
mkdir -p outputs/theme-test/{x7p,e4p}
MOGO_SHELF_PREVIEW="$PWD/outputs/theme-test/x7p" python3 tests/mogo/native.py
MOGO_E4P_THEME_REFERENCE=../mogo-e4p MOGO_SHELF_PREVIEW="$PWD/outputs/theme-test/e4p" python3 tests/mogo/native.py
for page in header solar city nav builtin online; do
  cmp "outputs/theme-test/e4p/theme_${page}_zh_0.pgm" "outputs/theme-test/x7p/theme_${page}_zh_0.pgm"
done
```

## 主机回归

`python3 tests/run.py` 通过。覆盖主机控制器、原生字形与 GRAY4、卡会话、网络、升级和两套刷新驱动。两套刷新驱动分别通过 53 项与 30 项。

- [背景用例](../../../tests/mogo/theme_cases.h)覆盖目录、单张下载并应用、整套跳过、部分失败后只补一张、损坏摘要保留旧图、返回取消、滑动和命中、节气解析、跨日切换、重启、旧底栏轮换迁移、USB 接管与恢复、清空和 CRC 损坏。
- [网络回环](../../../tests/mogo/weather_port.c)以临时 HTTPS 证书和本地 HTTP 服务运行。备用线路执行实际非阻塞收包逻辑。检查网关 503、899999 / 900000 ms 边界、备用故障恢复、拒绝备用时钟、路径限制、业务错误、证书错误和取消。另测签名异常、已过期和未来索引、版本回退、跨站目录不一致、篡改对象及天气九景备用同步。

## 官网只读联调

`python3 tests/mogo/official_components.py` 单独执行，主机 TLS 1.2 使用 SDK 自带 CA 和主机名校验。目录、清单、能力、城市及预报由[固件 C 模型](../../../tests/mogo/official_models.c)解析。使用公开 GET，无登录、设备注册、写入、上传或后台变更。测试记录只保留结果。

| 项目 | 官网 HTTPS | 国内 HTTP |
| --- | --- | --- |
| 组件、北京搜索、两日预报 | 通过 | 通过 |
| 自动定位 | 503，CITY_SELECTION_REQUIRED，需手动选城 | 单独请求成功 |
| 题头签名索引、清单及图像摘要 | 节气 24、城市 7 | 节气 24、城市 7 |
| 底栏签名索引、清单及图像摘要 | 黑白淡墨 8 | 黑白淡墨 8 |
| 天气签名索引、清单及图像摘要 | 9 | 9 |

另从官网公开清单的图片路径下载 48 张，检查 SHA-256、长度、PNG 格式、解码及尺寸。主站定位业务错误不触发自动降级，备用定位为独立测试。HTTP 天气有明文风险。线路切换、断网及异常签名通过回环注入验证，线上联调未制造故障。

## 工程包与设备边界

使用 [X7pro 构建流程](../../../tools/build_x7p.sh)交叉编译，单独指定输出目录以保留同版本旧包。`python3 tools/check_x7p.py` 与 ZIP 完整性检查通过。七个 Flash 范围均未超限，资源镜像剩余 418600 B。工程包位于本地忽略目录 `outputs/bg/mogo-x7p-0.1.1-alpha.9-engineering.zip`，SHA-256 为 `357554dfe588a348f56b0c0b742426e77764d06539865ea883c5bcee438616f2`。

未刷机或访问串口。实板需复核原厂网络栈的 HTTPS 与备用线路、TF 拔插和休眠中断、峰值内存、真实触摸命中、首帧、局刷残影和对比度。主机结果仅适用于上述测试条件。

