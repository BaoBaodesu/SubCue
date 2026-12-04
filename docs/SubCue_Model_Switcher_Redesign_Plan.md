# SubCue 模型管理与快捷切换改造方案（无登录・预设驱动）

> **定位**：独立专项交互与架构改造方案（与全项目 UX 审查报告分离，可单独排期与交付）。  
> **核心目标**：在**零登录、纯本地 BYOK（自带 API Key）+ 本地引擎**前提下，把 AI 配音及全局模型配置改造成「**选内置预设 → 填 API Key → 测试通过即亮绿点 → 工作区一键切换**」的极简体验，复用现有 `CloudConfigStore` / `CloudSettingsController` / DPAPI 凭据库。

---

## 一、设计目标与边界约束

### 1.1 核心 UX 目标
1. **零登录**：不引入注册/登录/OAuth/云端账号体系；界面去“账号”化，统一称呼为 **「供应商」** 或 **「模型服务」**。
2. **极简填写**：普通云端预设用户只需填写 **API Key**（阿里云百炼 TTS 额外填 1 次供应商级 `业务空间`）；`Base URL`、`地域`、`API 格式`、`adapter`、默认模型 ID 全部由内置预设自动填充并折叠进“高级设置”。
3. **测试即解锁**：取消“先加账号 → 再切页加模型 → 再切页绑定用途”三段式心智；配置通过测试后即亮 🟢 绿点并自动出现在工作区模型切换器中。
4. **本地与云端统一**：本地引擎（`Qwen3-TTS` / `IndexTTS 2.5` / `GPT-SoVITS` 及本地 ASR）与云端供应商在同一套切换器里平权展示，按当前工作区能力自动过滤。

### 1.2 真实工程与产品边界
- **只放真正已适配的配音预设**：AI 配音（TTS）当前后端真实实现的引擎为 **本地（Qwen3-TTS / IndexTTS 2.5 / GPT-SoVITS）** 与 **云端阿里云百炼（北京 Flash，`qwen-tts`）**。其他厂商的 TTS（如 MiniMax / 火山方舟等）因协议与音色复刻接口不统一，**不可放入虚假预设**，须待对应后端适配器落地后再在预设表注册点亮；文本/复核类（`compatible-text`）可直接内置 DeepSeek、Moonshot、百炼文本等预设。
- **百炼业务空间（Workspace ID）**：受阿里云接口约束仍需填写，但严格收敛为**供应商级填 1 次**（同步修复 `CloudSettingsController` 忽略账号级 `workspace` 的缺陷），模型级不再重复索取。
- **不破坏现有存储与安全**：继续沿用 `%APPDATA%\SubCue\connections.sqlite`、`CloudConfigStore`（含已有 `modelVerified`/`markModelVerified`）与 Windows DPAPI 凭据存储，API Key 永不明文落盘。
- **不新增外部依赖或非 Basic 样式**：全部 UI 使用现有 `Theme.qml` 与 `Sub*.qml` / Qt Basic 控件实现。

## 二、信息架构与三屏交互设计

### 2.1 设置页：添加供应商预设目录（图 1 形态）

在 `SettingsWindow.qml` 的 **「模型服务」**（替换原 `AI 服务` 三 Tab 入口）采用经典左右分栏布局：

- **顶部操作栏**：标题「模型设置」+ 一句说明“管理本地与云端模型服务，测试通过后可在工作区直接切换” + 右侧 `刷新检测` 按钮 + `+ 添加供应商` 主按钮。
- **左侧供应商列表（无登录区，分两组）**：
  1. **本地模型**（常驻置顶，不可删除）：
     - `本地配音引擎`（Qwen3-TTS / IndexTTS 2.5 / GPT-SoVITS）
     - `本地语音识别`（Qwen3-ASR / Fun-ASR）
  2. **云端供应商**（用户从预设添加，支持多实例如“百炼（个人）”/“百炼（工作）”）：
     - 每项显示：厂商标识 + 名称 + 右侧状态圆点（🟢 已就绪 / 🟠 待配置或未测试）。
