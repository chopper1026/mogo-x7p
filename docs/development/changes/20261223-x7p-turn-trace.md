# 20261223-x7p-turn-trace

2026-12-23 +08:00，F-DISPLAY、F-KEYS、F-LAYOUT。工程诊断已接入并刷写，见[实测与边界](../validation/20261223-x7p-turn-trace.md)。

- [输入](../../../src/ui/native/input.c)记录抬起采样、按键判定及回放时刻。[阅读控制器](../../../src/ui/apps/app_home.c)区分同章与跨章、方向和水波纹请求。[阅读引擎](../../../src/mogo/app/reader_engine_view.c)分开记录打开书源、排版、定位、生成页面与图片准备。显示部分复用原有面板相位计时。
- [计时输出](../../../src/ui/native/tab_trace.c)只在工程构建启用。未改变默认翻页、缓存、波形、全刷周期和持久化格式。原书和原始串口数据均不入库。
- 更新[架构](../ARCHITECTURE.md#阅读翻页计时)、[功能表](../FEATURES.md)、入口及分类。[CSV 解码器](../../../tools/tab_trace.py)核对字段和耗时，[回归](../../../tests/tab_trace.py)覆盖时钟回绕、截断和未翻动。
- [构建](../../../project/SConstruct)新增 TURN_TRACE=1，与 RELEASE_SLIM 互斥。不启用调试命令行。保留可复用的工程诊断和回归，默认构建不输出 TURN。GitNexus 停用，未提交或发布。
