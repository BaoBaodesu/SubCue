# B 线问题清单：体验问题

> 按用户任务流程审查，按优先级（P0 → P1 → P2）排序。本线未发现独立 P0（核心流程阻断类问题已归入 A-01、A-02）。P1 逐条详述，P2 合并简表。

## 一、P0 问题

本线未发现独立 P0（核心流程阻断类缺陷 A-01、A-02 已归入 A 线并列入联合 Top 5）。

## 二、P1 问题（明显增加操作成本 / 关键反馈缺失 / 严重界面破版）

### B-01 “模型服务”全部 7 个弹窗错位停靠在左上角 `(0,0)`，且“添加供应商”下拉框溢出弹窗边框

- **所属线**：B 体验
- **类别**：一致性 / 布局
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机打开“设置 → 模型服务”，点击“添加供应商”，弹窗紧贴设置窗口左上角 `(0,0)` 盖住标题与左侧导航栏，且“阿里云百炼（北京）”下拉框右端直接穿出弹窗右边界（见实机截图 `05b_settings_cloud_add_dialog.png`）。代码位置 `src/app/qml/CloudSettingsPanel.qml:285-351`。
- **当前行为**：`newAccount`、`addModelDialog`、`capability`、`discovery`、`deleteAccount`、`deleteKey`、`deleteModel` 7 个 `Dialog` 均设置了 `parent: Overlay.overlay`，但全部遗漏 `anchors.centerIn: parent`；同时 `newAccount` 内部 `ColumnLayout { width: 280 }` 缺少对话框宽度与 `contentItem` 约束，导致子控件溢出背景框。
- **期望行为**：所有模态弹窗在父窗口正中显示，背景框完整包裹内部控件且留有统一内边距。
- **对用户的影响**：首次配置云端 AI 账号即遭遇明显视觉破版与控件穿模，严重降低专业信任度。
- **可能的根因位置**：`src/app/qml/CloudSettingsPanel.qml:285-351`。
- **建议方向**：为上述 7 个 `Dialog` 统一添加 `anchors.centerIn: parent` 并设置合理 `width`（如 `Math.min(420, parent.width - 40)`），内部 `ColumnLayout` 使用 `contentItem:` 与 `Layout.fillWidth: true` 替代硬编码 `width: 280`。
- **验收标准**：在 100% 和 175% DPI 缩放及最小设置窗口尺寸（`760×520`）下，依次打开 `CloudSettingsPanel` 全部 7 个弹窗，均居中显示且无任何控件溢出弹窗边框。

---

### B-02 全应用所有下拉菜单禁用项与启用项颜色完全一致，且菜单快捷键提示全部失效

- **所属线**：B 体验
- **类别**：反馈 / 一致性
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机点击顶栏“工程”菜单，其中 `enabled: false` 的“备份已保存的统一工程…”、“转换当前旧工程为统一副本…”与可点击项呈现完全相同的亮白色文字，无任何灰化区分，且菜单高度与样式退化为默认 Basic 样式（见实机截图 `14_project_menu.png`）。代码位置 `src/app/qml/SubMenu.qml:29-52` 与 `AppRouter.qml:565-579` 等所有 `SubMenu` 调用点。
- **当前行为**：`SubMenu.qml` 在 `Menu.delegate` 中编写了禁用态灰字（`Theme.disabledText`）和右侧快捷键列（`Consolas 12px`），但全项目所有菜单项都是以显式 `MenuItem { ... }` 子项声明在 `SubMenu` 内部的。Qt Quick Controls 2 仅对动态 `Action` 使用 `Menu.delegate`，显式 `MenuItem` 完全绕过 `SubMenu.delegate`，导致自定义样式全部失效。
- **期望行为**：所有菜单中的禁用项明显灰化（`Theme.disabledText`）、不响应悬停高亮；带 `Action` 的菜单项右侧整齐展示快捷键（如 `Ctrl+S`、`Ctrl+E`）。
- **对用户的影响**：用户无法一眼辨别哪些菜单命令当前可用，反复点击“无反应”的禁用项产生挫败感，且无法在菜单中学习快捷键。
- **可能的根因位置**：`src/app/qml/SubMenu.qml:29-52`（以及全局直接使用原生 `MenuItem` 而非封装的 `SubMenuItem`）。
- **建议方向**：新增统一的 `SubMenuItem.qml`（复用 `SubMenu.qml` 现有 `delegate` 的渲染与快捷键逻辑）并替换各工作区 `SubMenu` 内的显式 `MenuItem`，或改为直接传入 `Action`。
- **验收标准**：打开主壳“工程”菜单与三工作区“文件”菜单时，所有禁用项文字为 `Theme.disabledText` 灰显、无 hover 蓝底，所有绑定快捷键的菜单项右侧均显示对应快捷键文本。

