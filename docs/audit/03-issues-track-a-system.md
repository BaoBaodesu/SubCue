# A 线问题清单：系统问题

> 按优先级（P0 → P1 → P2）排序。P0/P1 逐条详述，P2 合并简表。每条明确标注证据等级（已复现 / 代码推断 / 待验证）。

## 一、P0 问题（核心流程不可用 / 数据损坏 / 崩溃）

### A-01 快配云端配音确认弹窗绑定错信号源，导致云端生成永远无法确认派发

- **所属线**：A 系统
- **类别**：功能缺陷
- **优先级**：P0
- **证据等级与证据**：代码推断 — `src/app/qml/QuickVoicePanel.qml:91-102`、`149-161`；`src/app/voice_studio_controller.cpp:1480-1485`；对比正常实现 `src/app/qml/VoiceWorkspace.qml:1107-1110`。（因无有效云端 API Key / Workspace，未做实网端到端触发。）
- **当前行为**：在“AI 配音 → 快配”选择云端模型并点击“生成配音”后，前端调用 `controller.prepareFlash(...)`。`prepareFlash` 异步准备完成后在 `voice_studio_controller.cpp:1484` 发出 `panel.controller.changed()` 信号。但 `QuickVoicePanel.qml:94-95` 将 `cloudConfirmation.open()` 错误地写在了 `Connections { target: panel.packages; function onChanged() }` 中，而 `panel.packages` 在整个准备期间不会发生变化，导致确认弹窗永远不弹出。
- **期望行为**：`controller.prepareFlash()` 准备完成发出 `changed()` 后，应立即弹出 `cloudConfirmation` 费用确认弹窗，让用户核对预算并确认发送。
- **对用户的影响**：用户在快配界面使用云端模型点击“生成配音”后界面无弹窗卡死在“已准备待发送文本”，无法完成云端配音核心流程。
- **可能的根因位置**：`src/app/qml/QuickVoicePanel.qml:91-102`（与 `149-161` 的 `target: panel.controller` 错位）。
- **建议方向**：将 `if (panel.visible && panel.engineKey === "cloud" && !panel.controller.modifying && panel.controller.flashPreview.rows !== undefined && !cloudConfirmation.visible) cloudConfirmation.open()` 移入 `Connections { target: panel.controller }` 的 `onChanged()` 处理器中（与 `VoiceWorkspace.qml:1107-1110` 保持一致）。
- **验收标准**：在快配模式绑定有效云端模型和音色后点击“生成配音”，`prepareFlash` 完成后 1 秒内自动弹出“确认云端生成”弹窗并列出待发送句数；添加回归测试覆盖该信号路径。

---

### A-02 快配“比较配音版本”句子下拉框因 `SubComboBox` 不兼容 `QAbstractListModel` 而永远空白

- **所属线**：A 系统
- **类别**：功能缺陷
- **优先级**：P0
- **证据等级与证据**：已复现 — 实机运行 `SubCue.exe`，进入“AI 配音 → 快配”，在文稿区输入两句文本（“第一句测试配音。第二句测试配音。”），失焦后点击“比较版本…”，观察到顶部句子选择 `SubComboBox` 显示完全空白；展开下拉框后列表项数量为 0 且显示空白（见实机截图 `03c_voice_quick_versions_dialog.png`、`03d_voice_quick_versions_combo_open.png`，UIA `VERSIONS_COMBO_ITEMS_COUNT: 0`）。根因位于 `src/app/qml/QuickVoicePanel.qml:190-196` 与 `src/app/qml/SubComboBox.qml:67-80`。
- **当前行为**：`QuickVoicePanel.qml:193-194` 将 C++ 多角色模型 `QAbstractListModel`（`panel.controller`，即 `VoiceStudioController`）直接赋给 `SubComboBox.model` 并设置 `textRole: "body"`。但 `SubComboBox.qml:74-75` 的 delegate 仅读取 `modelData[control.textRole]`，在 Qt Quick 中多角色 `QAbstractListModel` 委托上下文不提供 `modelData` 对象，导致所有条目文本求值为 `undefined`/空。
- **期望行为**：打开“比较配音版本”弹窗时，句子下拉框清晰展示每一句正文，展开可切换任意句子并加载对应候选列表。
- **对用户的影响**：快配用户无法按句切换、试听或采用历史候选版本，版本比较功能形同虚设。
- **可能的根因位置**：`src/app/qml/SubComboBox.qml:67-80`（delegate 仅支持 JS 数组/单角色 `modelData`，未兼容 `QAbstractListModel` 的 `model[control.textRole]`）。
- **建议方向**：在 `SubComboBox.qml` 的 `delegate` 中兼容 `model` 与 `modelData`（优先使用 `control.textRole` 对应的 `model[control.textRole]` 或 `required property var model`，回退到 `modelData`），同时为 `versions` 弹窗的候选 `ListView` 补充空状态提示。
- **验收标准**：在快配输入 2 句以上文本并打开“比较配音版本”，下拉框显示第 1 句正文，展开列出全部句子，切换第 2 句后 `controller.selectedId` 更新为第 2 句 ID 并刷新候选列表。

