# 项目地图与用户任务清单

> 本文基于源码结构、文档（`README.md`、`docs/architecture.md`）与实际运行观察整理。

## 一、项目地图

### 1.1 项目类型、技术栈、启动与测试方式

- **项目类型**：面向 Windows x64 的本地视频字幕打轴、音频自动粗剪与 AI 配音三合一桌面创作工具（当前版本 `0.1.1`）。
- **技术栈**：C++20 + Qt 6.10.3（Qt Quick / QML，`Basic` 控件样式）+ FFmpeg 9.0.2（动态库，经 `vcpkg_installed/x64-windows` 链接）+ SQLite（统一工程 `.subcue-project`、音色库 `voices.sqlite`、云配置 `connections.sqlite`）+ Windows DPAPI / WASAPI / D3D11 + 独立进程 Python CUDA 推理 Worker（`SubCueInference.exe` + `.venv-inference`，PyTorch CUDA 12.4 + CUDA Toolkit 13）。
- **启动方式**：
  - 开发态：`SubCue.bat`（解析 `out/build/windows-release-cuda/SubCue.exe`，通过 `tools/subcue-env.cmd` 注入 Qt/FFmpeg/CUDA PATH）；支持 `--roughcut-workspace`、`--smoke-test`、`--preview-legacy-cloud`、`--retire-legacy-cloud`。
  - 命令行工具：`SubCueRoughCutXml.exe`（粗剪清单转 Premiere FCP7 xmeml XML）。
- **测试方式**：Qt Test + CTest，共 42 个测试目标，通过 `ctest --preset windows-release-cuda --output-on-failure` 运行（本次实测 42/42 全量通过，耗时 165.18s）。

### 1.2 核心模块及职责

| 模块路径 | 核心职责 |
| --- | --- |
| `src/app/` | 进程入口 `main.cpp`、工作区路由 `WorkspaceRouter`、统一工程会话 `ProjectSession`、各业务控制器（`AppController`、`RoughCutController`、`VoiceStudioController`、`TtsTaskController`、`VoiceLibraryController`、`VoicePackageController`、`VoiceCreationController`、`VoiceAudioController`、`AudioPreviewController`、`CloudSettingsController`）、SceneGraph 渲染项（`TimelineSceneItem`、`VideoPreviewItem`）及 Win32 原生暗色标题栏 `NativeTheme`。 |
| `src/app/qml/` | 主壳 `AppRouter.qml`、三工作区（`SubtitleWorkspace.qml`、`RoughCutWorkspace.qml`、`VoiceWorkspace.qml` + `QuickVoicePanel.qml`）、设置与云管理（`SettingsWindow.qml`、`CloudSettingsPanel.qml`、`CloudTaskMenu.qml`）、音色与任务弹窗（`VoiceCreationPanel.qml`、`VoicePackagePanel.qml`、`VoiceLibraryDialog.qml`、`TtsTasksDialog.qml`）及自定义暗色控件（`SubButton`、`SubComboBox`、`SubMenu` 等）。 |
| `src/core/media/` & `playback/` & `waveform/` & `cache/` | FFmpeg 解封装/解码/重采样、A/V 同步播放与 Seek、音频波形金字塔、LRU 帧缓存与完整内容哈希分析缓存。 |
| `src/core/subtitle/` & `timeline/` & `alignment/` | 时间码解析、TXT/SRT/ASS 读写、撤销栈、字幕时间索引与重叠检测、时间轴视口与吸附、ASR 词级对齐与强制对齐。 |
| `src/core/asr/` & `ai/` & `inference/` | 本地 Qwen3-ASR / Fun-ASR 推理进程隔离与 GPU 互斥队列 `InferenceManager`、DashScope 云端 ASR、百炼 `qwen3.8-omni-flash` 音频/文本复核。 |
| `src/core/roughcut/` | 旁白重录检测、安全裁切边界、非破坏性采样级时间线、Premiere FCP7 xmeml XML 与精简 WAV 导出。 |
| `src/core/tts/` & `project/` & `settings/` | 配音文稿模型与输入哈希、本地（Qwen3-TTS / IndexTTS 2.5 / GPT-SoVITS）与云端（通义 Flash）TTS 调度、声音包 `.scvoice` 存档、统一工程 `.subcue-project` 存取、DPAPI 凭据与存储清理 `StorageCleaner`。 |
| `src/platform/windows/` | Windows DPAPI 凭据库、WASAPI 音频设备、D3D11 预览适配器。 |

