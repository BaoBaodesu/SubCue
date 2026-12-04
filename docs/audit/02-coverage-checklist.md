# 审查覆盖清单

> 按用户任务清单（T1–T12）、A 线系统排查方法（M1–M9）与 B 线体验维度（U1–U8）完整记录已检查、未检查与不适用项及具体检查动作。

## 一、运行环境与实测基线

- **操作系统与显示**：Windows x64，桌面缩放 175%（主窗口逻辑尺寸 `1440×900` 物理呈现 `2544×1639`，最小窗口逻辑 `860×560` 物理呈现 `1529×1044`）。
- **可执行文件**：`out/build/windows-release-cuda/SubCue.exe`（2026-11-29 09:04 构建，晚于全部源码修改时间 `09:03:55`）、`SubCueRoughCutXml.exe`。
- **数据隔离**：全部 GUI 与 CLI 实测均通过环境变量重定向 `APPDATA` / `LOCALAPPDATA` 到临时目录（测后已清理），未触碰真实用户配置、凭据或工程数据。
- **自动化测试基线**：`ctest --preset windows-release-cuda --output-on-failure` — **42/42 通过**（0 失败，总耗时 165.18s，其中 `SubCueEditorIntegrationTests` 耗时 107.07s）。
- **实时观察记录**：捕获 4 轮共 30+ 张实机截图、UI Automation 控件树交互结果、10 秒空闲 CPU/内存采样、`QT_FORCE_STDERR_LOGGING=1` 运行时日志。

## 二、按用户任务的双线覆盖总表

| 任务编号 | 用户任务 | A 线系统检查 | B 线体验检查 | 检查方式与说明 |
| --- | --- | --- | --- | --- |
| T1 | 字幕工作区导入音视频与文稿/SRT | 已检查 | 已检查 | 实机导入音频、检查文件对话框/波形/状态栏；走读 `importFiles`/`validateImportFiles`/`SrtParser`；发现 A-11、A-13。 |
| T2 | 自动打轴与预检 | 已检查 | 已检查 | 实机触发空状态自动打轴预检横幅与弹窗；走读 `startAlignmentRun` 与预检结构；发现 B-04（真机 GPU ASR 模型端到端打轴未跑，见无法验证项）。 |
| T3 | 字幕播放、帧步进、时间轴拖拽与人工修轴 | 已检查 | 已检查 | 实机验证 `monitorSeek` 点击后步进绑定正常（排除了误判）；走读 `nudgeCurrentStart`/`End`、`applyCueEdit`；发现 A-08。 |
| T4 | 字幕样式调整与 SRT/ASS 导出 | 已检查 | 已检查 | 走读 `applySubtitleStyle`、`AssWriter`、`SrtWriter`、`SettingsWindow` 默认值页；发现 A-05、A-06、B-11。 |
| T5 | 统一工程新建、保存、另存、备份与恢复 | 已检查 | 已检查 | 实机验证启动新建、工程菜单、关闭流程；走读 `ProjectSession` 全流程；发现 A-04、A-16、B-02、B-09。 |
| T6 | 快配（QuickVoicePanel）文本输入、试听、版本比较与生成 | 已检查 | 已检查 | 实机输入文本、点开“比较版本…”下拉框、测试静音按钮；走读 `QuickVoicePanel.qml` 与 `VoiceStudioController`；发现 A-01、A-02、A-14、B-03、B-08、B-12。 |
| T7 | 工程配音（VoiceWorkspace）文稿编辑、音色分配、编排与导出 | 已检查 | 已检查 | 实机进入工程配音、打开“添加文稿”与“音色分配”、缩放至 `860×560`；走读 `VoiceWorkspace.qml`、`VoiceAudio`、`AudioPreviewController`、`TtsTaskController`；发现 A-09、A-10、B-05、B-06、B-08、B-12、B-14、B-16。 |
| T8 | 声音包创建与管理（VoiceCreation / VoicePackage / VoiceLibrary） | 已检查 | 已检查 | 实机打开“创建声音包”弹窗检查截断与表单；走读 `VoiceCreationPanel`、`VoicePackagePanel`、`VoiceLibraryDialog`；发现 B-06、B-14（未实测真实本地模型音频克隆推理）。 |
| T9 | 自动粗剪导入旁白、分析、复核与 XML/WAV 导出 | 已检查 | 已检查 | 实机切换粗剪工作区与 `860×560` 窄屏、实测 `SubCueRoughCutXml.exe` CLI 参数校验；走读 `RoughCutController`、`XmemlExporter`；发现 A-07、B-10、B-16（未实测真实长旁白完整粗剪分析与 Premiere 导入）。 |
| T10 | 模型服务与云端账号/密钥配置 | 已检查 | 已检查 | 实机打开设置“模型服务”与“添加供应商”弹窗；走读 `CloudConfigStore`、`CloudSettingsController`、`CloudSettingsPanel`；发现 A-12、B-01、B-06、B-07、B-10、B-13（未实测真实云端 API 联网请求）。 |
| T11 | 全局设置、新工程默认值与存储清理 | 已检查 | 已检查 | 实机遍历设置全部 5 个分类；走读 `SettingsWindow.qml`、`StorageCleaner`、`AppController::saveSettings`；发现 A-03、A-15、B-11、B-12、B-13。 |
| T12 | 多工作区切换、快捷键、窄屏适配与安全退出 | 已检查 | 已检查 | 实机测试三工作区切换、`860×560` 最小窗口、菜单展开下 `WM_CLOSE`；走读 `AppRouter.qml`、`WorkspaceRouter`、`NativeTheme`；发现 A-04、A-14、A-16、B-02、B-05、B-15。 |