## 二、P1 问题（高频错误 / 明显损耗 / 关键能力缺失）

### A-03 运行时文件日志未初始化，`%APPDATA%\SubCue\logs\app.log` 永不生成

- **所属线**：A 系统
- **类别**：健壮性
- **优先级**：P1
- **证据等级与证据**：已复现 — 在隔离 `APPDATA` 下多次启动并完整操作 `SubCue.exe` 后检查 `%APPDATA%\SubCue\`，仅生成 `settings.json`、`connections.sqlite`、`voices.sqlite`、`quick-voice/draft.subcue-project`，不存在 `logs/` 目录或 `app.log`。代码检索全仓 `src/` 无任何 `qInstallMessageHandler` 调用（`src/app/main.cpp`、`src/core/common/logging.cpp`），而 `README.md:207` 明确声明“日志在 `%APPDATA%\SubCue\logs\app.log`”，`src/core/settings/storage_cleaner.cpp:179-180` 也将其列为清理项。
- **当前行为**：GUI 子系统进程的所有 `qCInfo` / `qCWarning`（包括启动版本信息、`ui_event_delay_ms` 卡顿告警、WASAPI 音频欠载告警、DWM 失败等）仅输出到 Windows `OutputDebugString`，永不落盘。
- **期望行为**：启动早期安装 Qt 消息处理器，将运行日志按滚动大小写入 `%APPDATA%\SubCue\logs\app.log`（且遵守脱敏约束不落盘 API Key）。
- **对用户的影响**：发生崩溃、推理失败、音频卡顿或云端报错时，用户按 README 找不到日志文件，无法提供排障证据。
- **可能的根因位置**：`src/app/main.cpp` 与 `src/core/common/logging.cpp`。
- **建议方向**：在 `src/core/common/logging.cpp` 增加带大小轮转（如 5 MiB × 3 份）和线程安全互斥锁的 `installFileLogging()`，在 `main.cpp` 创建 `QGuiApplication` 后尽早调用。
- **验收标准**：正常启动并退出 `SubCue.exe` 后，`%APPDATA%\SubCue\logs\app.log` 存在且包含启动版本号、构建时间与运行期 warning 记录；`StorageCleaner` 能扫描并安全清理该目录。

---

### A-04 启动时主线程阻塞约 0.87–1.15 秒，且完全空闲状态下持续消耗 ~7.4% 单核 CPU

- **所属线**：A 系统
- **类别**：性能
- **优先级**：P1
- **证据等级与证据**：已复现 — 4 轮独立实机启动均在 stderr 稳定捕获 `subcue: ui_event_delay_ms= 1149 / 969 / 965 / 1007 / 872`（主线程单次阻塞近 1 秒）；另测纯空闲 10 秒资源占用：`T+2s CPU=1.594s (WS 248.4 MiB)` → `T+5s CPU=1.844s` → `T+10s CPU=2.188s (WS 241.8 MiB)`，完全无操作 8 秒内耗费 0.594s CPU（持续约 7.4% 单核负载）。代码位置：`src/app/main.cpp:156, 193`、`src/app/qml/AppRouter.qml:95, 639-677`。
- **当前行为**：（1）`AppRouter.qml` 启动即通过 `StackLayout` 一次性同步实例化字幕、粗剪、快配、工程配音 4 套大型 QML 视图，导致启动即阻塞主线程 ~1s；（2）`AppRouter.qml:95` 启动永久 250ms 周期 `Timer`（`running: !appWindow.allowClose`），即使项目完全空闲且无未提交草稿，每秒 4 次遍历 JS 调用 `voiceWorkspace.recoveryFields()`、`subtitleWorkspace.recoveryFields()` 并跨 QML/C++ 构造 `QVariantMap` / `QJsonObject`。
- **期望行为**：启动主线程阻塞显著低于 250ms 告警阈值；空闲状态下应用 CPU 占用趋近于 0%。
- **对用户的影响**：启动瞬间窗口卡顿感明显；长时间后台常驻时无故发热、耗电并增加笔记本风扇噪音。
- **可能的根因位置**：`src/app/qml/AppRouter.qml:86-95, 633-678`。
- **建议方向**：将 `collectRecoveryDrafts()` 改为事件驱动（仅在 `draftChanged`/`draftDirty` 变化或编辑文本防抖时触发，或在 `running` 条件绑定为 `subtitleWorkspace.draftChanged || voiceWorkspace.draftDirty`）；非默认工作区可考虑 `Loader` 延迟实例化（需确保会话恢复与测试兼容）。
- **验收标准**：冷启动日志不再触发 `ui_event_delay_ms` 告警；窗口打开后静置 30 秒，进程增量 CPU 时间小于 0.2 秒（< 1% 单核）。

---

### A-05 ASS 字幕导出将非 6 位十六进制颜色静默篡改为白色，且文本中的 `{...}` 未转义会被播放器隐藏

- **所属线**：A 系统
- **类别**：数据 / 功能缺陷
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/app_controller.cpp:280-281` 使用 `QColor(str).isValid()` 放行样式颜色，而 `src/core/subtitle/ass_writer.cpp:11-17` 仅剥离 `#` 并判断 `value.size() != 6` 即强制回退 `"FFFFFF"`；同时 `src/core/subtitle/ass_writer.cpp:65-69` 直接拼接 `subtitle.text` 未转义花括号。
- **当前行为**：用户在“工程字幕样式”输入合法 CSS 颜色（如 `"black"`、`"yellow"`、`"#fff"`、`"#ff000000"`）时，校验通过且监视器预览生效，但导出 ASS 时非 6 字符颜色全被静默写成白色 `&H00FFFFFF`（黑色描边变白边），6 字符颜色名如 `"orange"` 更会被拼成非法 ASS 颜色 `&H00geanor`；此外字幕正文若含 `{注释}`，ASS 播放器会将其解析为特效标签而整段隐藏。
- **期望行为**：所有 `QColor` 合法颜色在导出 ASS 前规范化为标准 6 位十六进制 RGB（`RRGGBB`），描边与预览一致；ASS 正文中的 `{` / `}` 经安全转义避免被误作 override tag。
- **对用户的影响**：预览看到的字幕颜色与最终压制/导入剪辑软件的 ASS 效果完全不符，且含花括号的字幕内容在成品视频中神秘消失。
- **可能的根因位置**：`src/core/subtitle/ass_writer.cpp:11-17, 65-69`。
- **建议方向**：在 `assColor()` 中使用 `QColor` 解析并输出 `BBGGRR`（无效时按参数默认色回退，而非一律白色）；在 `AssWriter::build()` 对正文中的 `{`/`}` 做转义处理并补充单元测试。
- **验收标准**：使用 `"black"`、`"#f00"`、`"#ff00ff00"` 与 `"orange"` 设置字体/描边色并导出 ASS，生成颜色代码与 `QColor` RGB 分量严格一致；正文含 `{笑声}` 时导出 ASS 文本在播放器中完整可见。