### 1.3 核心用户与主要工作流（假设）

- **假设依据**：依据 `README.md` 功能定位、三个独立工作区设计、Premiere Pro FCP7 xmeml XML 导出、外置 8GB 显存本地 ASR/TTS 与阿里云百炼按量付费确认机制。
- **核心用户群体（假设）**：使用 Windows 台式机/笔记本（部分配有 8GB 显存 NVIDIA GPU）的视频自媒体创作者、口播/知识区 UP 主与个人后期剪辑师。
- **三条核心工作流（假设）**：
  1. **字幕打轴流**：导入成片视频/音频与脚本（TXT/DOCX/SRT）→ 本地或云端 ASR 自动对齐 → 人工复核低置信度/重叠字幕 → 导出 SRT/ASS 并保存工程。
  2. **口播粗剪流**：导入原始长旁白 WAV/视频与可选参考文案 → ASR 对齐与重录检测 → 逐条审核 REVIEW 片段（保留/剪除）→ 导出 Premiere Pro XML 或精简 WAV。
  3. **AI 配音流**：在“快配”快速生成单段旁白并导出 WAV，或在“工程配音”按句精细编辑朗读/音色/停顿/裁切、试听采用候选 → 导出 48kHz 24-bit WAV。

### 1.4 实际支持的平台、窗口尺寸、主题与语言

- **平台**：仅 Windows 10/11 x64（强依赖 Win32 DWM、DPAPI、WASAPI、D3D11、Job Object；`AGENTS.md` 与 `CMakePresets.json` 无 macOS/Linux 目标）。
- **窗口尺寸与缩放**：主窗口默认 `1440×900`，最小 `min(860, desktopWidth) × min(560, desktopHeight - 64)`；设置窗口默认 `900×680`，最小 `760×520`。已在本机 175% DPI 缩放下实测。
- **主题**：仅单一深色主题（`Theme.qml` + `UiTheme` + Win32 `NativeTheme::applyDarkTitleBar`，无浅色模式切换，未读取系统深浅主题偏好）。
- **语言**：简体中文为主（界面文案全部中文硬编码或 `qsTr("中文")`，无多语言翻译切换；TTS 合成支持中文/英语/日语）。

## 二、用户任务清单（按使用频率排序）

1. **T1 — 导入视频/音频与文案/SRT（字幕工作区）**：拖放或文件对话选择素材与文案。
2. **T2 — 执行自动打轴与配置预检**：点击“自动打轴”，检查缺失配置、观察进度并支持取消。
3. **T3 — 播放预览、逐帧微调与字幕人工修轴**：空格播放/暂停、进度条与时间轴定位、编辑字幕文本/起止时间、切分/衔接/撤销重做。
4. **T4 — 调整字幕样式并导出 SRT / ASS**：配置工程字幕样式或新工程默认值，处理重叠后导出。
5. **T5 — 统一工程新建、保存、另存、备份与异常恢复**：`Ctrl+N/O/S/Shift+S`、备份便携工程、恢复未保存草稿。
6. **T6 — 快配（QuickVoicePanel）输入文本、选音色、生成、比较版本与导出 WAV**：单页快速生成口播音频或追加到工程末尾。
7. **T7 — 工程配音（VoiceWorkspace）文稿管理、多角色音色分配、朗读/编排精调与导出**：分句、改发音/语速/增益/停顿/裁切、试听候选、导出整轨或分句 WAV。
8. **T8 — 声音包创建、导入/导出与云端音色库管理**：导入参考录音、审核转写、生成试听并保存 `.scvoice` 声音包或关联百炼云音色。
9. **T9 — 自动粗剪导入旁白、分析、复核 KEEP/REVIEW/CUT 并导出 XML/WAV**：识别重录、逐句试听改判、导出 Premiere FCP7 XML。
10. **T10 — 配置模型服务与云端账号/API Key/用途绑定**：添加百炼/DeepSeek/Moonshot/自定义供应商，暂存密钥、测试连接与绑定用途。
11. **T11 — 管理全局设置、本地推理路径与存储清理**：查看外置模型就绪状态、配置本地 TTS Python/模型目录、扫描并清理缓存与测试残留。
12. **T12 — 多工作区切换、键盘快捷操作、窗口缩放与安全退出**：`Ctrl+1/2/3` 切换工作区、`F1`/`F6` 快捷键、最小窗口布局与未保存关闭保护。