## 三、A 线系统排查方法覆盖明细（M1–M9）

| 方法 | 状态 | 检查内容与结果 |
| --- | --- | --- |
| M1 功能正确性 | 已检查 | 实机验证三工作区入口、`SubCueRoughCutXml.exe` CLI、快配文本与版本比较弹窗、音频播放滑块绑定、静音按钮状态；代码核查 ASS/SRT 导出、云端确认信号、音色校验、帧率选择；发现 A-01、A-02、A-05、A-06、A-07、A-09、A-10、A-13。 |
| M2 异常输入 | 已检查 | 实机测试空状态提交（空媒体/空文稿自动打轴、快配空音色）、含 emoji 🎉 与 `<tag>`/`{花括号}` 文本、CLI 缺参/非法参数；代码核查非 6 位颜色名、SRT 含空行多行文本、短于 250ms/无媒体字幕微调、非法 UTF-8 与损坏媒体拦截；发现 A-05、A-06、A-08。 |
| M3 状态与数据 | 已检查 | 走读 `ProjectSession` 保存/另存/备份/恢复/崩溃暂存、`VoiceStudioController` 撤销栈与快照、`RoughCutController::loadMedia` 与 `CloudConfigStore::initialize`；实机验证全新安装 `connections.sqlite` 初始状态；发现 A-07、A-12、A-14、A-15。 |
| M4 时序与并发 | 已检查 | 核查 `InferenceManager` GPU 互斥队列、`TtsTaskController`/`AppController`/`RoughCutController` 后台线程生命周期与取消标志、`ProjectSession` `saveWaitTimer_` 与 `aboutToChange`；发现 A-15（`globalInstance()` 未受控）、A-16（菜单打开阻塞关闭）；其余并发/取消测试已在 CTest 42/42 通过。 |
| M5 错误处理 | 已检查 | 实机验证空状态预检错误、离线配置错误、CLI 返回码；走读全部 `catch (...)` 块（发现异常均转化为用户可读中文错误，未见静默吞掉）；但发现文件日志系统完全未接通导致所有错误仅进调试输出（A-03）。磁盘满与真实断网未做硬件级注入（见无法验证项）。 |
| M6 性能与资源 | 已检查 | 实测空闲 10 秒 CPU/内存（248 MiB WS，8s 空闲耗 0.594s CPU ≈ 7.4% 单核）与启动主线程卡顿（`ui_event_delay_ms= 872–1149ms`）；核查 250ms 全局轮询定时器与媒体导入 3 次同步 `MediaProbe`；CTest `SubCueEditorIntegrationTests` 已跑完 50 轮媒体开关内存回归；未实测 1 小时以上超长媒体（见无法验证项）。 |
| M7 环境兼容 | 已检查 | 实测 Windows 175% DPI 缩放下的默认尺寸（`1440×900`）与最小尺寸（`860×560`）；核查 `NativeTheme` Win10/Win11 DWM 适配；单一深色主题、仅简体中文（浅色主题与非 Windows 平台不适用）。 |
| M8 代码线索反推 | 已检查 | 全仓检索 `TODO`/`FIXME`/`HACK`/`catch`/`Timer`/`Animation`/`credentialReference`/`qInstallMessageHandler`；顺藤摸瓜发现并验证了 A-03、A-04、A-09、A-17、B-15，并用实机运行否定了两项误判。 |
| M9 运行时信号 | 已检查 | 启用 `QT_FORCE_STDERR_LOGGING=1` 与 warning/critical/`subcue.*` 日志捕获全流程输出，记录到反复出现的 `subcue: ui_event_delay_ms= 872~1149`（A-04）及加载音频即报 `subcue.playback: Audio underrun`（A-13）；未观察到 QML `ReferenceError`/`TypeError` 或绑定循环报错。 |

