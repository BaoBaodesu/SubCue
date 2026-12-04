# SubCue 全项目 UX 审查报告与可执行改造方案

> **审查范围**：全局框架与设置（`AppRouter`、`ProjectSession`、`SettingsWindow`、`CloudSettingsPanel`、共享控件）、字幕编辑（`SubtitleWorkspace`）、自动粗剪（`RoughCutWorkspace`）、AI 配音（`VoiceWorkspace`、`QuickVoicePanel`、`VoiceCreationPanel`、`VoicePackagePanel`、`VoiceLibraryDialog`、`TtsTasksDialog`）。  
> **审查原则**：所有问题均基于当前仓库源码逐行核验，附带精确文件路径与行号证据；严格遵守“本阶段只审查与设计，不修改项目代码”，且尊重 `docs/UnifiedExperienceValidation.md` 已确立的统一体验基线与 `AGENTS.md` 中的资源生命周期/打包约束。

---

## 一、项目理解与核心用户画像

SubCue 是面向 Windows 的本地音视频后期生产工具，采用 C++20 + Qt 6 / QML + FFmpeg + 独立 Python CUDA 推理进程架构，提供三个生产工作区并共用统一工程（`.subcue-project`）与全局设置：

- **核心用户画像**：自媒体/知识类/播客/教程创作者及后期剪辑师（高频使用键盘与鼠标混合操作，常在 13–15 寸 125%–150% DPI 笔记本或双屏桌面端长时间连续校对）。
- **主要工作流与高频操作**：
  1. **字幕编辑**：拖入视频/音频 + TXT/SRT 文案 → 一键自动打轴（ASR + 词级对齐）→ 筛选/跳转待确认与重叠字幕 → 播放/逐帧/微调边界/切分/修改正文 → 样式调整 → 导出 SRT/ASS。
  2. **自动粗剪**：导入完整旁白 WAV + 可选 TXT/DOCX 文案 → 启动分析（VAD + ASR + 重录检测）→ 逐条复核 `REVIEW` / `CUT` 片段、试听原片与粗剪线、按需跑 AI 复核/辅助识别 → 键盘快速决策（`1/2/3/0`）→ 导出 Premiere Pro FCP7/xmeml XML 或 WAV。
  3. **AI 配音**：快速试配（快配）或工程化长文配音（导入分句 → 选择/创建/复刻音色 → 单句/批量补齐生成 → 试听对比候选 → 修正朗读/语速/停顿/增益/裁切 → 导出整轨或逐句 WAV）。
- **总体体验评估**：底层工程质量扎实（非破坏性粗剪、独立推理进程、GPU 门禁、草稿恢复机制完备），但**上层交互存在明显的“实现泄漏”与“跨模块割裂”**——共发现 **10 项 P0 级阻断/丢稿/死功能问题**、**19 项 P1 级严重流程摩擦与一致性断裂**、**10 项 P2 级术语与微交互问题**。

## 二、核心用户流程全景与跨区一致性诊断

从用户跨模块完成任务的端到端视角，全项目存在五类结构性体验断层：

| 维度 | 字幕编辑 (`SubtitleWorkspace`) | 自动粗剪 (`RoughCutWorkspace`) | AI 配音 (`VoiceWorkspace` / `QuickVoicePanel`) | 一致性诊断 |
| :--- | :--- | :--- | :--- | :--- |
| **文件菜单与快捷键** | `文件` 菜单重复显示两遍快捷键（`Ctrl+N    Ctrl+N`）；独有 `关于` 入口 | 同左重复显示两遍快捷键；无 `关于`；非文件动作（撤销/AI/布局）塞在 `文件` 里 | 无重复显示，但 `导出音频…` 未绑 `exportAction`；无 `设置`/`关于`/`导入` | **严重不一致**：三套文件菜单结构与入口各异 |
| **错误与任务反馈** | 缺 Key / 打轴失败 / 重叠拦截藏在 24px 灰字状态栏或已关闭的 `draftError` | 缺 Key / 分析 / AI / 辅助识别失败全落入 24px 灰字状态栏；辅助识别吞错报完成 | 有 `readiness` 条，但失败句不显示原因、云端拒发落状态栏、完成文案与自动采用矛盾 | **反馈层级倒置**：严重错误太微弱，正常打开工程反而弹阻塞模态框 |
| **导出完成反馈** | 走 `AppRouter.showResult()`，带 `打开文件夹` 与 `重试` | 同左（但 WAV 失败重试跳错 XML 弹窗） | **未接入** `showResult()`，仅状态栏闪纯文本，无 `打开文件夹` | **跨区割裂**：同是产出文件，配音找不到输出目录 |
| **撤销/重做与保护** | 无可见按钮；换媒体无提示清字幕与撤销栈；打轴完不清旧撤销栈 | 辅助识别绕过撤销栈；导入文案误弹未保存框 | `Esc` 键框内保存/框外丢稿；`QuickVoicePanel` 逐字写撤销栈且无快捷键 | **安全感不足**：该保护的没保护，不该打断的乱弹窗 |
| **窄屏与空态引导** | `<1280px` 自动折左栏且无可见展开按钮 | 同左 `<1280px` 折左栏无展开按钮；粗剪线无空态 | `QuickVoicePanel` 无空音色引导与快捷键；0 句时右/底空面板占空间 | **笔记本高频场景受损**（1080p@150% DPI 逻辑宽仅 1280px） |

## 三、UX 问题清单（按 P0 / P1 / P2 分类）

### 3.1 P0 级问题（阻断流程 / 数据丢失风险 / 核心功能不可达）

#### `P0-01` 百炼账号级 `业务空间` 被 Qwen-TTS 状态与测试忽略，形成无解配置死胡同
- **所在页面或功能**：全局设置 → `AI 服务`（`CloudSettingsPanel.qml`、`CloudSettingsController`）
- **具体复现方式**：`AI 服务 → 账号` 新增北京百炼账号并填 API Key 与 `业务空间`（界面提示“保存后无需为每个模型重复输入”，`CloudSettingsPanel.qml:157-160`）→ 新增 `qwen-audio-3.1-tts-flash` 模型（`workspace` 默认为 `""`）→ 在 `用途绑定` 绑定 `语音合成` 或点 `测试任务能力…`。
- **当前行为**：模型级输入框在 `model.workspace` 为空时被隐藏（`CloudSettingsPanel.qml:211-212`），但 `taskStatus()`（`cloud_settings_controller.cpp:194`）和 `testCapability()`（`223,231,240`）只读 `model.workspace` 不回退 `account.workspace`，持续报错 `"缺少 Workspace · 在模型详情填写"`。
- **对用户造成的影响**：按界面指引完成配置的云端配音用户陷入无法解除的死胡同。
- **推荐解决方案**：在 `CloudSettingsController` 抽离 `effectiveWorkspace(account, model)`（优先非空模型值，回退账号值，与 `requestModels()` 第 293–296 行一致）并用于 `taskStatus()` 与 `testCapability()`；错误文案改为 `"缺少业务空间 · 在账号详情填写"`。
- **涉及的代码模块**：`src/app/cloud_settings_controller.cpp`
- **潜在风险**：核对现有单测中是否断言旧错误文案。
- **验收标准**：仅在账号级填写 `业务空间` 时，`用途绑定` 显示可用且 `测试任务能力` 正常发起请求；模型级留空时不报错。

#### `P0-02` 旧版 `.subcue-roughcut` 跨区编辑后触发保存与转换死锁
- **所在页面或功能**：全局工程管理 / 自动粗剪（`project_session.cpp`、`AppRouter.qml`）
- **具体复现方式**：打开旧 `.subcue-roughcut` 工程 → 在粗剪区修改任意片段决策 → 切到字幕区修改任意内容 → 按 `Ctrl+S` → 再点 `工程 → 转换当前旧工程为统一副本…`。
- **当前行为**：`saveLegacyProject()`（`project_session.cpp:677-685`）因跨区脏态拒绝保存并要求先转统一工程；`转换当前旧工程为统一副本…`（`AppRouter.qml:480-489`）因原模块脏态拒绝转换并要求先保存，点击 `重试` 再次回到失败保存，形成死循环。
- **对用户造成的影响**：跨区编辑的旧工程既无法保存也无法转换，用户被迫丢弃其中一个工作区的成果。
- **推荐解决方案**：允许 `转换当前旧工程为统一副本…` 直接从内存态调用 `ProjectSession::saveProject()` 将三模块当前内存快照原子写入新 `.subcue-project`（无需先落盘旧格式），并在 `saveLegacyProject` 遇跨区脏态时弹窗提供“转为统一工程保存”一键动作。
- **涉及的代码模块**：`src/app/project_session.cpp`、`src/app/qml/AppRouter.qml`
- **潜在风险**：内存态转换需保持与统一保存一致的原子写入与版本/媒体引用校验。
- **验收标准**：打开 `.subcue-roughcut` 并在粗剪+字幕两区同时修改后，可直接一步转换并保存为 `.subcue-project`，重开后两区修改完整保留。