---

### B-03 快配界面多项视觉与状态反馈缺失：文稿框融入黑底、Tab 明暗反转、空音色无提示、生成按钮静默禁用

- **所属线**：B 体验
- **类别**：反馈 / 视觉层级
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机切至“AI 配音 → 快配”，观察到：（1）顶部“快配 / 工程配音” `TabBar` 使用未定制的 Basic 样式，选中项“快配”反而比未选中项“工程配音”更暗且无高亮指示线；（2）“文稿” `TextArea` 无边框、无底色区分，直接融入 `#15171C` 背景；（3）下方 `voicePicker` 下拉框无声音包时呈整行空白框且无占位提示；（4）输入文字后“生成配音”按钮依然灰化禁用，界面无任何文案告知用户“请先创建或导入声音包”；（5）底部 `VoicePreviewTransport` 滑块未定制样式，深灰轨道与深黑底对比度极低（见实机截图 `03_voice_quick.png`、`04c_voice_project_populated.png`）。代码位置 `AppRouter.qml:643-650`、`QuickVoicePanel.qml:265-297, 334-339`、`VoicePreviewTransport.qml:17, 20`。
- **当前行为**：用户进入软件默认优先看到的“快配”界面缺乏输入区边界、缺乏选中 Tab 标识，输入文稿后看到灰色的“生成配音”不知道缺什么条件。
- **期望行为**：选中 Tab 高亮且有 `Theme.accent` 底部指示线（与顶栏工作区切换一致）；文稿输入框有 `Theme.input` 底色与焦点边框；无可用音色时给出清晰引导文案或 `displayText` 占位；“生成配音”禁用时就近说明缺失项（例如“请先创建或导入音色”）；试听滑块与 `SubtitleWorkspace` 滑块保持同等暗色对比度。
- **对用户的影响**：新用户第一次打开“AI 配音”即卡在快配首屏，不知道在哪输入、分不清当前在哪个 Tab、不知道为何不能点“生成配音”。
- **可能的根因位置**：`src/app/qml/AppRouter.qml:643-650`、`src/app/qml/QuickVoicePanel.qml:265-340`、`src/app/qml/VoicePreviewTransport.qml:17-20`。
- **建议方向**：为 `voiceTabs`、`QuickVoicePanel` 文稿框与 `VoicePreviewTransport` 滑块复用 `Theme` 令牌样式；给 `voicePicker` 增加空列表 `displayText` 占位；在状态行复用 `controller.generationReadiness(...)` 或就近给出禁用原因。
- **验收标准**：全新安装进入快配页，能清晰分辨当前选中 Tab、文稿输入框边界和播放滑块；输入文本但未选音色时，界面明确提示“尚未选择音色”及引导动作。

---

### B-04 字幕“自动打轴”预检横幅因字段名写错，永远只显示笼统文案“自动打轴前需要检查配置。”