---

### A-06 含空行的多行字幕导出为 SRT 时破坏文件块结构，无法被自身重新导入

- **所属线**：A 系统
- **类别**：数据 / 功能缺陷
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/app_controller.cpp:1692-1694` 仅对字幕首尾 `.trimmed()` 允许中间存在 `\n\n`；`src/core/subtitle/srt_writer.cpp:15-20` 直接输出原始 `subtitle.text`；`src/core/subtitle/srt_parser.cpp:62-80` 按 `\n\s*\n` 切分块。
- **当前行为**：若用户在字幕编辑框用 `Shift+Enter` 连续敲出空行（例如 `"第一行\n\n第二行"`），导出 SRT 后该条字幕被 `\n\n` 截断成两块，后半段缺失序号与时间轴；将该 SRT 重新导入 SubCue 会直接报错“第 N 个字幕块缺少有效时间行”，外部播放器也会丢弃后半行。
- **期望行为**：导出 SRT 时将字幕内部连续空行折叠为单换行（或保存编辑时规范化），确保每条导出 SRT 块符合标准并可无损往返重导。
- **对用户的影响**：用户辛苦打轴导出的 SRT 文件格式损坏，在 Premiere/剪映/播放器中漏字或无法重新打开。
- **可能的根因位置**：`src/core/subtitle/srt_writer.cpp:13-19`（及 `src/app/app_controller.cpp:1692`）。
- **建议方向**：在 `SrtWriter::build()` 中将 `\r\n`/`\r` 统一为 `\n` 并将 `(\n\s*){2,}` 折叠为单个 `\n`，在 `SubCueSubtitleProjectTests` 新增含空行字幕的 SRT 往返用例。
- **验收标准**：输入包含内部空行的字幕并导出 SRT，导出文件能被 `SrtParser::parseTimed` 零错误重导且不丢失任何非空文本行。

### A-07 粗剪加载新素材时清空统一工程身份与路径，且非标准视频帧率导致 XML 导出帧率栏空白

- **所属线**：A 系统
- **类别**：数据 / 健壮性
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/rough_cut_controller.cpp:321, 329, 339`、`src/app/project_session.cpp:685-686`、`src/app/qml/RoughCutWorkspace.qml:98`。
- **当前行为**：在已保存的统一工程（`.subcue-project`）中切换到粗剪工作区并加载新媒体时，`RoughCutController::loadMedia` 直接执行 `controller->projectData_ = {};` 和 `controller->projectPath_.clear();`，抹除了 `ProjectSession` 写入的 `projectIdentity` 和工程路径关联；此外若导入的视频流帧率不在固定 8 项下拉列表内（例如 `2997/100`、`15/1`、`120/1`），`RoughCutWorkspace.qml:98` 的 `exportRate.currentIndex` 计算为 `-1`，导致导出 XML 弹窗中的序列帧率下拉框显示为空白。
- **期望行为**：统一工程内粗剪更换素材应保留所属统一工程的身份与路径；若源视频帧率不在预设列表中，导出弹窗应回退到最接近的标准帧率或明确提示用户手动选择有效帧率。
- **对用户的影响**：统一工程内粗剪状态与会话路径产生不一致；使用手机录屏/高帧率/非标准帧率视频的用户在导出 Premiere XML 时面对空白帧率选择器。
- **可能的根因位置**：`src/app/rough_cut_controller.cpp:319-340`、`src/app/qml/RoughCutWorkspace.qml:94-101`。
- **建议方向**：`loadMedia` 重置 `projectData_` 时保留原有的 `projectIdentity`（若处于活动 `ProjectSession` 中则不清空 `projectPath_`）；对非标准 `sequenceFrameRate` 在写入或弹窗打开时自动规范化/给出默认选中项与提示。
- **验收标准**：在已保存统一工程中导入粗剪素材后 `projectIdentity` 仍与会话一致；导入非标准帧率视频并打开 XML 导出弹窗时，帧率下拉框有明确默认选项或校验提示而非空白。