#### `P0-03` 字幕 AI 内容复核建议彻底不可达（`omniSuggestionDialog` 为死代码）且不入撤销栈
- **所在页面或功能**：字幕编辑 → `AI 复核 → 复核字幕内容`（`SubtitleWorkspace.qml`、`app_controller.cpp`）
- **具体复现方式**：完成自动打轴 → 执行 `AI 复核 → 复核字幕内容` → 状态栏提示 `"字幕内容复核完成：N 条建议待确认。"` → 尝试在字幕列表或编辑框中查看并采纳建议。
- **当前行为**：`omniSuggestionDialog`（`SubtitleWorkspace.qml:419-448`）在全仓库无任何调用点；列表行（`1074-1111`）和 `cueEditDialog`（`133-141`）均未读取 `metadata.omniReviewStatus/omniSuggestedText`；且 `accept/ignoreOmniSubtitleSuggestion`（`app_controller.cpp:1125-1147`）直接调 `document_.replaceSubtitle` 绕过撤销栈。
- **对用户造成的影响**：用户消耗云端 Token 与等待时间完成复核后，完全看不到也用不了任何 AI 建议。
- **推荐解决方案**：在字幕列表行显示可点击的 `AI 建议` 徽章直接打开 `omniSuggestionDialog`；在 `cueEditDialog` 内有待确认建议时显示 `查看 AI 建议` 按钮；将 `accept/ignore` 改为按 `cue.id` 通过 `commands_.replaceMany(...)` 提交以支持单步撤销。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`、`src/app/app_controller.cpp`
- **潜在风险**：改用 `cue.id` 替代行号索引，避免筛选/编辑后行号漂移。
- **验收标准**：复核产出建议后，列表出现 `AI 建议` 标记，点击可打开对比框采纳或忽略，且 `Ctrl+Z` 可完整撤销。

#### `P0-04` 拖放或多选导入 `.srt` 静默丢弃全部时间码
- **所在页面或功能**：字幕编辑 → 拖放导入 / 多选导入（`SubtitleWorkspace.qml`、`app_controller.cpp`）
- **具体复现方式**：从资源管理器将带时间码的 `.srt` 直接拖入字幕工作区，或在 `导入素材…` 中同时选中视频 + `.srt`。
- **当前行为**：`srtImportMode` 弹窗仅在单文件对话框（`SubtitleWorkspace.qml:523,534`）触发；`fileDropArea.onDropped`（`1379-1388`）直接调 `editor.importFiles(urls)`，后端 `app_controller.cpp:920-931` 将所有非媒体文件送入 `SrtParser::parseTextOnly`，静默剥离全部时间码。
- **对用户造成的影响**：用户拖入已有字幕校对时时间轴全空、时间码丢失，误以为解析失败。
- **推荐解决方案**：在 `SubtitleWorkspace.qml` 抽离统一入口 `importSelectedUrls(urls)` 供 `mediaDialog`、`scriptDialog`、`fileDropArea` 共用；若包含 `.srt`，先导入其中的媒体文件（如有），再弹出 `srtImportMode` 让用户选择“保留时间码（默认）”或“仅提取文字”。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`
- **潜在风险**：音视频+SRT 混合拖入时仅触发一次未保存确认，避免连弹两次。
- **验收标准**：拖放单个 `.srt` 或视频+`.srt` 均弹出导入模式选择；选默认“保留时间码”后时间轴与字幕列表正确载入时间码。

#### `P0-05` 字幕编辑更换媒体静默清空全部字幕与撤销栈
- **所在页面或功能**：字幕编辑 → 导入/切换媒体（`app_controller.cpp`、`SubtitleWorkspace.qml`）
- **具体复现方式**：在已有字幕的已保存工程（`modified === false`）中，双击左侧 `项目：素材` 中的另一文件或拖入新视频。
- **当前行为**：`loadMediaPath()`（`app_controller.cpp:448-456`）检测路径变化后直接执行 `commands_.clear(); document_.setSubtitles({});`，且 `requestSubtitleLeave`（`SubtitleWorkspace.qml:548-563`）在 `modified === false` 时直接放行，零警告、不可 `Ctrl+Z`。
- **对用户造成的影响**：一次误双击或误拖放即可瞬间销毁全部已校对字幕。
- **推荐解决方案**：当已有媒体非空且 `document_.count() > 0`（非 `relinkMedia` 同素材重定位）时，无论 `modified` 是否为真，均弹出显式确认框：“更换媒体将清空当前 N 条字幕时间轴，是否继续？”并提供取消选项。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`、`src/app/app_controller.cpp`
- **潜在风险**：确保 `relinkMedia`（离线素材重定位）仍保留现有字幕不被拦截。
- **验收标准**：已保存且含字幕的工程中切换不同媒体时必须弹窗确认；取消则字幕完好，确认后才替换；`relinkMedia` 照常保留字幕。

#### `P0-06` AI 配音“字幕关联同步”UI 字段名写错永久不可见，且无字幕时常驻无效按钮
- **所在页面或功能**：AI 配音 → 右侧检查区 → `编排` → `字幕关联`（`VoiceWorkspace.qml`）
- **具体复现方式**：从字幕工作区引用文稿到配音，选中引用句切到右侧 `编排` 页；或在无字幕工程中打开 `编排` 页。
- **当前行为**：`VoiceWorkspace.qml:875` 检查 `controller.selected.subtitleSource`，但第 876–877 行核心控件（`字幕文本`/`字幕时间` 复选框、`预览差异并同步…`）错写为 `!!controller.selected.source`（后端 `voice_studio_controller.cpp:764,791,826` 仅写入 `subtitleSource`），导致永久隐藏；同时第 879 行 `关联另一个字幕…` 无隐藏条件，无字幕工程也一直显示。
- **对用户造成的影响**：字幕-配音联动同步功能在 UI 上彻底不可达；纯配音用户看到无效按钮。
- **推荐解决方案**：将第 876–877 行改为判断 `!!(controller.selected.subtitleSource && controller.selected.subtitleSource.id)`；当 `controller.subtitleChoices().length === 0` 且当前句无 `subtitleSource` 时整体隐藏“字幕关联”区块。
- **涉及的代码模块**：`src/app/qml/VoiceWorkspace.qml`
- **潜在风险**：低；需确保字幕变动后 `subtitleChoices()` 触发视图刷新。
- **验收标准**：引用字幕句在 `编排` 页可正常勾选并点击 `预览差异并同步…`；无字幕工程不显示“字幕关联”区块。

#### `P0-07` AI 配音底部序列误盖“波形未就绪”与假 2 秒宽度，微调停顿后再次打回“未就绪”
- **所在页面或功能**：AI 配音 → 底部 `配音序列` 时间轴（`VoiceWorkspace.qml`、`voice_audio_controller.cpp`）
- **具体复现方式**：生成并自动采用 3 句配音，观察底部序列；或在试听后微调任意句的增益/停顿。
- **当前行为**：后台 `updateWaveforms()` 已算好 256-bin `peaks`，但 `VoiceWorkspace.qml:945` 用 `visible: !wave || peaks.length === 0` 控制“波形未就绪”文案，且第 917 行用 `wave ? ... : 2` 计算宽度。`audio.rows`（`wave`）仅在试听后填充，且每次修改编排都会被 `voice_audio_controller.cpp:62` `rows_.clear()` 清空，导致已画出的波形正中央盖着“波形未就绪”、所有片段缩回假 2 秒宽且点波形跳转失效。
- **对用户造成的影响**：用户误以为音频生成损坏，时间轴比例失真，无法直接点波形定位。
- **推荐解决方案**：第 945 行改为 `visible: peaks.length === 0`；第 917 行优先用 `selectedTake` 的 `(trimEnd - trimStart) / sampleRate`（校验 `sampleRate > 0`）计算真实时长宽度，不依赖 `audio.rows`。
- **涉及的代码模块**：`src/app/qml/VoiceWorkspace.qml`
- **潜在风险**：低。
- **验收标准**：生成采用后无需先试听即按真实时长显示波形且无“波形未就绪”遮挡；微调增益/停顿后波形宽度与显示保持稳定。

#### `P0-08` AI 配音 `Esc` 键行为自相矛盾（框内强制保存，框外静默丢稿）
- **所在页面或功能**：AI 配音 → 文稿正文与检查区编辑（`VoiceWorkspace.qml`、`AppRouter.qml`）
- **具体复现方式**：在 `bodyEditor`/`spokenEditor`/`notesEditor` 修改文字后按 `Esc`；再在框外切换 `目标语言` 后按 `Esc`。
- **当前行为**：界面提示写 `Esc 撤回`（`VoiceWorkspace.qml:655`、`AppRouter.qml:409`），但 `editKey()`（`VoiceWorkspace.qml:315-316`）在按 `Esc` 时调用 `commitPending()` 强制保存；而在框外按 `Esc`（`1270`）直接调 `loadDraft()` 静默丢弃草稿且无法 `Ctrl+Z`。
- **对用户造成的影响**：与明示文案完全相反，造成误保存或不可恢复的误丢稿。
- **推荐解决方案**：统一为明确语义——输入态按 `Esc` 一律**撤回当前未提交草稿**（恢复 `loadDraft()`）并退回列表焦点；失焦/回车/切换句时自动提交入 `QUndoStack`（已提交内容由 `Ctrl+Z` 撤销）。
- **涉及的代码模块**：`src/app/qml/VoiceWorkspace.qml`
- **潜在风险**：中；需同步检查现有 UI 自动化测试是否依赖 `Esc` 自动提交。
- **验收标准**：在任意文本/朗读框修改后按 `Esc` 均撤回未提交改动并恢复原值；按 `Enter` 或失焦提交后可用 `Ctrl+Z` 撤销。

#### `P0-09` `VoiceCreationPanel` 转写仅失焦提交，填完转写后“生成试听”仍禁用
- **所在页面或功能**：AI 配音 → 创建声音包（`VoiceCreationPanel.qml`）
- **具体复现方式**：导入无自动转写结果的参考音频 → 在 `transcript` 文本框输入完整转写文字 → 不点击空白处，直接尝试点击右侧 `生成试听`。
- **当前行为**：`VoiceCreationPanel.qml:149-157` 仅在 `onActiveFocusChanged` 失焦时调 `controller.editTranscript(...)`，导致光标仍在框内时 `controller.canAudition` 恒为 `false`，`生成试听` 持续灰置。
- **对用户造成的影响**：用户填完表单却点不了下一步，误以为卡死或校验失败。
- **推荐解决方案**：为 `transcript` 增加 250ms 防抖 `Timer` 在 `onTextChanged` 时提交 `editTranscript`（仅当文本与模型不同时触发，防止回填循环），失焦及点击按钮前立即 flush。
- **涉及的代码模块**：`src/app/qml/VoiceCreationPanel.qml`
- **潜在风险**：低；注意防抖只针对用户编辑，不因程序回填反复清空预览音频。
- **验收标准**：手动输入转写文字后 300ms 内无需点空白处，`生成试听` 自动解锁可用。

#### `P0-10` 本地配音模式下左侧“应用范围”下拉框为完全失效的假控件
- **所在页面或功能**：AI 配音 → 左侧 `音色分配` 面板（`VoiceWorkspace.qml`）
- **具体复现方式**：选择本地 Qwen/Index/GPT 引擎 → 将左侧 `应用范围`（`voiceScope`）改为 `当前段` 或 `全部未绑定句子` → 点击下方音色版本操作按钮。
- **当前行为**：`voiceScope`（`VoiceWorkspace.qml:532-533`）在本地模式可见，但本地按钮（`593-599`）硬编码 `"selected"`/`"selection"`/`"default"`，完全忽略 `voiceScope`；只有云端 `选用`（`542`）读取它。
- **对用户造成的影响**：用户选择“当前段”却只改了当前句或默认旁白，且本地模式无法按段/按未绑定句批量赋音色。
- **推荐解决方案**：本地与云端统一采用行内直觉操作——保留 `用于当前句` / `设为默认旁白`，将 `用于当前段` / `用于选中句` / `用于全部未绑定句` 收进该行 `更多 ▾` 菜单，移除反直觉的全局 `voiceScope` 两步下拉（或至少在本地模式严格隐藏 `voiceScope` 并在行内 `更多 ▾` 补齐缺失范围）。
- **涉及的代码模块**：`src/app/qml/VoiceWorkspace.qml`
- **潜在风险**：低；如保留 `voiceScope` 给云端测试，则先在本地模式隐藏并给本地补全 `更多 ▾`。
- **验收标准**：本地模式不再出现无效范围下拉框；用户可一步完成“用于当前句 / 设为默认 / 用于当前段 / 用于全部未绑定句”。

### 3.2 P1 级问题（显著摩擦 / 认知过载 / 反馈断裂 / 跨区不一致）

#### `P1-01` 统一工程关闭/新建时连弹最多 3 次未保存确认，且局部放弃与全局保存语义矛盾
- **所在页面或功能**：全局保存/关闭/新建流程（`AppRouter.qml:147-168, 282-303`）
- **具体复现方式**：在统一工程中同时修改字幕、粗剪、配音 → 关闭窗口或按 `Ctrl+N` → 第一个弹窗点 `放弃`。
- **当前行为**：`requestLeaveAll()` 按工作区逐一弹窗；若对字幕点 `放弃`、对粗剪点 `保存`，`sharedProject.saveCurrentProject()` 仍会把字幕修改一起保存。
- **对用户造成的影响**：重复打断用户且违背“放弃”直觉。
- **推荐解决方案**：统一工程模式（`sharedProject.unified`）将 `requestLeaveAll()` 收敛为**单次弹窗**，一次性列出已修改模块（如“当前统一工程有未保存的更改（字幕、粗剪、配音）”），点保存一次存盘，点放弃直接放行。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`
- **潜在风险**：核对依赖 `roughCutUnsavedDialog` objectName 的自动化测试。
- **验收标准**：统一工程三区均脏时关闭窗口只弹 1 次确认框；选保存全部落盘，选放弃立即关闭。