- **所属线**：B 体验
- **类别**：反馈 / 流程
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机在未导入媒体和文稿时点击“自动打轴”，顶部红色横幅仅显示“自动打轴前需要检查配置。”，必须再点“查看配置与修复”弹窗才能看到真正原因“请先导入媒体”“请先输入字幕文稿”（见实机截图 `01_subtitle_preflight_notice.png`、`01b_subtitle_preflight_dialog.png`）。代码位置 `src/app/qml/SubtitleWorkspace.qml:746` vs `1422`。
- **当前行为**：`SubtitleWorkspace.qml:746` 读取 `window.preflightIssues[0].message`，但预检数据结构仅包含 `title`、`detail` 和 `settingsSection`（如第 1422 行 `modelData.title`），不含 `message`，导致横幅永远落入兜底文案，而真实具体提示被压在左下角极淡的 12px 状态栏里。
- **期望行为**：顶部红色预检横幅直接显示第一条具体原因（如“请先导入媒体（共 2 项待处理）”），让用户一眼知道缺什么、无需多点一步。
- **对用户的影响**：每次触发预检失败都得多点一次“查看配置与修复”，造成不必要的认知打断和操作成本。
- **可能的根因位置**：`src/app/qml/SubtitleWorkspace.qml:746`。
- **建议方向**：将 `window.preflightIssues[0].message` 改为 `window.preflightIssues[0].title`（有多项时附加“等 N 项问题”），与 `preflightDialog` 保持同源字段。
- **验收标准**：未导入媒体时点击“自动打轴”，顶部红色横幅直接显示“请先导入媒体”而非笼统兜底文案。

---

### B-05 工程配音工作区控件重复堆叠，且窗口宽 `< 900px` 时右侧检查区静默消失无入口提示

- **所属线**：B 体验
- **类别**：流程 / 布局
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机切至“AI 配音 → 工程配音”观察到：（1）空状态同一屏幕上同时出现 **3 个“添加文稿…”按钮**（顶部工具栏、就绪提示条、中央空态卡片）；（2）顶栏右侧有“模型服务 ▾”，正下方引擎栏又有“引擎：[Qwen Base · 本地 ▾]”+“引擎设置…”两套并存的模型切换入口；（3）将窗口缩至最小尺寸 `860×560` 时，右侧朗读/编排检查区整栏消失（退入隐藏 `Drawer`），界面上无任何常驻“检查区”开关按钮，用户只能猜着去“面板 ▾”菜单里翻找（见实机截图 `02_voice_project_empty.png`、`03_voice_project_minsize.png`）。代码位置 `src/app/qml/VoiceWorkspace.qml:439, 478-513, 536-539, 766, 774-784`。
- **当前行为**：空态重复行动点干扰视觉焦点，两套模型入口增加理解成本，窄屏下核心属性面板无显式唤出入口。
- **期望行为**：空态保留一处清晰主 CTA；统一或明确区分模型切换入口；窗口 `< 900px` 时在工具栏或右边缘展示显式的“检查区”抽屉按钮。
- **对用户的影响**：界面信息密度失衡、新手易困惑“顶部模型服务和下面引擎选哪个”，笔记本或分屏窄窗口下以为朗读/编排设置丢失。
- **可能的根因位置**：`src/app/qml/VoiceWorkspace.qml:439-548, 761-784`。
- **建议方向**：当 `manuscript.count === 0` 时隐藏顶部就绪条重复的“添加文稿…”按钮（保留中央空态主按钮）；收敛 `CloudTaskMenu` 与 `localEngine` 的职责或合并展示；`width < 900` 时在工具栏显露独立的“检查区”切换按钮。
- **验收标准**：工程配音空态屏幕上主操作按钮不超过 1 处显著重复；窗口缩至 `860×560` 时工具栏可见“检查区”按钮且一键展开/收起右侧抽屉。

---

### B-06 “模型服务”与“创建声音包”右栏底部关键操作被截断在折叠线以下，“音色分配”本地模式残留悬空标签“应用范围”