- **右侧「+ 添加供应商」预设网格**：
  - 点击右上角 `+ 添加供应商` 后，右侧切换为双列预设卡片网格（带返回箭头 `← 添加供应商`）：
    - **配音与多模态推荐**：`阿里云百炼（中国・北京）`（内置 `qwen-audio-3.1-tts-flash` 配音、`qwen3.8-omni-flash` 听音复核、`dashscope-asr` 语音识别）
    - **文本与复核预设**：`DeepSeek`、`Moonshot（Kimi）`
    - **扩展入口**：`+ 创建自定义供应商`（供高级用户手动填 OpenAI 兼容 Base URL 与模型 ID）
  - **点击任意预设卡片**：自动创建供应商记录并预填协议/地址/默认模型列表，立即进入该供应商的单页配置视图，焦点自动落到 **API Key 输入框**。

### 2.2 设置页：供应商单页聚合配置（图 2 形态）

点击左侧任意供应商后，右侧直接展示**单页聚合配置**（彻底取消旧版“账号 / 模型 / 用途绑定”三个 Tab）：

1. **云端供应商详情页**：
   - **头部**：供应商图标 + 名称 + 总启用开关（`Switch`）+ `⋯` 菜单（重命名 / 清除密钥 / 删除供应商）。
   - **必填极简区（默认可见）**：
     - **API Key**：密码框 + 明文眼睛图标（10 秒或失焦自动隐藏）+ 右上角外链 `获取 API Key`（调用 `Qt.openUrlExternally` 打开官方控制台文档，无登录）。已保存密钥时显示掩码占位“已安全保存（输入新 Key 可替换）”。
     - **业务空间（Workspace ID）**：**仅当预设声明 `requiresWorkspace: true`（如百炼）时显示**，填一次全模型共用。
   - **高级连接区（预设供应商默认折叠为 `▸ 高级连接设置`；自定义供应商默认展开）**：
     - `Base URL`（预设自动填充，只读或可覆盖）、`API 格式 / 地域`、备注。
   - **模型列表（紧贴在下方，含 `+ 添加模型` / `发现模型`）**：
     - 每行显示：模型名 + 能力徽章（如 `配音`、`语音识别`、`听音复核`、`文本`）+ 状态图标（未测试 / 测试中 / 🟢 通过 / 🔴 失败，悬停看报错）+ **行内测试按钮（插头图标）** + 编辑按钮 + **启用开关**。
     - 点击行内测试按钮：直接使用当前草稿的 API Key / Workspace 发起连通与能力校验（不要求先手动保存；测试通过后提示并允许一键保存，或随底部统一保存落库 `markModelVerified`）。
2. **本地模型详情页（选中左侧「本地配音引擎」或「本地语音识别」）**：
   - 无需 API Key；顶部显示自动探测摘要（如“已自动探测到 `.venv-inference` 与 `E:/AIModels/ASR/models`”）。
   - 下方直接列出各本地模型（`Qwen3-TTS`、`IndexTTS 2.5`、`GPT-SoVITS`）的就绪状态圆点、模型目录/Python 路径（默认折叠进每行展开区，仅自定义或缺失时展开修改）以及 **测试环境** 与 **启用开关**。

### 2.3 工作区：两级快捷模型切换弹窗（图 3 形态）

新增共享 QML 组件 `ModelSwitcherButton.qml`（替换 `VoiceWorkspace.qml` 顶栏分裂的 `localEngine` 下拉 + `AI 服务 ▾`，并同步接入 `QuickVoicePanel.qml`；后续可平滑复用到字幕/粗剪工作区）：