#### `P1-02` `Ctrl+O` 默认过滤器隐藏统一 `.subcue-project` 文件，顶栏与窗口标题缺少工程名
- **所在页面或功能**：全局打开工程 / 窗口标题栏（`AppRouter.qml:15-17, 202-208, 492`）
- **具体复现方式**：新建并保存 `demo.subcue-project` → 在字幕或粗剪工作区按 `Ctrl+O`。
- **当前行为**：默认文件过滤器为 `*.subcue` 或 `*.subcue-roughcut`，用户刚保存的 `.subcue-project` 不可见；OS 标题栏无文件名，旧工程顶栏只写死 `"旧格式工程"`。
- **对用户造成的影响**：用户误以为工程文件丢失；多工程切换时无法一眼辨认当前工程。
- **推荐解决方案**：`openProjectDialog.nameFilters` 首项设为合并过滤器 `"所有 SubCue 工程 (*.subcue-project *.subcue *.subcue-roughcut)"`；窗口标题与顶栏统一显示真实文件名（旧格式附加 `"旧格式"` 标签），未保存星号同步包含 `voiceController.modified`。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`
- **潜在风险**：无（`ProjectSession::openPrepared` 已按扩展名自动识别）。
- **验收标准**：任意工作区按 `Ctrl+O` 均默认列出 `.subcue-project` 与旧格式工程；标题栏与顶栏准确展示当前文件名及脏态 `*`。

#### `P1-03` `另存为…` 拒绝覆盖已确认的同名文件，失败后点“重试”静默覆盖原工程
- **所在页面或功能**：全局另存为流程（`AppRouter.qml:211, 304-316`、`project_session.cpp:584-586, 707`）
- **具体复现方式**：打开 `A.subcue-project` → 按 `Ctrl+Shift+S` 选已存在的 `B.subcue-project` 并在系统弹窗确认覆盖 → 失败后点 `重试`。
- **当前行为**：后端因 `QFileInfo::exists(path)` 拒绝覆盖；而 `resultDialog` 的 `重试` 回调写死 `requestSave(workspace, false)`，直接覆盖了原文件 `A.subcue-project`！
- **对用户造成的影响**：点“重试”悄悄改写错误文件，存在严重误覆风险。
- **推荐解决方案**：在 `AppRouter.qml` 记录 `lastSaveAs`，`重试` 严格传 `lastSaveAs`；后端若暂不开放覆盖，明确提示 `"另存为请使用新文件名（不会覆盖已有工程）"` 并于重试时重新弹出 `saveProjectDialog`。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`、`src/app/project_session.cpp`
- **潜在风险**：低；若后续支持覆盖需做 `.subcue-project` 与 `.assets` 事务替换。
- **验收标准**：另存为冲突失败后点 `重试` 重新打开另存为对话框，绝不静默覆盖原文件。

#### `P1-04` 恢复草稿弹窗无空态、“放弃此恢复记录”单点永久删除且不拦截快捷键
- **所在页面或功能**：`工程 → 恢复未保存的草稿…`（`AppRouter.qml:94-97, 262-281`、`project_session.cpp:242-254`）
- **具体复现方式**：无草稿时打开恢复弹窗；或有草稿时误点 `放弃此恢复记录`；或在弹窗打开时按 `Ctrl+N`/`Ctrl+2`。
- **当前行为**：无草稿时 640×420 弹窗完全空白；点放弃无确认直接删文件且忽略 `false` 返回值；`modalEditing` 漏了 `recoveryDialog.visible` 导致背后快捷键穿透。
- **对用户造成的影响**：单次误触即永久丢失崩溃恢复稿；快捷键穿透触发意外切换。
- **推荐解决方案**：将 `recoveryDialog.visible` 加入 `modalEditing`；增加空态文案 `"当前没有可恢复的未保存草稿。"`；放弃草稿前增加二次确认，返回 `false` 时显示内联提示 `"该草稿正在使用中，无法放弃"`。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`
- **潜在风险**：检查自动化测试是否直接点放弃而不预期确认框。
- **验收标准**：无草稿显示空态；放弃需二次确认；弹窗打开时 `Ctrl+N/S/1/2/3` 不触发。

#### `P1-05` `SubMenu` 重复渲染两遍快捷键，且三工作区 `文件` 菜单与 `关于` 入口不统一
- **所在页面或功能**：共享 `SubMenu.qml`、三工作区 `文件` 菜单、`AppRouter.qml`
- **具体复现方式**：打开字幕或粗剪的 `文件` 菜单；再切到粗剪/配音寻找 `关于`。
- **当前行为**：`SubMenu.qml:35-47` 已在右侧渲染 `action.keySequence`，但 `SubtitleWorkspace.qml:628-638` 与 `RoughCutWorkspace.qml:228-237` 又手动拼接 `action.text + "    " + action.keySequence`，导致显示 `新建工程    Ctrl+N    Ctrl+N`；`VoiceWorkspace.qml:381` 的 `导出音频…` 未绑定 `exportAction`；`AboutWindow` 仅存在于字幕菜单中。
- **对用户造成的影响**：一级菜单明显视觉错乱，跨区入口不一致。
- **推荐解决方案**：移除字幕与粗剪 `MenuItem` 中多余的 `text` 拼接；配音 `导出音频…` 绑定 `exportAction`；将 `AboutWindow` 提升至 `AppRouter.qml` 并放进全局顶栏 `工程` 菜单或 `?` 帮助菜单（与 `快捷键 (F1)` 并列）。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`、`src/app/qml/RoughCutWorkspace.qml`、`src/app/qml/VoiceWorkspace.qml`、`src/app/qml/AppRouter.qml`
- **潜在风险**：核对按菜单文本匹配的 QML 测试。
- **验收标准**：三个工作区菜单快捷键均只显示一次且右对齐；任意工作区均可访问 `关于` 与 `快捷键帮助`。