- **所属线**：B 体验
- **类别**：布局 / 一致性
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机截图证据：（1）`05_settings_cloud.png` 中，“模型服务”右侧“账号资料”滚动到折叠线处将 `API Key / 未配置` 截断，下方的“添加密钥”“连接并选择模型”按钮完全落在视口外且滚动条不可见；（2）`03c_voice_creation_panel.png` 中，“创建声音包”右栏最底部“配置引擎环境与模型”按钮被截断一半，同时单栏堆叠了 3 个 `PrimaryButton`；（3）`03b_voice_project_picker_open.png` 中，工程配音本地引擎打开“音色分配”时，“应用范围”文字标签下方为空白，因为 `VoiceWorkspace.qml:587` 漏写 `visible: localEngine.currentIndex === 1`（而 588 行的 `voiceScope` 下拉框写了该条件）。
- **当前行为**：关键操作掉出首屏且无可见滚动条提示；本地音色面板出现无对应控件的孤立标签。
- **期望行为**：需要滚动的详情区域常驻展示清晰的 `SubScrollBar`（或调整信息紧凑度让主操作落入首屏）；`应用范围` 标签随 `voiceScope` 同步显隐；“创建声音包”右栏每组仅保留一个主按钮。
- **对用户的影响**：新用户在“模型服务”看不到“添加密钥”按钮以为无法填 Key；在“音色分配”看到无内容的“应用范围”产生界面坏掉的观感。
- **可能的根因位置**：`src/app/qml/CloudSettingsPanel.qml:139-222`、`src/app/qml/VoiceCreationPanel.qml:175-226`、`src/app/qml/VoiceWorkspace.qml:587-588`。
- **建议方向**：给 `CloudSettingsPanel` 的 `detailScroll` 与 `VoiceCreationPanel` 的 `creationSettingsScroll` 挂载 `ScrollBar.vertical: SubScrollBar { policy: ScrollBar.AsNeeded }`（并确保内容高度超出时立即显露轨道）；给 `VoiceWorkspace.qml:587` 补上 `visible: localEngine.currentIndex === 1`；将“创建声音包”次级保存按钮降为 `SubButton`。
- **验收标准**：在默认窗口下打开“模型服务”和“创建声音包”时，若右栏可滚动则右侧立即可见明显滚动条且底部留白完整；本地模式下“音色分配”不再出现孤立的“应用范围”标签。

---

### B-07 “模型服务”三态导航藏匿过深，且全新安装预置令人困惑的“原 AI 复核账号”

- **所属线**：B 体验
- **类别**：流程 / 信息架构
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机在全新空 `%APPDATA%` 启动后打开“设置 → 模型服务”，左侧账号列表赫然存在从未创建过的“原 AI 复核账号（阿里云百炼（北京）· 未配置）”（见实机截图 `05_settings_cloud.png`）；且 `CloudSettingsPanel.qml:86-89, 250, 281` 的顶部按钮仅在 `tab === 0`（供应商）与 `tab === 2`（用途绑定）间切换，`tab === 1`（全部模型列表）只能先点“用途绑定…”再滚到底部点“管理模型”才能进入，同时 `tab === 0` 内部又自带一套模型列表。
- **当前行为**：（1）新用户首次打开就看到“原 AI 复核账号”，误以为软件内置或残留了他人/旧版账号；（2）“管理模型”视图与“供应商内嵌模型列表”功能重叠且入口极隐蔽。
- **期望行为**：全新安装无旧配置时不生成名为“原 AI 复核账号”的占位账号（应显示引导空态“添加第一个账号，安全保存 API Key”）；模型管理导航扁平清晰（顶部分段 Tab 直接并列，或彻底取消隐藏的 `tab === 1` 统一在供应商页管理）。
- **对用户的影响**：新用户初见即困惑“哪来的原账号”，配置多个模型时在三层跳转中迷失。
- **可能的根因位置**：`src/core/settings/cloud_config_store.cpp:214-215`、`src/app/qml/CloudSettingsPanel.qml:81-90, 223-282`。
- **建议方向**：仅在检测到旧设置文件或旧凭据存在时才迁移创建 `legacy-review`（详见 A-12）；将 `CloudSettingsPanel` 的 `tab 0/1/2` 合并为清晰的 2 步结构（供应商与模型 / 用途绑定）或顶部显式三段切换。
- **验收标准**：全新空配置启动后“模型服务”列表为空并展示添加引导；任意页面最多 1 次点击即可到达“供应商”或“用途绑定”视图，不存在隐藏二跳 Tab。