## 四、B 线体验检查维度覆盖明细（U1–U8）

| 维度 | 状态 | 检查内容与结果 |
| --- | --- | --- |
| U1 信息架构与布局 | 已检查 | 遍历三工作区 + 快配/工程配音双 Tab + 设置 5 分类；发现快配与工程配音入口重复、工程配音 3 个“添加文稿”和 2 套引擎选择、窄屏 `< 900px` 检查区静默消失、“模型服务”三态 Tab 藏匿、右栏底部按钮截断（B-05、B-06、B-07）。 |
| U2 操作流程 | 已检查 | 走查字幕导入→打轴→修轴→导出、快配输入→选音色→生成→比较、云端添加账号全路径；发现预检横幅多点一步（B-04）、设置入口默认未落在第一项（B-13）、快配缺音色无直达引导（B-03）。 |
| U3 状态呈现 | 已检查 | 检查空状态、加载中、禁用态、错误态；发现 `SubMenu` 禁用项与启用项同色（B-02）、快配无音色空框与静默禁用（B-03）、版本比较无空状态（B-12）、存储扫描缺进度指示器（B-12）、工程配音状态栏前导圆点（B-12）。 |
| U4 错误提示 | 已检查 | 实测触发字幕预检失败；发现 `SubtitleWorkspace.qml:746` 字段名错误导致永远只显示泛化提示（B-04）；核查设置保存失败与工程保存失败提示逻辑（其余 C++ 错误文案普遍清楚具体，说明了原因与下一步）。 |
| U5 键盘与焦点 | 已检查 | 检查 `F1` 快捷键帮助、`F6` 区域循环、文本输入屏蔽单键快捷键、模态对话框隔离；发现模态弹窗打开时底层控件在 UIA 中仍可触发（B-08）、快配 `F6` 漏焦点（B-08）、菜单不显示快捷键（B-02）。 |
| U6 一致性 | 已检查 | 横向对比三工作区顶栏、菜单箭头、按钮风格、弹窗按钮、字幕样式术语；发现 `模型服务 ▾` 位置漂移（B-10）、顶栏重复“未命名工程”（B-09）、样式术语/上限不一（B-11）、裸 `TextArea` 与巨型 Basic `DialogButtonBox` 割裂（B-14）。 |
| U7 动效与过渡 | 已检查 | 遍历出现/消失、展开/收起、工作区切换、hover/press、loading 状态；全应用几乎完全缺失平滑过渡动效，且仅有的 3 处无限循环加载动画与 `BusyIndicator` 均未读取系统“减少动态效果”设置（B-15）。 |
| U8 窗口与主题 | 已检查 | 实测 `1440×900` 与最小 `860×560`（175% DPI），检查深色主题对比度与遮挡；发现快配 `TabBar` 选中态明暗反转与无边界 `TextArea`（B-03）、`CloudSettingsPanel` 弹窗左上角遮挡与溢出（B-01）、`VoiceCreationPanel` 底部按钮截断（B-06）；未支持浅色主题（不适用）。 |