#### `P1-06` 正常打开工程被阻塞模态框打断，而配音导出成功反缺“打开文件夹”结果反馈
- **所在页面或功能**：全局反馈机制（`AppRouter.qml:209-254, 364-387`、`voice_audio_controller.h/.cpp`）
- **具体复现方式**：打开任意正常 `.subcue-project` 工程；再在 AI 配音导出 WAV 音频。
- **当前行为**：打开无告警的工程仍弹阻塞模态框 `"操作完成"` 逼用户多点一次确定；相反，配音 WAV 导出完成只在底部状态栏闪纯文本，没有字幕/粗剪那样的 `打开文件夹` 按钮。
- **对用户造成的影响**：高频开工程被无故打断，真正需要找导出文件的配音反而找不到目录。
- **推荐解决方案**：`onOpened` 与旧工程 `onSaved` 成功且无离线/恢复告警时，改为顶栏非阻塞状态提示（与统一保存对齐）；`VoiceAudioController` 新增 `exportFinished(bool, QString, QString)` 接入 `AppRouter.showResult()`，提供统一的 `打开文件夹` 与 `重试`。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`、`src/app/voice_audio_controller.h/.cpp`
- **潜在风险**：核对等待 `operationResultDialog` 才算打开完成的 UI 测试。
- **验收标准**：正常打开工程无阻塞弹窗；三工作区导出完成后均弹出带 `打开文件夹` 的统一结果反馈。

#### `P1-07` 设置页统一 ASR 选择器与账号状态脱节、改备注清全量测试结果、配音未回显自动探测路径
- **所在页面或功能**：全局设置（`SettingsWindow.qml:87-91, 124-135, 390-396`、`cloud_settings_controller.cpp:76`）
- **具体复现方式**：禁用某账号后打开 `语音识别与复核` 查看 ASR 下拉；在 `AI 服务` 改账号备注后观察已验证模型状态；打开 `AI 配音` 设置查看 Python/模型路径框。
- **当前行为**：`unifiedAsrSelector` 手动过滤 `models` 未调 `taskChoices("speechRecognition")`，仍列出已禁用账号的模型；`updateRow()` 无条件 `tests_.clear()` 清空无关模型验证态；`loadVoiceEngine()` 未展示 `localPaths()` 已自动探测的路径，输入框全空。
- **对用户造成的影响**：同窗口两页状态打架；用户误以为路径未配置而重复手填，改个备注被迫重测全部模型。
- **推荐解决方案**：`unifiedAsrSelector.model` 直接绑定 `cloudPanel.cloud.taskChoices("speechRecognition")`；`updateRow()` 仅当连接关键字段变化时清理该 `id` 对应测试结果；`SettingsWindow` 空路径输入框以占位提示显示 `自动探测：<path>` 并说明无需手填。
- **涉及的代码模块**：`src/app/qml/SettingsWindow.qml`、`src/app/cloud_settings_controller.cpp`
- **潜在风险**：核对 `CloudSettingsController` 单元测试对 `tests_` 清理的断言。
- **验收标准**：禁用账号的模型不再出现在 ASR 选择器；改备注不丢失其它模型验证态；配音设置页清晰呈现自动探测路径。

#### `P1-08` 字幕编辑关键错误隐藏在 24px 灰字状态栏或关闭态 `draftError`，重叠时导出按钮静默灰置
- **所在页面或功能**：字幕编辑 → 自动打轴 / AI 复核 / 导出（`SubtitleWorkspace.qml:341-346, 638, 679, 1202-1223`、`app_controller.cpp:1007-1011, 1181-1186, 2679`）
- **具体复现方式**：未配云端 Key 点 `自动打轴` 或 `AI 复核`；或制造两条重叠字幕后观察工具栏 `导出…` 并按 `Ctrl+E`。
- **当前行为**：缺 Key/运行失败仅调用 `setStatus(...)` 写入 24px 灰色单行截断状态栏；存在重叠时工具栏 `导出…` 静默灰置无原因提示，按 `Ctrl+E` 把报错写入未打开的 `cueEditDialog` 内部 `draftError`。
- **对用户造成的影响**：点击核心按钮像“没反应”，用户不知道为何失败也不知道去哪修复。
- **推荐解决方案**：① `resolveAsr`/`resolveTask` 失败走 `alignmentPreflightFailed`（并修复 `SubtitleWorkspace.qml:335-337` 透传 `settingsSection` 到 `openSettings(section)`）；② 在工具栏下方增加可关闭的醒目内联告警/错误条（供字幕与粗剪复用）；③ 存在重叠时保持 `导出…` 可点（或带“N 处重叠”提示），点击后切到重叠筛选并弹出可见定位条。
- **涉及的代码模块**：`src/app/app_controller.cpp`、`src/app/qml/SubtitleWorkspace.qml`
- **潜在风险**：若测试断言 `editor.canExport === false`，保持 C++ `canExport()` 不变，仅在 QML 按钮层绑定 `enabled: (editor.canExport || editor.overlapCount > 0) && !editor.busy`。
- **验收标准**：缺 Key 点打轴弹出明确指引并一键直达对应设置页；存在重叠点导出立即定位并显示可见提示；运行期报错以醒目红/黄条展示。

#### `P1-09` 字幕样式编辑器埋在单条字幕模态框内遮挡预览、缺选择器且改样式不触发保存按钮
- **所在页面或功能**：字幕编辑 → 工程字幕样式（`SubtitleWorkspace.qml:34, 49-58, 142-171, 227`）
- **具体复现方式**：双击一条字幕打开 `cueEditDialog` → 展开 `工程字幕样式 ▾` → 修改 `字号` 观察预览区和 `应用并关闭` 按钮。
- **当前行为**：工程级样式藏在单条字幕模态框里且居中遮挡视频监视器；字体/颜色全为裸 `SubTextField`（未复用现成 `FontPicker.qml`）；`editStyle()` 不置 `draftChanged = true`，导致只改样式时 `应用并关闭` 仍禁用。
- **对用户造成的影响**：调字幕外观无法边看边调、手工输十六进制色值成本高，且易误丢样式修改。
- **推荐解决方案**：在工具栏增加非阻塞 `字幕样式` 面板/侧栏（不遮挡视频监视器，支持实时预览），复用 `FontPicker.qml` 并提供颜色色块/`ColorDialog`；同时修复 `styleDraft` 参与脏态判断。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`
- **潜在风险**：迁移后保持 `recoveryFields()`/`restoreRecoveryFields()` 样式草稿恢复正常。
- **验收标准**：无需选中单条字幕即可打开非阻塞样式面板；调整字体/字号/颜色时视频监视器实时可见；修改后可直接应用与撤销。