---

### A-08 `nudgeCurrentStart` / `nudgeCurrentEnd` 在无媒体或短/越界导入字幕上触发 `std::clamp` 未定义行为

- **所属线**：A 系统
- **类别**：健壮性
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/app_controller.cpp:1577, 1591`。
- **当前行为**：`nudgeCurrentStart` 计算 `std::clamp(val, qint64{0}, cue.end.microseconds() - 250000)`；`nudgeCurrentEnd` 计算 `std::clamp(val, cue.start.microseconds() + 250000, durationUs_)`。当用户先导入带时间码的 SRT（尚未加载媒体，此时 `durationUs_ == 0`），或导入的 SRT 含短于 250ms 的首条字幕（`cue.end < 250000`），或字幕超出当前媒体时长（`cue.start + 250000 > durationUs_`）时，按帧微调快捷键会令 `std::clamp` 满足 `lo > hi`，属于 C++20 未定义行为（Debug 模式直接触发断言崩溃，Release 下产生非法边界）。
- **期望行为**：在 `lo > hi`（例如无媒体或字幕已超出合法区间）时优雅中止微调并给出明确状态提示，绝不调用非法的 `std::clamp`。
- **对用户的影响**：纯字幕模式编辑导入 SRT 或处理极短字幕时触发快捷键可能崩溃或将时间戳跳变到错误值。
- **可能的根因位置**：`src/app/app_controller.cpp:1567-1593`。
- **建议方向**：在 `nudgeCurrentStart` 与 `nudgeCurrentEnd` 中先校验 `hi >= lo`（无媒体时用 `timelineDurationMs() * 1000` 或显式拒绝并 `setStatus`），并为无媒体/超短字幕边界补充单元测试。
- **验收标准**：在未加载媒体状态下导入含 `00:00:00,000 --> 00:00:00,100` 的 SRT 并连续调用 `nudgeCurrentStart(-1)` / `nudgeCurrentEnd(1)`，Debug 与 Release 构建均不崩溃且字幕时间不被破坏。

---

### A-09 云端配音派发校验残留废弃字段 `credentialReference`，未校验 `cloudAccountId`

- **所属线**：A 系统
- **类别**：数据 / 健壮性
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/tts_task_controller.cpp:110-117` vs `src/app/voice_studio_controller.cpp:1443, 1471`。
- **当前行为**：`voice_studio_controller.cpp:1471` 构造云端任务 `job.billing` 时写入 `cloudAccountId` 而不再写入旧字段 `credentialReference`；但 `tts_task_controller.cpp:115` 在真正派发前仍比对 `binding.value("credentialReference") != job.billing.value("credentialReference")`，既未比对 `cloudAccountId`，又会在加载旧工程中保留了 `credentialReference` 的云音色版本时因 `string != Undefined` 误报“云声音版本与冻结的模型、业务空间或凭据引用不一致，未派发”。
- **期望行为**：派发前校验冻结的 `cloudAccountId` 与云音色绑定一致，且正确兼容或提示迁移旧版云音色记录。
- **对用户的影响**：旧工程打开后可能无法派发云端配音；若用户配置了两个同名 Workspace 的不同百炼账号，派发层缺少账号 ID 二次防线。
- **可能的根因位置**：`src/app/tts_task_controller.cpp:110-117`。
- **建议方向**：将 `tts_task_controller.cpp:115` 的校验更新为比对 `cloudAccountId`（与 `voice_studio_controller.cpp:1443` 保持一致），并在 `SubCueTtsRuntimeTests` / `SubCueCloudConfigTests` 中补充不同账号防串用测试。
- **验收标准**：相同 Workspace 不同 `cloudAccountId` 的任务与音色绑定会被 `TtsTaskController::start` 明确拒绝；同账号有效云音色可正常通过校验。