- **触发按钮**：紧凑胶囊按钮，显示「状态圆点 + 当前模型名 + ▾」（如 `🟢 Qwen3-TTS · 本地` 或 `🟢 通义 Flash · 百炼`；未就绪时显示 `🟠 选择模型`）。
- **主浮层（点击触发按钮弹出，宽度 ~280px）**：
  1. **顶部供应商行**：显示当前活跃供应商（如 `阿里云百炼 [API]   >` 或 `本地模型 [离线]   >`）。
     - 鼠标悬停或点击该行 → 在右侧（空间不足时左侧）展开 **二级供应商浮层**：
       - 列出所有「含当前工作区所需能力且至少 1 个模型已就绪」的供应商，当前选中项打 `✓`；
       - 分割线下方固定入口 **`管理模型…`**（直接打开 `SettingsWindow` 并定位到「模型设置」）。
  2. **中部模型列表（按当前工作区能力自动过滤）**：
     - 在 **AI 配音** 中仅展示具备 `speechSynthesis`（配音）能力的已启用模型；
     - 每行显示：模型名 + 轻标签（如 `离线免费`、`支持语速`、`云端`）+ 右侧选中勾 `✓`；
     - 点击某模型 → 立即切换（底层同步更新 `VoiceStudioController` 本地引擎或 `CloudSettingsController::switchTask("speechSynthesis", modelId)`），浮层自动关闭。
  3. **底部高频快捷调节区（仅在当前模型支持时显示）**：
     - 类似参考图 3 底部的滑块，在 AI 配音中当所选模型支持语速（如 `GPT-SoVITS` 或 `北京 Flash`）时，提供紧凑的 **默认语速滑块**（`0.5× ~ 2.0×`，附当前值与重置按钮）。
- **空状态兜底（尚无任何可用模型时）**：
  - 浮层不展示空列表，直接显示引导卡：“尚未配置可用的配音模型” + **`添加或配置模型…`** 主按钮（直达图 1 预设页）。

## 三、数据模型与状态机设计（零登录实现）

### 3.1 内置供应商预设注册表（`provider_presets.h/.cpp` 或嵌入资源）
新增只读结构体/静态表 `ProviderPreset`，不修改现有 SQLite 表结构，直接映射到现有 `accounts` 与 `models` 表：

```cpp
struct PresetModelDef {
    QString remoteId;       // 如 "qwen-audio-3.1-tts-flash"
    QString displayName;    // 如 "通义千问 Flash（北京）"
    QString adapter;        // "qwen-tts" | "dashscope-asr" | "qwen-omni" | "compatible-text"
    QStringList tags;       // 如 {"配音", "支持语速"}
    bool enabledByDefault;
};

struct ProviderPreset {
    QString presetId;       // 如 "bailian-cn", "deepseek", "moonshot", "custom-openai"
    QString vendor;         // 兼容现有 CloudConfigStore vendor 字段
    QString displayName;    // 如 "阿里云百炼（中国）"
    QString category;       // "voice" | "text" | "custom"
    QString defaultBaseUrl;
    QString defaultRegion;
    QString apiKeyDocsUrl;  // 外部文档链接，非登录
    bool requiresWorkspace; // 仅百炼为 true
    QList<PresetModelDef> defaultModels;
};
```

### 3.2 状态机：用“配置完整 + 验证通过”替代登录态

```mermaid
flowchart LR
    A["点击预设卡片"] --> B["自动生成本地记录与默认模型 (橙点)"]
    B --> C["输入 API Key / 业务空间"]
    C --> D["点击行内测试"]
    D -->|失败| E["红字原因提示 (保持橙点)"]
    D -->|通过| F["写入 modelVerified + 自动开启 (绿点)"]
    F --> G["自动出现在工作区 选择模型 弹窗"]
```

- **云端模型就绪判定（🟢 绿点）**：`account.enabled && model.enabled && hasKey(account) && (!requiresWorkspace || !effectiveWorkspace(account, model).isEmpty()) && store.modelVerified(model.id)`。
- **自动绑定兜底**：当某任务（如 `speechSynthesis`）当前未绑定任何模型，且用户首次测试通过并保存了一个具备该能力的模型时，系统自动将其设为该任务的默认可用项，省去手工绑定步骤。
- **凭据修改即重置验证态**：仅当更换/清空 API Key、修改 `workspace`/`baseUrl`/`remoteId` 时清除对应模型的 `verified` 标记（修改名称、备注不清除）。
- **无破坏迁移**：旧 `connections.sqlite` 中已有的百炼/DeepSeek/Moonshot 记录保持 100% 兼容，启动时按 `vendor` 自动匹配对应预设的文档链接与能力标签。