---

### B-08 模态弹窗开启时底层按钮在无障碍/键盘体系中仍可被激活叠开二层弹窗，且快配 `F6` 焦点循环不完整

- **所属线**：B 体验
- **类别**：可访问性 / 键盘与焦点
- **优先级**：P1
- **证据等级与证据**：已复现 — 实机在工程配音打开模态弹窗“添加文稿”（`modal: true`）后，底层工具栏的“选择音色…”与“+ 添加音色”在 Windows UIA 树中仍为 `IsEnabled=true` 且可被直接激活，导致“创建声音包”弹窗直接叠加打开在未关闭的“添加文稿”弹窗之上（见实机截图 `03b_voice_project_picker_open.png`、`03c_voice_creation_panel.png`）。另走读 `src/app/qml/QuickVoicePanel.qml:41`，`cycleFocus` 仅在 `manuscript` 与 `voicePicker` 两个控件间切换，云端模式下 `voicePicker` 不可见且底部“生成配音/导出/试听”控件均无法通过 `F6` 到达。
- **当前行为**：模态对话框未真正禁用/屏蔽背景层可访问性与键盘焦点穿透；快配页纯键盘导航不闭环。
- **期望行为**：模态对话框打开时背景内容不可通过无障碍接口或键盘焦点触发，防止双模态叠加；`F6` 在快配页按可见区域（文稿 → 音色/模型栏 → 操作栏）完整循环。
- **对用户的影响**：使用键盘导航或辅助工具的用户可能在弹窗打开时误触发底层操作导致弹窗叠层混乱；快配云端模式下按 `F6` 会把焦点送到不可见的 `voicePicker`。
- **可能的根因位置**：`src/app/qml/VoiceWorkspace.qml`（模态遮罩未阻断背景 `enabled`/focus）、`src/app/qml/QuickVoicePanel.qml:41`。
- **建议方向**：当 `modalEditing` 为真时在工作区主容器上设置 `enabled: !modalEditing`（或确保焦点作用域 `FocusScope` 隔离）；修正 `QuickVoicePanel.cycleFocus()` 过滤当前可见且启用的焦点区域（云端模式切至 `quickCloudVoicesButton` 并包含操作栏主按钮）。
- **验收标准**：打开任意模态弹窗时，底层工作区按钮不可被键盘焦点或 UIA `Invoke` 触发；在快配本地与云端模式下连续按 `F6`/`Shift+F6` 均只在可见控件间循环且无焦点丢失。

## 三、P2 问题简表（打磨项与细节不一致）