---

### A-10 试听播放中拖动 `VoicePreviewTransport` 进度条后，`AudioPreviewController::seek()` 暂停设备可能永不恢复出声

- **所属线**：A 系统
- **类别**：功能缺陷
- **优先级**：P1
- **证据等级与证据**：代码推断 — `src/app/audio_preview_controller.cpp:46-51, 127-131` 与 `src/app/qml/VoicePreviewTransport.qml:17`。（需在有已生成音频的配音工程中实机试听复核。）
- **当前行为**：`AudioPreviewController::seek()` 在 `playing_ == true` 时调用 `context_->audioDevice->pause()` 并执行 `playback_.seek(...)`，但未调用 `resume()`；后续 `tick()` 仅在 `const bool priming = playback_.isPriming(); playback_.pump(); if (priming && !playback_.isPriming()) resume();` 时才恢复音频设备。若 `seek` 后 `playback_.isPriming()` 未置为 `true` 或在 `tick()` 前已结束 priming，音频设备将保持暂停态导致无声（而界面仍显示“暂停”按钮和播放态）。另 `play()` 第 114 行打开新文件后未重新同步 `muted_`/`volume_` 增益（是否重置取决于 `PlaybackEngine::open` 内部状态，标为`待验证`）。
- **期望行为**：播放中拖动试听进度条松手后，应从目标位置平滑恢复有声播放；暂停态拖动则保持暂停。
- **对用户的影响**：用户在 AI 配音或音色库试听长句音频时拖动进度条跳转，可能遭遇“进度条在走但完全没声音”或静音失效。
- **可能的根因位置**：`src/app/audio_preview_controller.cpp:46-51, 111-116, 127-131`。
- **建议方向**：在 `AudioPreviewController::seek()` 中，若 `playing_` 为真且 `!playback_.isPriming()` 则立即 `context_->audioDevice->resume()`（否则等待 `tick()` 在退出 priming 时恢复）；在 `play()` 打开后显式调用 `playback_.setOutputGain(muted_ ? 0.0f : float(volume_))`。
- **验收标准**：试听 5 秒以上音频期间多次前后拖动 `VoicePreviewTransport` 进度条，每次松手后均正常恢复音频输出；先静音再切换另一段音频试听仍保持静音。