#### `P1-10` 窄屏（<1280px）自动折叠素材/文稿栏后无可见恢复入口（字幕与粗剪共性问题）
- **所在页面或功能**：字幕编辑 & 自动粗剪 → 响应式布局（`SubtitleWorkspace.qml:12, 639, 655-659`、`RoughCutWorkspace.qml:11, 239, 253-262`）
- **具体复现方式**：在 1080p@150% DPI 笔记本（逻辑宽 1280px）或窗口缩窄到 <1280px 时打开字幕或粗剪，再拉宽窗口。
- **当前行为**：`onWidthChanged` 自动设 `auxiliaryCollapsed = true` 且永不自动恢复，唯一展开入口深藏在 `文件 → 展开辅助栏`；同时工具栏中的 `ASR 复核`/`AI 复核`/`撤销`/`重做` 在窄屏静默消失，无溢出按钮。
- **对用户造成的影响**：高频笔记本用户找不到文稿粘贴区与核心校对工具。
- **推荐解决方案**：在工具栏最左侧（`文件` 旁）提供常驻可见的 `素材/文稿` 侧栏折叠切换按钮（带图标与状态高亮），并补充 `更多 ▾` 溢出菜单承接窄屏收起的工具按钮。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`、`src/app/qml/RoughCutWorkspace.qml`
- **潜在风险**：极低；保持 `captureSession()` 持久化用户手动折叠偏好。
- **验收标准**：任意窗口宽度下均可在顶栏一键展开/折叠素材文稿栏，且核心工具不静默消失。

#### `P1-11` 字幕高频编辑动作摩擦力高：`合并(T)` 误标、`切分(C)` 产空字幕、缺可视化撤销/删除、`cueEditDialog` 回车卡态
- **所在页面或功能**：字幕编辑 → 时间轴与弹窗编辑（`SubtitleWorkspace.qml:108-111, 171-172, 1062, 1129-1130`、`timeline_editor.cpp:234-280`、`app_controller.cpp:2261-2276`）
- **具体复现方式**：① 播放头放两句间点 `合并`；② 播放头放句中点 `切分`；③ 鼠标用户找撤销/重做/删除按钮；④ 双击字幕改字后按 `Enter`。
- **当前行为**：① `合并` 实际是“衔接”边界（不合并文本）；② `切分` 产生空文本字幕（后续编辑若不填字会被拒）；③ 无撤销/重做/删除按钮且无右键菜单，`finishAlignment` 调 `applySubtitles` 未清旧撤销栈；④ `cueEditDialog` 按 `Enter` 提交后不关闭，但 `应用并关闭` 反而变灰，只剩 `取消`；⑤ 无媒体时点 `定位字幕` 打开未勾时间的无效框。
- **对用户造成的影响**：最核心的人工校对闭环充满反直觉卡点。
- **推荐解决方案**：将 `合并(T)` 更名为 `衔接(T)`；`切分(C)` 按比例/标点预分文本（或切分后立即定位第二句便于编辑）；暴露 `canUndo`/`canRedo` 在时间轴工具栏增设撤销/重做按钮，在列表头与右键菜单增设 `删除`；`applySubtitles()` 清理或压入整体替换命令；`cueEditDialog` 无未保存改动时将主按钮显示为 `关闭`（或回车直接提交并关闭，`Ctrl+Enter` 保持原位跳下一条）；无媒体时禁用 `定位字幕`。
- **涉及的代码模块**：`src/app/qml/SubtitleWorkspace.qml`、`src/app/app_controller.h/.cpp`、`src/core/timeline/timeline_editor.cpp`
- **潜在风险**：核对 `test_timeline.cpp` 中对 `splitAtPlayhead` 第二个字幕文本的断言（若有断言要求空串，则在 UI 层弹轻编辑或提供文本拆分选项）。
- **验收标准**：鼠标与键盘用户均可发现撤销/重做/删除；打轴后 `Ctrl+Z` 不错乱；`cueEditDialog` 编辑后不再出现“只剩取消可点”的僵局。

#### `P1-12` 自动粗剪导入媒体后再导入文案，误触发“未保存的更改”破坏性弹窗
- **所在页面或功能**：自动粗剪 → 新建/导入首屏流程（`RoughCutWorkspace.qml:175, 196-199`、`rough_cut_controller.cpp:349`）
- **具体复现方式**：新建工程 → 导入 WAV 音频（此时 `roughCut.modified` 变为 `true`）→ 点击 `导入文稿…` 或拖入 TXT/DOCX。
- **当前行为**：`scriptDialog.onAccepted` 与拖放逻辑无条件调用 `window.requestLeave(...)`，弹出吓人的“当前粗剪工程有未保存的更改（保存/放弃/取消）”，尽管导入文案并不会清除刚导入的媒体；且对话框导入后不自动切到 `参考文案` 页签。
- **对用户造成的影响**：直接打断第一高频引导链路（导入音频 → 导入文案 → 开始分析），用户担心点“放弃”会丢掉已导入的音频。
- **推荐解决方案**：仅当 `roughCut.scriptText !== ""`（覆盖已有文案）或 `roughCut.resultCount > 0`（会令现有分析过期）时弹定向确认；首导文案直接加载并自动切换 `roughSourceTabs.currentIndex = 1`。
- **涉及的代码模块**：`src/app/qml/RoughCutWorkspace.qml`
- **潜在风险**：无。
- **验收标准**：新建工程先导音频再导文案全程零多余弹窗，且左栏自动切至 `参考文案` 展示内容。

#### `P1-13` 修改参考文案导致 `analysisStale` 时，静默禁用粗剪时间线播放与导出且零提示
- **所在页面或功能**：自动粗剪 → 参考文案修改 / 时间线播放 / 导出（`rough_cut_controller.h:94, 101`、`RoughCutWorkspace.qml:237-238, 266, 677`）
- **具体复现方式**：分析完成后，在左侧 `参考文案` 中改动任意一个字符（哪怕空格）。
- **当前行为**：`analysisStale()` 变为 `true` 令 `canExport` 变 `false`，不仅 `导出…` 静默灰置，连粗剪时间线的 `播放` 按钮（`sequencePlay.enabled: roughCut.canExport`）也一并灰置（按 `Space` 却还能播），界面全程零提示。
- **对用户造成的影响**：用户莫名其妙发现播放和导出都坏了。
- **推荐解决方案**：将 `sequencePlay.enabled` 与 `canExport` 解耦（改为 `roughCut.mediaAvailable && roughCut.resultCount > 0 && !roughCut.busy`）；当 `roughCut.analysisStale` 为真时显示醒目非阻塞告警条：“参考文案已修改，导出前需重新分析” + `重新分析` 快捷按钮。
- **涉及的代码模块**：`src/app/qml/RoughCutWorkspace.qml`、`src/app/rough_cut_controller.h`
- **潜在风险**：无。
- **验收标准**：改文案后仍可正常试听当前粗剪线，顶部清晰提示需重新分析才可导出，点条内按钮即可重跑。

#### `P1-14` 复核 `CUT` 片段无法定位且 `Space` 播错音轨；筛选状态下决策/撤销后列表与时间线失步
- **所在页面或功能**：自动粗剪 → 结果复核与键盘流（`rough_cut_controller.cpp:1263-1278`、`RoughCutWorkspace.qml:156-160, 612-618, 642, 819-863`）
- **具体复现方式**：① 选中一条 `CUT` 片段后按 `Space`；② 筛选 `待复核` 后按 `1`（保留）或 `3`（剪除），再按 `Ctrl+Z`。
- **当前行为**：① `locateResult()` 只搜 `timeline_`（不含 `CUT`），导致点击 `CUT` 片段两个监视器都不跳转，按 `Space` 播的是跳过该片段的粗剪线，且 `试听` 按钮无快捷键；② 筛选状态下决策后当前行消失、焦点落到下一条，但时间线不自动 `locateResult()`；`Ctrl+Z` 撤销后也不回跳。
- **对用户造成的影响**：键盘盲审误剪（最高频质检动作）完全断裂，每审一条都得挪鼠标点“试听”。
- **推荐解决方案**：① `locateResult(row)` 在时间线未命中（即 `CUT` 片段）时自动定位源监视器至 `passage.startSample` 并切换 `selectedMonitor = 0`；② 为 `试听` 绑定快捷键（如 `A` 或 `Shift+Space`）；③ 决策移除当前筛选行及撤销/重做后，自动对新的当前行执行 `locateResult`。
- **涉及的代码模块**：`src/app/rough_cut_controller.cpp`、`src/app/qml/RoughCutWorkspace.qml`
- **潜在风险**：切换监视器时保持现有高亮边框反馈清晰，避免正在播放时意外中断。
- **验收标准**：用方向键切到 `CUT` 片段自动在原片定位，按 `Space`/`A` 直接听到被剪除内容；筛选下连续按 `1/2/3` 时间线自动跟随下一条。

#### `P1-15` 辅助识别绕过撤销栈并吞错报“完成”；缺少批量决定；XML 导出弹窗死按钮与 WAV 重试错跳；关键报错藏灰字状态栏
- **所在页面或功能**：自动粗剪 → 辅助识别 / 批量复核 / 导出 / 错误提示（`rough_cut_controller.cpp:780-1196`、`RoughCutWorkspace.qml:80-87, 561-652, 807-817`、`AppRouter.qml:231, 438`）
- **具体复现方式**：① 断网或配错凭据跑 `辅助识别`；② 跑完 `辅助识别` 按 `Ctrl+Z`；③ 面对 20 条 `待复核` 想一键全标保留；④ 无媒体/VFR 视频按 `Ctrl+E` 点 `rateDialog` 确定；⑤ WAV 导出失败后点 `重试`。
- **当前行为**：① 100% ASR 失败时 `AppError` 被丢弃，状态栏仍报 `"辅助识别完成"`，且所有分析/AI/配置错误全落在 24px 灰字状态栏；② `startAuxiliaryRecognition` 未压入 `history_`，无法 `Ctrl+Z`；③ 无批量决定；④ `rateDialog` 在被拦截时仍允许点确定并静默关闭，帧率下拉显示原始分数 `24000/1001`；⑤ WAV 导出失败点 `重试` 打开了 XML 弹窗。
- **对用户造成的影响**：撤销信任崩塌、失败静默、长录音复核重复劳动、导出困惑。
- **推荐解决方案**：① `startAuxiliaryRecognition` 补入 `history_` 快照并准确上报成功/冲突/失败数与具体错误；② 复用与字幕一致的可关闭内联错误条（带 `打开设置`/`重试`）；③ 结果区顶部增加“全部待复核标为保留/剪除/恢复自动”（单步可撤销）；④ `rateDialog` 禁用不可导出态的确定按钮、友好化帧率标签（如 `23.976 fps (24000/1001)`）、`AppRouter` 记录上次导出类型（`xml`/`wav`）正确重试，并将粗剪 `Ctrl+E` 绑定 `canExport`。
- **涉及的代码模块**：`src/app/rough_cut_controller.h/.cpp`、`src/app/qml/RoughCutWorkspace.qml`、`src/app/qml/AppRouter.qml`
- **潜在风险**：批量修改需压入单个复合 `Edit`，确保一次 `Ctrl+Z` 全部回滚。
- **验收标准**：辅助识别可单步撤销且真实报错；支持一键批量处理待复核并单步撤销；不可导出时确定按钮禁用；WAV 失败重试重开 WAV 保存框。

#### `P1-16` AI 配音三模式（快配/工程配音/自由配音）割裂，`QuickVoicePanel` 空态无引导、无快捷键、逐字塞满撤销栈且与 `Ctrl+S` 作用域冲突
- **所在页面或功能**：AI 配音整体架构与默认首屏（`AppRouter.qml:424-439, 476, 554-580`、`QuickVoicePanel.qml:31, 206, 211-241`、`VoiceWorkspace.qml:444, 524-530`、`VoiceLibraryDialog.qml:85-102`）
- **具体复现方式**：① 进入 `AI 配音 → 快配`（无声音包时）观察音色下拉与生成按钮，输入 20 字后按 `Ctrl+S` 或 `F1`；② 切到 `工程配音` 观察左侧嵌套的 `自由配音` Tab；③ 点 `管理云端音色…` 点击左侧本地档案。
- **当前行为**：① `快配` 无声音包时音色下拉纯空白、`生成配音` 静默灰置无引导；无任何快捷键（`commandActions: []`）；`onTextChanged` 无防抖每敲 1 字触发 `commit()` 写满撤销栈与重算波形；按 `Ctrl+S` 保存的是无关的统一工程（不含快配草稿）；② `工程配音` 内嵌仅 Qwen 可见的 `自由配音` Tab，与顶层 `快配` 职责重叠；③ `VoiceLibraryDialog` 的 `cloudOnly` 模式左侧仍列出本地档案，点击后右侧空白。
- **对用户造成的影响**：用户面对 6 个并列概念（快配/自由配音/工程配音/声音包/音色/参考方案）迷失方向；首屏体验最弱；误以为 `Ctrl+S` 保存了快配文稿。
- **推荐解决方案**：① 将 `自由配音` 的 `.scvoice` 导入/导出/重命名/停用/参考方案管理收敛进左侧音色卡片的 `管理 ▾` 菜单或统一音色管理弹窗，移除 `工程配音` 内部嵌套的 `自由配音` Tab；② `VoiceLibraryDialog` 在 `cloudOnly` 模式下过滤左侧列表只展示云端档案；③ `QuickVoicePanel` 补齐无声音包引导条、300ms 输入防抖、`Space`/`Ctrl+Enter` 快捷键，并在快配页按 `Ctrl+S` 时给出明确提示“快配草稿已自动保存；如需工程文件管理请切换到工程配音”。
- **涉及的代码模块**：`src/app/qml/AppRouter.qml`、`src/app/qml/QuickVoicePanel.qml`、`src/app/qml/VoiceWorkspace.qml`、`src/app/qml/VoicePackagePanel.qml`、`src/app/qml/VoiceLibraryDialog.qml`
- **潜在风险**：中；需同步更新依赖 `openFreeStudio()` 的导航入口与测试。
- **验收标准**：AI 配音收敛为清晰的“快配 / 工程配音”二层结构；快配首屏无声音包有直接创建/导入引导、支持快捷键、长文输入不卡顿且 `Ctrl+S` 不误导。

#### `P1-17` 多处“生成”按钮启用逻辑矛盾且批量生成被当前选中句误拦；检查区提交策略不一致且停顿滑块截断长停顿
- **所在页面或功能**：AI 配音 → 生成栏与右侧检查区（`VoiceWorkspace.qml:243, 401-402, 461-464, 704, 745, 764-873, 1257`）
- **具体复现方式**：① 引擎未预检时观察顶栏 `生成`（亮）与旁边 `补齐缺失 / 失效`（灰）；② 光标停在未绑音色的句子上，选“补齐全部缺失/失效句”点击生成；③ 在 `朗读` 页改目标语言/情绪；④ 输入 3000ms 停顿后轻碰下方滑块。
- **当前行为**：① 顶栏主按钮、补齐按钮、行内按钮、菜单、快捷键各写一套 `enabled` 条件；② `generate(scope)` 第 243 行无条件检查 `controller.selected.effectiveVoiceVersionId`，导致批量生成被当前选中句拦下；③ `targetLanguage`/`manualSpoken`/`emotionChoice` 只标脏不自动提交且 `朗读` 页无应用按钮；`重置裁切` 未先 `commitPending()`；停顿滑块上限写死 1000ms 截断 >1s 停顿。
- **对用户造成的影响**：按钮亮/灰自相矛盾、批量补齐误阻断、改语言/情绪未生效、意外截断长停顿或丢正文草稿。
- **推荐解决方案**：抽离单一 `canStartGeneration` 复用到全部生成入口并移除与范围下拉重复的 `补齐缺失 / 失效` 按钮；`generate(scope)` 仅在 `scope === "selected"` 时检查当前句音色；检查区所有下拉/勾选控件改动即调 `commitPending()`；`重置裁切` 先提交再重置；停顿滑块扩展至 3000ms 并在值超滑块上限时不回写截断。
- **涉及的代码模块**：`src/app/qml/VoiceWorkspace.qml`
- **潜在风险**：低。
- **验收标准**：全部生成入口启用条件完全一致；光标在无音色句时批量生成正常进入后端按句校验；改语言/情绪立即生效入撤销栈；3000ms 停顿不被滑块截断。

#### `P1-18` AI 配音失败句不显示具体原因、完成提示与“自动采用”现状矛盾、导出被拦缺一键补齐且点缺句跳错页
- **所在页面或功能**：AI 配音 → 文稿卡片 / 任务反馈 / WAV 导出（`VoiceWorkspace.qml:249, 700, 1116-1127, 1187`、`tts_task_controller.cpp:310`、`TtsTasksDialog.qml:24`）
- **具体复现方式**：① 触发单句生成失败查看卡片；② 空白句生成完成后看状态栏与自动弹开的候选抽屉；③ 有未应用句时点 `导出音频…` 并点击弹窗里的问题句。
- **当前行为**：① 失败句卡片只写死 `"生成失败，可重新生成"` 不显示原因；② `main.cpp:135` 已开启 `setAutoAdopt(true)`，但状态栏与弹窗仍写 `"未自动应用"` 且每次生成强行展开候选抽屉遮挡文稿；③ `wavOptions` 导出弹窗缺少 `QuickVoicePanel` 已有的 `补齐缺失句`/`采用有效候选` 一键入口，且点击问题句跳到了 `编排` 页（`currentIndex = 1`）。
- **对用户造成的影响**：排障要翻左上角隐藏任务框；成功文案误导用户重复点击应用；导出被拦缺乏快捷修复。
- **推荐解决方案**：`TtsTaskController` 暴露 `segmentError(id)` 直接在失败卡片展示简要原因；修正文案为“空白句已自动采用，已有音频句保留旧版供候选对比”，仅在重生成已有音频句时提示候选；`wavOptions` 复用 `QuickVoicePanel` 的一键补齐/采用入口，点问题句改为定位该句并展开候选区。
- **涉及的代码模块**：`src/app/tts_task_controller.h/.cpp`、`src/app/qml/VoiceWorkspace.qml`、`src/app/qml/TtsTasksDialog.qml`
- **潜在风险**：低。
- **验收标准**：失败句原地可见错误原因；空白句生成后文案准确且不强撑候选抽屉；导出被拦可原地一键补齐或采用候选。

#### `P1-19` 云端复刻强迫手填 3 个计价字段；云端生成确认框每次重置软预算且拒发报错被吞进状态栏
- **所在页面或功能**：AI 配音 → 云端音色复刻与生成确认（`VoiceLibraryDialog.qml:399-404`、`VoiceWorkspace.qml:253-255, 1083`、`voice_studio_controller.cpp:1405-1406`）
- **具体复现方式**：① 在 `VoiceLibraryDialog` 创建通义云端音色；② 在 `VoiceWorkspace` 用云端引擎把软预算改为 `5.00` 并生成，下次再点生成；③ 触发预算不足或用量未知拒绝。
- **当前行为**：① 复刻音色必须手工查价填写 `单次预计价格`、`价格依据链接`、`价格核对日期`，再点预览、勾 3 个免责框才可提交；② `flashBudget` 每次打开硬重置为 `"1.00"`；③ 点击 `确认生成` 后弹窗即关，后端拒发错误仅落在底部状态栏极易漏看。
- **对用户造成的影响**：云端链路阻力极高；用户反复重输预算且不知道为何没发出去。
- **推荐解决方案**：云端复刻计价字段预填官方默认参考值与链接（默认折叠，保留展开修改权与单次费用确认）；`flashBudget` 记忆上次会话输入值；`confirmFlash` 返回 `bool`，失败时保持弹窗打开并内联标红报错原因。
- **涉及的代码模块**：`src/app/qml/VoiceLibraryDialog.qml`、`src/app/qml/VoiceWorkspace.qml`、`src/app/voice_studio_controller.h/.cpp`
- **潜在风险**：中；保留合规审计字段的持久化记录，仅改由系统预填默认值减少手填。
- **验收标准**：云端复刻无需手工抄写价格链接即可确认创建；同一会话内软预算自动记忆；拒发时弹窗内直接标红原因。

### 3.3 P2 级问题（术语泄漏 / 微交互与可发现性打磨）

| 编号 | 所在页面/功能 | 复现与当前行为（含代码证据） | 用户影响 | 推荐解决方案 | 涉及模块 | 潜在风险 | 验收标准 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **`P2-01`** | 全局共享控件 & `F1` 快捷键帮助 | `SubSpinBox.qml:19` 不可直接打字输入；`SubTextField.qml:5` 缺 `selectByMouse: true`；`PrimaryButton.qml:8` 无快捷键也弹重复文字 Tooltip；`SubCheckBox.qml:19` 缺键盘焦点框；`AppRouter.qml:409` `F1` 底部硬编码字幕检查区文案；粗剪 `F1` 重复列 `PageUp/Up` | 表单输入与键盘无障碍体验差；`F1` 帮助误导非字幕用户 | `SubSpinBox` 设 `editable: true`；`SubTextField` 设 `selectByMouse: true`；`PrimaryButton` 仅 `shortcutHint !== ""` 显 Tooltip；`SubCheckBox` 补 `visualFocus` 边框；`F1` 底部文案按当前工作区动态切换并去重 | `SubSpinBox.qml`、`SubTextField.qml`、`PrimaryButton.qml`、`SubCheckBox.qml`、`AppRouter.qml`、`RoughCutWorkspace.qml` | 极低 | 设置字号可直接键入；输入框可拖选；`F1` 随工作区显示准确提示 |
| **`P2-02`** | 全局顶栏 / 设置“存储与恢复” / 关于 / 延迟保存 | `SettingsWindow.qml:321,549` 叫“存储与恢复”却无恢复入口且单区块挂双按钮“展开/折叠”；`AboutWindow.qml:63` 仍只写“自动字幕打轴工具”且无 `Esc` 关闭；`AppRouter.qml:432` 任务中禁用 `Ctrl+S` 致 `ProjectSession` 延迟保存不可达；`AppRouter.qml:476` 跳自由配音绕过草稿提交 | 导航与文案失真；任务中无法排队保存；跨区跳转漏提交草稿 | 改名“存储与清理”或补“恢复草稿…”链接，去掉多余折叠双钮；更新 `AboutWindow` 文案加 `Esc`；已命名工程任务中允许 `Ctrl+S` 排队延迟保存；`工程 → 声音库` 改经 `switchWorkspace("voice")` | `SettingsWindow.qml`、`AboutWindow.qml`、`AppRouter.qml` | 低（核对 `expandStorageButton` 测试名） | 任务中 `Ctrl+S` 进入等待保存队列；`AboutWindow` 文案涵盖三模块且 `Esc` 可关 |
| **`P2-03`** | 字幕编辑监视器 & 时间轴 HUD | `SubtitleWorkspace.qml:1009,1000` 播放中禁用倍速下拉且不显示总时长；`timeline_scene_item.cpp:164` 尾端修剪 HUD 硬算 `start` 差值恒显 `Δ 0.000s`；`SubtitleWorkspace.qml:1173` 悬停 Tooltip 无坐标绑定定死左上角 | 校对调速需先暂停；尾端微调无增量反馈；悬停提示眼跳 | 播放中允许调速（必要时 C++ 内部无缝 pause-set-resume）并显 `当前 / 总时长`；`pressedMode_ === 2` 按 `end` 算 `deltaUs`；`TimelineSceneItem` 暴露悬停位置给 Tooltip | `SubtitleWorkspace.qml`、`timeline_scene_item.h/.cpp`、`app_controller.cpp` | 低（核验音频设备在线变速无爆音） | 播放中可切 1.5×；拖右边界 HUD 准确显示增量；Tooltip 跟随悬停块 |
| **`P2-04`** | 字幕编辑筛选 / 状态 / 命名 / 快捷键 | `SubtitleWorkspace.qml:1035,1095` 筛选缺计数、`LOW_CONFIDENCE/REVIEW` 均显“待确认”且不显置信度/跳过原因；AI 内容复核三处叫法不一（`AI 内容复核`/`复核字幕内容`/`字幕听音复核`）；工具栏复核未包 `runCommand`；`3/4` 与 `Q/W` 方向相反 | 质检缺乏量化进度；术语分裂；快捷键方向反直觉 | 筛选下拉或胶囊显示计数；`cueEditDialog` 与 Tooltip 展示置信度与 `skipReason`；三处统一叫“AI 内容复核”；工具栏复核套 `runCommand`；统一 `3/4` 与 `Q/W` 方向 | `SubtitleWorkspace.qml` | 低（核对快捷键测试） | 筛选实时显示数量；三处 AI 复核命名一致 |
| **`P2-05`** | 自动粗剪进度条 / 时间线指标与空态 / 拖放 | `RoughCutWorkspace.qml:744` 进度条 30px 内高塞 39px 内容被裁切，阶段 1 VAD 卡在 `0%`；粗剪线（`666-723`）缺当前/总时长、省时比例与空态；`506` 播放中禁用倍速；`184` 拖放只读 `urls[0]` 静默丢第二个文件 | 进度条视觉截断像卡死；看不出粗剪省了多少时间；同时拖音频+文案丢文案 | 进度条高调至 54px、阶段 1 设不确定态；粗剪线顶栏显 `粗剪时长 / 原片时长 · 省去 X%` 并补空态文案；支持多文件同时拖放识别媒体+文案；播放中支持调速 | `RoughCutWorkspace.qml`、`rough_cut_controller.cpp` | 低 | 进度条完整不裁切；粗剪后一眼可见成片时长与节省比例；同时拖 WAV+TXT 均载入 |
| **`P2-06`** | 自动粗剪结果标记 / 详情折叠 / AI 按钮说明 | `RoughCutWorkspace.qml:569,649,859` 列表不显 `手动`/`AI`/`重录组` 标记、底栏无当前决策高亮、`Enter` 只能展开不能收起；`rough_cut_result_model.cpp:90` 泄漏 `RETAKE · rule+review-asr`/`omni`；`AI 复核` 与 `辅助识别` 无 Tooltip 且 0 候选时仍高亮 | 难区分已审与未审项；不懂两 AI 按钮区别；`Enter` 开关不对称 | 列表行加 `手动`/`AI`/`第N组` 轻标签；高亮当前决策钮；`Enter` 改为切换展开/收起（`Esc` 收起）；英文枚举中文化；两 AI 按钮补 Tooltip 且 0 候选时禁用 `辅助识别` | `RoughCutWorkspace.qml`、`rough_cut_result_model.cpp`、`rough_cut_controller.h/.cpp` | 低 | 列表可直观看清人工/AI 状态；`Enter` 展开再按收起；悬停两 AI 按钮有清晰差异说明 |
| **`P2-07`** | AI 配音术语与英文原始枚举中文化 | `VoiceWorkspace.qml:738,1128,1170`、`VoicePackagePanel.qml:150-209`、`VoiceLibraryDialog.qml:244,705` 暴露 `Take`、`prompt`、`Chinese`、`Mock 音频`、`RMS -20dBFS`、`JSON.stringify`、`promptCacheSource` | 非音频工程师用户认知门槛高，像内部调试工具 | 统一中文化映射：`Take`→`配音版本`、`prompt`→`参考片段`、`Chinese/English/Japanese`→`中文/英文/日文`、`RMS` 改白话+Tooltip 放专业参数、隐藏调试缓存来源 | `VoiceWorkspace.qml`、`VoicePackagePanel.qml`、`VoiceLibraryDialog.qml` | 极低 | 界面零裸露 `Take`/`prompt`/`Chinese`/`JSON.stringify` |
| **`P2-08`** | `VoiceCreationPanel` & `VoicePackagePanel` 交互补全 | `VoiceCreationPanel.qml:116-210` 缺单条参考移除按钮、缺试听加载态与 `VoicePreviewTransport`、同列堆 3 个 `PrimaryButton`；`VoicePackagePanel.qml:142,190` 停用声音包无确认且缺播控条 | 导错参考只能重来；主次按钮不清；误点停用无保护 | 补单条参考移除、试听 `BusyIndicator` 与 `VoicePreviewTransport`；仅主动作留 `PrimaryButton`；停用声音包复用确认框 | `VoiceCreationPanel.qml`、`voice_creation_controller.h/.cpp`、`VoicePackagePanel.qml` | 低 | 创建页可删单条参考并拖进度试听；停用声音包弹出确认 |
| **`P2-09`** | AI 配音锁定句保护 & 波形 `Shift+拖动` 反馈 | `VoiceWorkspace.qml:948-977` 锁定句波形仍显可拖裁切手柄（松手才静默忽略）；`Shift+拖动` 无实时选区高亮；检查区顶部无锁定提示条与解锁入口 | 盲拖无反馈；锁定句交互误导 | 锁定句隐藏裁切手柄并在检查区顶显示“此句已锁定 · [解锁]”；`Shift+拖动` 实时更新选区高亮 | `VoiceWorkspace.qml` | 低 | 锁定句不可拖手柄且可一键解锁；`Shift+拖动` 实时见选区 |
| **`P2-10`** | AI 配音微交互清理 | `VoiceWorkspace.qml:423,573,639,695,703,709,725,811,1041,1220,1258`：随机种子展开顶跑按钮；语言下拉顺序不统一；播放中行内按钮不变“暂停”；`Space` 不兜底试听最新候选；0 句时右/底空面板占空间；不足一页分页栏常驻；立即执行菜单带 `…`；单击抢焦点；本地引擎常驻 `AI 服务 ▾`；非法草稿阻塞 `Ctrl+Z` | 界面噪点多、高频微操作别扭 | 种子移至展开区内部；统一语言顺序 `中/英/日`；行内播放态联动；无采用音频时 `Space` 自动试听最新候选；0 句隐藏空检查区与播控条；不足一页隐藏分页栏；去掉无弹窗菜单的 `…`；允许非法草稿时 `Ctrl+Z` 丢草稿并撤销；本地引擎隐藏 `AI 服务 ▾` | `VoiceWorkspace.qml`、`VoiceCreationPanel.qml`、`VoicePackagePanel.qml`、`VoiceLibraryDialog.qml`、`TtsTasksDialog.qml` | 低 | 展开引擎配置按钮不跳动；0 句视图干净聚焦；所有微交互一致顺滑 |

## 四、推荐的交互改造方案（架构复用与收敛设计）

遵循“**复用现有 Qt Basic / `Theme.qml` / `AppRouter` / `ProjectSession` 架构、最小改动面、不牺牲用户控制权**”原则，将 39 项问题收敛为 **6 项可复用的横向架构改造**：

### 4.1 统一工作区反馈层级（消除“严重报错藏灰字、正常操作弹模态框”倒置）
- **新增 1 个轻量复用的 QML 组件 `InlineNoticeBanner.qml`**（挂载于各工作区工具栏正下方，默认高度 0，支持 `severity: "error" | "warning" | "info"`、文本自动换行、可选 1–2 个上下文动作按钮如 `打开设置` / `重新分析` / `定位重叠`、以及 `×` 关闭）。
- **三层反馈规范（全项目统一）**：
  1. **静默/状态栏（非打断）**：`就绪`、自动暂存、统一工程保存成功、无告警打开工程成功 → 仅更新顶栏/底栏状态文本。
  2. **内联告警条（醒目但不阻断操作）**：缺 API Key/配置错误、打轴/分析/AI 复核/辅助识别运行失败、`analysisStale`（改文案后粗剪过期）、重叠阻塞导出 → 使用 `InlineNoticeBanner`。
  3. **结果模态框（`AppRouter.resultDialog`）**：仅用于**产出文件完成**（字幕/粗剪/配音三区导出成功，统一提供 `打开文件夹`）、**带告警的打开/恢复**（如存在离线素材或中断任务）以及**文件保存/备份失败**（带准确 `lastSaveAs`/`lastExportKind` 重试）。

### 4.2 统一工程生命周期与菜单规范
- **统一未保存确认**：`AppRouter.requestLeaveAll()` 在 `sharedProject.unified` 时收敛为单次弹窗，列出脏模块集合，保存一次写全库、放弃直接放行。
- **旧工程内存直转**：`ProjectSession` 支持直接从内存三模块快照另存为 `.subcue-project`，彻底解除 `P0-02` 死锁。
- **菜单与入口对齐**：
  - 删除 `SubtitleWorkspace` 与 `RoughCutWorkspace` 菜单项中重复拼接的快捷键文本，全项目统一依赖 `SubMenu.qml` 右栏渲染。
  - 将 `AboutWindow` 提升至 `AppRouter.qml`，在顶栏右侧增加统一的 `?`（或归入 `工程`）帮助入口：`快捷键帮助 (F1)` + `关于 SubCue`。
  - `openProjectDialog` 首项统一为组合过滤器 `*.subcue-project *.subcue *.subcue-roughcut`。

### 4.3 字幕编辑与自动粗剪的“键盘优先 + 破坏操作保护”闭环
- **共用窄屏侧栏切换**：字幕与粗剪工具栏最左侧统一放置常驻 `素材/文稿` 折叠切换按钮，移除“缩窄后永久消失无入口”的陷阱。
- **字幕校对闭环**：打通 `omniSuggestionDialog` 入口并入 `SubtitleCommandManager` 撤销栈；抽出非阻塞 `字幕样式` 侧栏/浮层（复用 `FontPicker.qml`）；抽出统一 `importSelectedUrls` 使拖放 `.srt` 走 `srtImportMode`；换媒体前对非空字幕加显式确认。
- **粗剪审核闭环**：`locateResult()` 对 `CUT` 片段自动定位源监视器并切焦点，补 `试听` 快捷键；筛选下决策/撤销自动 `locateResult` 跟随；`startAuxiliaryRecognition` 接入 `history_` 撤销栈并真实报错；补齐“全部待复核标为保留/剪除/恢复自动”批量操作。

### 4.4 AI 配音信息架构收敛与零误导交互
- **模式收敛（三合一变二）**：保留顶层 `快配`（轻量即用、自动保存草稿）与 `工程配音`（长文分句、编排、工程化管理）；将原内嵌于工程配音左侧的 `自由配音`（`.scvoice` 声音包管理）收敛为左侧音色栏的 `管理声音包 ▾` 入口，消除双层 Tab 嵌套；`VoiceLibraryDialog(cloudOnly)` 过滤无关本地档案。
- **生成与编辑一致化**：抽取单一 `canStartGeneration`；解除 `generate(scope)` 对当前句音色的全局误拦；统一 `Esc` 为撤回草稿、检查区下拉/勾选即自动提交入撤销栈；修复 `subtitleSource` 字段名与底部序列 `peaks` 渲染；`VoiceCreationPanel` 转写防抖实时解锁 `生成试听`。
- **云端减阻与术语去噪**：修复 `CloudSettingsController::effectiveWorkspace` 账号级回退；云端复刻计价字段预填默认参考值并可折叠；全配音界面清理 `Take`/`prompt`/`Chinese`/`RMS` 等工程术语。

### 4.5 共享控件无障碍与基础手感升级
- 一次性修复 `SubSpinBox`（可键入）、`SubTextField`（可鼠选）、`PrimaryButton`（去冗余 Tooltip）、`SubCheckBox`（键盘焦点框），让全项目 3 个工作区和设置窗口同步受益。

## 五、预计修改的文件与模块矩阵

| 模块 / 文件路径 | 变更类型 | 对应问题编号 | 核心改动摘要 |
| :--- | :--- | :--- | :--- |
| `src/app/qml/InlineNoticeBanner.qml` | **新增**（复用组件） | `P1-08`, `P1-13`, `P1-15` | 可关闭的内联错误/告警条，支持动作按钮，供三工作区复用 |
| `src/app/qml/AppRouter.qml` | 修改 | `P0-02`, `P1-01~06`, `P1-15~16`, `P2-01~02` | 单次统一未保存弹窗、组合打开过滤器、`lastSaveAs`/`lastExportKind` 重试、恢复框空态与确认、`AboutWindow` 提升、配音导出接 `showResult`、动态 `F1` 底部提示 |
| `src/app/project_session.cpp` | 修改 | `P0-02`, `P1-03` | 支持旧工程内存快照直转统一工程；明确另存为重名策略 |
| `src/app/cloud_settings_controller.cpp` | 修改 | `P0-01`, `P1-07` | 新增 `effectiveWorkspace()` 账号回退；`updateRow()` 按字段精准失效 `tests_` |
| `src/app/qml/SettingsWindow.qml` | 修改 | `P1-07`, `P2-02` | `unifiedAsrSelector` 改绑 `taskChoices`；回显自动探测本地路径；清理“存储与清理”命名与多余折叠按钮 |
| `src/app/qml/AboutWindow.qml` | 修改 | `P2-02` | 更新三模块介绍文案并增加 `Escape` 关闭 |
| `src/app/qml/SubSpinBox.qml`, `SubTextField.qml`, `PrimaryButton.qml`, `SubCheckBox.qml` | 修改 | `P2-01` | 可编辑 SpinBox、鼠标拖选 TextField、去冗余 Tooltip、补键盘焦点框 |
| `src/app/app_controller.h/.cpp` | 修改 | `P0-03`, `P0-05`, `P1-08`, `P1-11` | `accept/ignoreOmni` 走撤销栈；云端预检失败发 `alignmentPreflightFailed`；暴露 `canUndo`/`canRedo`；`applySubtitles` 清理旧撤销栈 |
| `src/app/timeline_scene_item.h/.cpp`、`src/core/timeline/timeline_editor.cpp` | 修改 | `P1-11`, `P2-03` | 修复尾端修剪 HUD `deltaUs`；暴露悬停坐标；优化切分与衔接语义 |
| `src/app/qml/SubtitleWorkspace.qml` | 修改 | `P0-03~05`, `P1-05`, `P1-08~11`, `P2-03~04` | 接通 `omniSuggestionDialog`、统一 `importSelectedUrls`、换媒体确认、非阻塞样式面板、侧栏切换、删重复快捷键文本、补撤销/删除/计数 |
| `src/app/rough_cut_controller.h/.cpp`, `rough_cut_result_model.cpp` | 修改 | `P1-13~15`, `P2-05~06` | `locateResult` 兜底源监视器；辅助识别入撤销栈并真报错；新增批量决策；阶段 1 不确定进度；中文化枚举 |
| `src/app/qml/RoughCutWorkspace.qml` | 修改 | `P1-05`, `P1-10`, `P1-12~15`, `P2-05~06` | 去首导文案误弹窗、`analysisStale` 告警条、试听快捷键、筛选跟随、`rateDialog` 友好帧率与禁用态、进度条防裁切、时间线指标/空态 |
| `src/app/voice_audio_controller.h/.cpp`, `tts_task_controller.h/.cpp`, `voice_studio_controller.h/.cpp`, `voice_creation_controller.h/.cpp` | 修改 | `P1-06`, `P1-18~19`, `P2-08` | 新增 `exportFinished` 信号、暴露 `segmentError(id)`、`confirmFlash` 返回 `bool`、`removeSample(index)` |
| `src/app/qml/VoiceWorkspace.qml`, `QuickVoicePanel.qml`, `VoiceCreationPanel.qml`, `VoicePackagePanel.qml`, `VoiceLibraryDialog.qml`, `TtsTasksDialog.qml` | 修改 | `P0-06~10`, `P1-05`, `P1-16~19`, `P2-07~10` | 修 `subtitleSource` 与波形叠加、统一 `Esc` 与提交策略、防抖转写、收敛自由配音与本地范围、补快配引导/防抖/快捷键、清理术语与微交互 |
| `CMakeLists.txt`（QML 模块列表） | 修改 | `InlineNoticeBanner.qml` | 注册新增的 `InlineNoticeBanner.qml`（不引入任何外部依赖或新样式资源） |

## 六、实施顺序与依赖关系

建议按 **5 个独立可验收的 Phase** 推进；每个 Phase 完成后运行对应定向 Qt Test 再进入下一阶段，避免大爆炸回归。

```mermaid
flowchart LR
    P1["Phase 1: 全局底座与阻断修复 (P0-01~02, P1-01~07, InlineNoticeBanner)"] --> P2["Phase 2: 字幕编辑闭环 (P0-03~05, P1-08~11)"]
    P1 --> P3["Phase 3: 自动粗剪闭环 (P1-12~15)"]
    P1 --> P4["Phase 4: AI 配音核心修复与收敛 (P0-06~10, P1-16~19)"]
    P2 --> P5["Phase 5: 全项目 P2 打磨与全量回归 (P2-01~10)"]
    P3 --> P5
    P4 --> P5