| 编号 | 类别 | 证据等级 | 问题现象与位置 | 建议方向 |
| --- | --- | --- | --- | --- |
| B-09 | 一致性 | 已复现 | 顶栏连续重复显示两遍“未命名工程”（`未命名工程 未命名工程 · 可直接编辑、配音和导出...`，截图 `01_subtitle_default.png`，`AppRouter.qml:581-582` + `project_session.cpp:396`）。 | 去掉 `project_session.cpp:396` 状态文本开头的“未命名工程 · ”，避免与 `projectCaption` 重复。 |
| B-10 | 一致性 | 已复现 | `模型服务 ▾` 在字幕工作区位于左侧、粗剪位于最右侧、快配位于中部音色栏；`文件` 按钮在字幕/粗剪无 `▾`、在工程配音带 `▾`；粗剪结果栏无边框的 `批量处理` 与带边框的 `试听`/`详情` 混排（截图 `01`、`02`、`03`）。 | 统一全局工具栏分区规范（将 `模型服务 ▾` 固定在统一位置、统一菜单 `▾` 指示、将 `批量处理` 改为 `SubButton` 视觉样式）。 |
| B-11 | 一致性 | 已复现 | 字幕样式术语、范围与字段不统一：`SettingsWindow.qml:501-510` 称“1080p 字号 / 底部上抬（0–500）/ 水平位置”且缺颜色项；`SubtitleWorkspace.qml:173-186` 称“字号 / 底边距（0–600）/ 底部对齐”且可设文字/描边色（截图 `07_settings_defaults.png`）。 | 统一两处文案与上限（均为 0–600），并在“新工程默认值”补齐默认文字/描边色。 |
| B-12 | 反馈 | 已复现 | 工程配音左下角状态栏初始显示悬空前导圆点 `· 试听已停止。`（`VoiceWorkspace.qml:1099`，截图 `02_voice_project_empty.png`）；快配“比较配音版本”无候选时整片空白无引导（`QuickVoicePanel.qml:198-213`，截图 `03c`）；存储清理扫描中无 `BusyIndicator` 且保留无意义的整页“折叠”按钮（`SettingsWindow.qml:550-560, 594`，截图 `08_settings_storage.png`）。 | 用 `[a, b, c].filter(Boolean).join(" · ")` 拼接状态栏；补齐版本比较空态与存储扫描加载动画，移除多余整页折叠按钮。 |
| B-13 | 流程 / 反馈 | 已复现 | 点击全局“设置”时，左侧栏第 1 项是“模型服务”，但默认选中并打开第 2 项“语音识别与复核”（`AppRouter.qml:108` vs `SettingsWindow.qml:321`，截图 `04_settings_asr.png`）；模型根目录占位符因双反斜杠转义显示为 `E:\\AIModels\\ASR\\models`（`SettingsWindow.qml:405`）。 | 将默认打开分类与侧栏首项对齐（或调整侧栏顺序）；修正 `SettingsWindow.qml:405` 为单反斜杠 `E:\AIModels\ASR\models`。 |
| B-14 | 一致性 / 视觉 | 已复现 | `VoiceWorkspace` “添加文稿”弹窗（截图 `02b`）与 `VoiceCreationPanel` “试听文本”（截图 `03c`）等多处裸 `TextArea`/`TextField` 无边框背景，边界模糊；多个标准 `Dialog` 的 `确定/取消/关闭` 退化为巨型半宽 Basic 灰按钮（`VoiceWorkspace.qml:1199`、`QuickVoicePanel.qml:187`）。 | 封装统一的 `SubTextArea.qml` 与 `SubDialog.qml`（复用 `SubButton`/`PrimaryButton` 页脚），消除裸控件视觉割裂。 |
| B-15 | 动效 / 可访问性 | 代码推断 | 全应用除 3 处不确定进度条循环动画外几乎无任何过渡动效（面板展开/折叠、弹窗显隐、Tab 切换均为 0ms 瞬切）；同时仅有的无限循环动画（`SubtitleWorkspace.qml:1365`、`RoughCutWorkspace.qml:863` 及 `BusyIndicator`）未读取 Windows 系统“减少动态效果”（`SPI_GETCLIENTAREAANIMATION`）设置。 | 在 `NativeTheme` 暴露系统动画偏好 `animationsEnabled`，对循环加载动画提供静态/低频降级，并为高频面板显隐和悬停补齐克制的短过渡（≤150ms）。 |
| B-16 | 布局 / 反馈 | 已复现 | 音色分配为空时仍常驻显示“上一页/下一页”“较新版本/较旧版本”两组禁用分页栏（`VoiceWorkspace.qml:628-631, 667-670`，截图 `03b_voice_project_picker_open.png`）；粗剪源监视器时间尺标最右端刻度 `00:07` 被裁切一半（截图 `02_roughcut_default.png`）。 | 仅在超过单页条数或 `offset > 0` 时显示分页控件；时间尺标绘制末刻度前检查右边界留白。 |