## 三、P2 问题简表（打磨项与轻度隐患）

| 编号 | 类别 | 证据等级 | 问题现象与位置 | 建议方向 |
| --- | --- | --- | --- | --- |
| A-11 | 性能 | 代码推断 | 字幕导入单个媒体时在 UI 主线程连续同步执行 3 次 `MediaProbe::probe()`（`validateImportFiles` → `importFiles` → `loadMediaPath`，`src/app/app_controller.cpp:879, 935, 400`），慢盘或网络盘下加剧界面卡顿。 | 复用一次探测结果并移入后台线程执行（参考 `RoughCutController::loadMedia`）。 |
| A-12 | 数据 | 已复现 | 全新安装无旧配置时，`CloudConfigStore::initialize()` 仍无条件注入“原 AI 复核账号”（`legacy-review`）并绑定至两项音频复核任务（`src/core/settings/cloud_config_store.cpp:214-215`，实机截图 `05_settings_cloud.png`）。 | 仅当检测到旧版配置字段或旧凭据存在时才创建 `legacy-review` 迁移条目。 |
| A-13 | 功能缺陷 / 信号 | 已复现 | 字幕工作区导入纯音频（`.wav`）时，状态栏仍显示虚假的 `25.000 fps`（`src/app/app_controller.cpp:463, 484`，实机截图 `01_subtitle_after_corrupt_bin.png`）；且刚打开音频尚未点击播放时即输出 `subcue.playback: Audio underrun` 警告日志。 | `hasVideo_` 为 false 时省略 fps 显示（改显示采样率/声道）；在音频设备初始 `pause()` 前避免触发欠载告警。 |
| A-14 | 状态与数据 | 代码推断 | 在“AI 配音”内从“工程配音”切回“快配”时未停止 `voiceAudio` 播放（`src/app/qml/AppRouter.qml:649` 仅判断 `currentIndex === 1` 停止 `quickPanel.audio`），可能出现旧试听继续播放的串音。 | 切 Tab 时对离开侧的音频控制器统一调用 `stop()`。 |
| A-15 | 健壮性 | 代码推断 | `AppController::requestCredentialStatus` 将任务投递至 `QThreadPool::globalInstance()`（`src/app/app_controller.cpp:2089`），未纳入自有线程池与 `shutdown()` 等待；`AppController::shutdown()` 第 2256 行无条件静默覆写 `settings.json`（可能覆盖并发修改）。 | 改用受管的 `backgroundTasks_` 并在 `shutdown()` 等待；仅在设置脏时才保存 `settings.json`。 |
| A-16 | 健壮性 | 已复现 | 顶栏弹出菜单（如 `projectMenu`）处于展开状态时，向主窗口发送系统关闭（`WM_CLOSE`）无响应（实机截图 `14_project_menu.png`、`15_unsaved_close_dialog.png`），需先收起菜单才能退出。 | 在主窗口 `onClosing` 或事件过滤中允许关闭前先收起活动菜单，避免关窗失灵。 |
| A-17 | 健壮性 | 代码推断 | 仓库内保留未使用的旧入口文件 `src/app/qml/Main.qml` 与多处已停用的旧密钥测试/保存存根（`app_controller.cpp:1988, 2073`、`voice_studio_controller.cpp:1397, 1407`），增加维护误改面。 | 确认无外部测试依赖后清理废弃 QML 与存根代码。 |