```

1. **Phase 1（全局底座与 P0-01/P0-02）** — *前置依赖，必须最先执行*
   - 新增 `InlineNoticeBanner.qml` 并注册到 `CMakeLists.txt`。
   - 修复 `CloudSettingsController::effectiveWorkspace`（`P0-01`）与 `SettingsWindow` 同步/探测回显（`P1-07`）。
   - 修复旧工程跨区保存/转换死锁（`P0-02`）、统一单次未保存弹窗（`P1-01`）、组合打开过滤器（`P1-02`）、`lastSaveAs` 重试（`P1-03`）、恢复弹窗保护（`P1-04`）、`SubMenu` 去重与全局 `AboutWindow`（`P1-05`）、打开/导出反馈分级（`P1-06`）。
   - 同步完成共享控件 `P2-01`（改动小且全项目立即受益）。
2. **Phase 2（字幕编辑闭环）** — *依赖 Phase 1 的 `InlineNoticeBanner` 与菜单统一*
   - 打通 `omniSuggestionDialog` 并入撤销栈（`P0-03`）；统一 `importSelectedUrls` 修拖放 `.srt`（`P0-04`）；换媒体前确认防丢字幕（`P0-05`）。
   - 接入内联告警与重叠引导（`P1-08`）；抽出非阻塞 `字幕样式` 面板（`P1-09`）；补侧栏切换（`P1-10`）；修复合并命名/切分/可视化撤销删除/`cueEditDialog` 回车卡态（`P1-11`）。
3. **Phase 3（自动粗剪闭环）** — *与 Phase 2 可并行，依赖 Phase 1*
   - 移除首导文案误弹窗（`P1-12`）；解耦 `sequencePlay` 并接入 `analysisStale` 告警条（`P1-13`）；修复 `CUT` 定位与 `试听` 快捷键、筛选跟随（`P1-14`）；辅助识别入撤销栈与真报错、补批量决策、修复 `rateDialog` 与 WAV 重试（`P1-15`）；补侧栏切换（`P1-10`）。
4. **Phase 4（AI 配音核心修复与信息架构收敛）** — *与 Phase 2/3 可并行，依赖 Phase 1*
   - 修复 5 项 P0：`subtitleSource` 同步（`P0-06`）、底部序列波形与时长（`P0-07`）、`Esc` 语义统一（`P0-08`）、`VoiceCreationPanel` 防抖提交（`P0-09`）、本地 `voiceScope` 假控件收敛（`P0-10`）。
   - 收敛 `自由配音` 入口并升级 `QuickVoicePanel`（`P1-16`）；统一生成启用态与检查区提交（`P1-17`）；补失败原因、修完成文案与导出补齐（`P1-18`）；优化云端复刻默认计价与预算记忆（`P1-19`）；接入 `exportFinished` 到 `AppRouter.showResult()`（`P1-06`）。
5. **Phase 5（P2 术语与微交互打磨 + 全量 CTest 与打包门禁）**
   - 落地 `P2-02` ~ `P2-10`（术语中文化、时间轴 HUD/Tooltip、进度条与粗剪指标、锁定句与空态清理）。
   - 执行全量 `tools\build-windows.bat cuda`、`SubCuePackagingTests`、原生高 DPI 抽检与人工走查。

## 七、自动化与人工验收标准

### 7.1 自动化验收（Qt Test / CTest）

**1. 现有基线全量必过**：
```bat
tools\build-windows.bat cuda
ctest --preset windows-release-cuda --output-on-failure
```
- 必过目标包含但不限于：`SubCueAppControllerTests`、`SubCueEditorIntegrationTests`、`SubCueRoughCutDecisionTests`、`SubCueTimelineTests`、`SubCuePackagingTests`、`SubCueStartupTest`（以及 `SubCue.bat --roughcut-workspace --smoke-test`）。
- 遵守 `AGENTS.md` 门禁：不新增外部依赖或非 Basic 样式资源；CUDA 便携包保持 ≤ 4.8 GiB；50+ 轮媒体开关生命周期内存波动 ≤ 32 MiB；帧缓存上限 ≤ 128 MiB。

**2. 每个 Phase 必须补充的定向回归测试**（放在 `tests/cpp/` 现有对应测试目标中）：
- **Phase 1**：
  - `CloudSettingsController`：仅账号填 `workspace` 时，`taskStatus("voiceSynthesis")` 返回就绪且 `testCapability()` 通过；改 `notes` 不清空其他模型验证态。
  - `ProjectSession`：打开旧 `.subcue-roughcut` 且粗剪+字幕双区脏态时，内存直转 `.subcue-project` 成功且重开保留双区修改；另存为冲突失败后 `lastSaveAs` 仍为 `true`。
  - `AppRouter` QML：统一工程三区脏态关闭只弹 1 次 `unsavedDialog`；`recoveryDialog` 打开时 `modalEditing === true`。
- **Phase 2（字幕）**：
  - `omniSuggestionDialog` 采纳/忽略可通过 `Ctrl+Z` 单步撤销。
  - 拖放 `.srt` 与音视频+`.srt` 均触发 `srtImportMode` 而非静默丢时间码。
  - 已保存含字幕工程换不同媒体被确认框拦截；`relinkMedia` 照常放行保留字幕。
- **Phase 3（粗剪）**：
  - `locateResult()` 对 `CUT` 片段正确定位源监视器采样点。
  - `startAuxiliaryRecognition` 失败时不报完成，成功更新后 `Ctrl+Z` 可完整撤销。
  - 批量决策（全部待复核标为保留/剪除）单步 `Ctrl+Z` 全部回滚；`analysisStale` 不禁用时间线播放。
- **Phase 4（AI 配音）**：
  - 引用字幕句在 `编排` 页 `subtitleSource` 同步控件可见；生成采用后不先试听也不显示“波形未就绪”。
  - 输入框内与框外按 `Esc` 行为一致；`VoiceCreationPanel` 键入转写后 300ms 内 `canAudition` 变 `true`。
  - 选中无音色句时批量生成按句校验而非被当前句误拦；WAV 导出完成发出 `exportFinished`。

### 7.2 人工端到端验收清单（Windows 原生窗口，1280×720 @ 150% DPI 与 1920×1080 @ 100% DPI）

1. **首次配置与开箱**：清空设置 → 仅在 `AI 服务 → 账号` 填百炼 Key 与 `业务空间` → 验证字幕打轴与云端配音均直接就绪；在 `AI 配音` 设置页确认能看到自动探测的本地路径提示。
2. **统一工程与防丢稿**：三工作区同时编辑 → `Ctrl+S` 保存为 `.subcue-project` → `Ctrl+O` 无需切过滤器直接看到该文件 → 关闭未保存三区工程只弹 1 次确认框 → 恢复草稿无草稿时显示清晰空态、放弃需确认。
3. **字幕完整任务**：拖入视频 + `.srt`（确认弹出时间码保留选择）→ 未配 Key 点打轴看到醒目告警条并一键跳转设置 → 跑完 AI 内容复核通过列表 `AI 建议` 徽章打开对比框采纳并 `Ctrl+Z` 撤销 → 打开非阻塞样式面板边看视频边调字体字号 → 在 1280px 宽下验证左侧素材/文稿栏一键可展开。
4. **粗剪完整任务**：新建工程先导 WAV 再导 TXT（确认零多余弹窗）→ 跑分析（进度条无裁切）→ 改一个字验证顶部出现“需重新分析”提示且时间线仍可播放 → 用方向键跳到 `CUT` 片段按 `Space`/`A` 听到原片音频 → 筛选 `待复核` 连续按 `1/3` 与 `Ctrl+Z` 验证时间线自动跟随 → 一键批量处理剩余待复核 → 导出 XML（验证友好帧率标签）与 WAV（验证重试准确）。
5. **AI 配音完整任务**：进入 `快配`（无声音包时看到直接引导、输入长文不卡顿、按 `Space`/`Ctrl+Enter` 响应）→ 创建声音包（手填转写直接解锁试听、可删单条参考、可拖进度试听）→ 切 `工程配音`（无嵌套自由配音 Tab、本地无假范围下拉、生成后底部波形按真实时长显示无“波形未就绪”）→ 引用字幕句验证 `字幕关联` 同步可见 → 导出 WAV 后弹出带 `打开文件夹` 的统一结果框。