## 四、AI 配音切换模型时的音色与参数衔接

纯文本聊天切模型后可直接发消息，但 **AI 配音切换模型（尤其跨本地 ↔ 云端）存在音色不互通问题**，必须做好无缝承接，避免切换后报错或丢数据：

1. **绝不清空文稿与已有音频**：切换模型只影响后续新生成与候选复用校验；已生成并采用的音频、人工裁切、增益与停顿全部保留。
2. **按引擎记忆默认音色**：在工程视图状态（或设置）中维护 `lastVoiceByEngine[engineKey]`：
   - 例如用户从 `本地 Qwen3-TTS` 切到 `阿里云百炼 Flash` 时，自动选中上次在百炼用过的云端音色；
   - 若目标引擎尚无可用音色，左侧音色栏顶部显示温和引导条（“当前模型需要对应的云端/本地音色 → `[选择或创建音色]`”），不弹出阻塞报错框。
3. **参数自动适配**：继续复用现有 `VoiceDocument::effectiveParameters()` 按引擎自动过滤不兼容参数，并在切换弹窗底部同步刷新支持项（例如仅 `GPT-SoVITS` 和 `百炼 Flash` 显示语速滑块）。
4. **单次撤销保护**：如果切换模型触发了工程默认旁白的连带更新，遵循现有默认音色继承规则（保留局部单句覆盖），且切换引擎期间若正在生成则禁止切换或提示先取消当前任务。

## 五、涉及修改的文件与模块清单

| 文件 / 模块 | 变更类型 | 核心职责 |
| :--- | :--- | :--- |
| `src/core/settings/provider_presets.h/.cpp` | **新增** | 内置供应商预设目录（百炼北京、DeepSeek、Moonshot、自定义）及默认模型与能力标签定义 |
| `src/app/cloud_settings_controller.h/.cpp` | 修改 | 暴露 `presets`、`addAccountFromPreset(presetId)`、`effectiveWorkspace()`、`providerStatus(id)`、`switcherProviders(task)`；测试通过后自动标记 `verified` 与默认绑定兜底；精准失效测试态 |
| `src/app/voice_studio_controller.h/.cpp` | 修改 | 暴露统一的当前模型摘要（本地/云端合并视图）、`switchModel(providerId, modelId)`、`lastVoiceByEngine` 记忆与切换承接 |
| `src/app/qml/CloudSettingsPanel.qml` | 重构（保留对外信号） | 改造成左栏（本地模型 + 云端供应商 + 状态圆点）+ 右栏（预设卡片网格 / 单页聚合详情：API Key + 折叠高级区 + 行内测试模型列表） |
| `src/app/qml/SettingsWindow.qml` | 修改 | 左侧分类“AI 服务”更新为“模型设置”（可选保留原“AI 配音”深度本地路径设置或直接由“本地配音引擎”条目承接，保持路由兼容） |
| `src/app/qml/ModelSwitcherButton.qml` | **新增**（复用组件） | 对应图 3 的两级模型切换弹窗（顶部供应商行 + 二级浮层 + `管理模型…` + 中部按能力过滤的模型列表 + 底部语速滑块 + 空态引导） |
| `src/app/qml/VoiceWorkspace.qml`、`QuickVoicePanel.qml` | 修改 | 用 `ModelSwitcherButton` 替换顶栏分裂的 `localEngine` 下拉与 `AI 服务 ▾`，并承接切换模型后的音色引导 |
| `CMakeLists.txt` | 修改 | 注册新增的 `provider_presets.cpp` 与 `ModelSwitcherButton.qml` |

## 六、分阶段实施顺序与依赖

按 **3 个低风险阶段** 顺序推进，每阶段均可独立编译并通过定向测试：

1. **阶段 A：数据层预设与控制器就绪判定（C++，零 UI 破坏）**
   - 新增 `provider_presets.h/.cpp` 并在 `CMakeLists.txt` 注册。
   - 在 `CloudSettingsController` 中实现 `addAccountFromPreset()`、`effectiveWorkspace()`、`providerStatus()`、`switcherProviders(task)`，补齐“测试通过自动标记已验证 + 无绑定时自动绑定”逻辑。
   - 在 `VoiceStudioController` 增加统一 `switchModel()` 与 `lastVoiceByEngine` 记忆逻辑。
   - **产出验证**：新增 C++ 单测覆盖预设创建、账号级 Workspace 回退、测试解锁与自动绑定。
2. **阶段 B：设置页单页化改造（对应图 1 + 图 2）**
   - 重构 `CloudSettingsPanel.qml` 为左栏（本地模型 + 云端供应商 + 绿/橙状态圆点）+ 右栏（预设卡片网格 / 单页聚合配置 + 行内测试与开关）。
   - 保持 `SettingsWindow.qml` 原有路由参数（`"ai"` / `"cloud"` / `"voice"`）向后兼容，不破坏工作区各处“打开设置”跳转。
   - **产出验证**：验证从空白配置点击预设卡片 → 仅填 API Key（百炼加业务空间）→ 行内测试变绿 → 保存重开持久化的完整闭环。
3. **阶段 C：工作区两级快捷切换弹窗（对应图 3）**
   - 新增 `ModelSwitcherButton.qml` 并注册到 `CMakeLists.txt`。
   - 接入 `VoiceWorkspace.qml`（替换原引擎下拉 + `AI 服务 ▾`）与 `QuickVoicePanel.qml`。
   - 联调本地 ↔ 云端切换时的音色记忆、引导提示与语速滑块显隐。
   - **产出验证**：全量 `tools\build-windows.bat cuda` 与 Windows 原生窗口高 DPI 走查。

## 七、自动化与人工验收标准

### 7.1 自动化验收（Qt Test / CTest）
- 全量回归通过：`tools\build-windows.bat cuda` 与 `ctest --preset windows-release-cuda --output-on-failure`（含 `SubCuePackagingTests`、`SubCueStartupTest`）。
- 新增/更新定向回归用例：
  1. `addAccountFromPreset("bailian-cn")` 自动生成供应商与预置模型，`Base URL` / `region` / `adapter` 无需手填。
  2. 仅填写账号级 `workspace` + API Key 时，`effectiveWorkspace()` 正常生效，模型测试通过后 `providerStatus` 变为就绪且 `switcherProviders("speechSynthesis")` 返回该供应商及模型。
  3. 仅修改供应商名称/备注不清除已验证态；替换或清除 API Key 立即清除已验证态（绿点退回橙点）。
  4. `switcherProviders("speechSynthesis")` 严格过滤掉纯文本/ASR 模型（如 DeepSeek 文本模型不会出现在 AI 配音切换器中）。
  5. 从本地 Qwen 切到百炼 Flash 再切回本地 Qwen，文稿、已生成音频、人工裁切均完整保留，且自动恢复各引擎上次使用的默认音色。
  6. 零凭据残留：测试用 API Key 仍严格走 DPAPI 凭据库，不落盘到 `connections.sqlite` 或日志中。

### 7.2 人工端到端验收清单（1280×720 @ 150% DPI & 1920×1080 @ 100% DPI）
1. **无登录零阻力体验**：全程无任何登录/注册入口；左侧清晰呈现「本地模型」与「云端服务」及绿/橙圆点。
2. **预设极简配置**：点击 `+ 添加供应商` → 选 `阿里云百炼（中国）` → 仅输入 API Key 与业务空间 → 点行内插头图标测试通过 → 左侧自动亮绿点 → 底部点保存。
3. **工作区一键切换**：回到 AI 配音（工程配音 & 快配）→ 点 `选择模型` 按钮 → 顶部悬停/点击供应商行展开二级列表切换本地/百炼 → 中部勾选具体模型 → 验证底部语速滑块随模型能力自动显隐 → 点 `管理模型…` 直达设置页。
4. **空状态与容错**：清空所有模型配置时，点 `选择模型` 显示“添加或配置模型…”引导按钮，无空白列表；生成进行中尝试切换模型被温和拦截不中断任务。
