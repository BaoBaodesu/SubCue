# SubCue Voice Package（Qwen 优先）重构交接

> 更新日期：2026-11-10  
> 当前状态：**P0–P6 的实施和自动化验收已完成；完整 CTest、便携包和启动检查均通过。用户主观听感验收仍需单独进行。**  
> 本文以已读取的源码、测试日志和真实推理审计为依据。旧日志只用于记录当时结果，不代表最新代码已经通过全量验收。

## 1. 目标与范围

目标是将 AI 配音改造成：

- Voice Package 声音包：长期复用的声音身份、参考素材、参考方案、版本、引擎绑定和参数预设。
- Qwen 独立模型进程：按需加载、同模型复用、真实推理、任务取消和异常恢复。
- 快速创建：导入素材、自动分析/转写、推荐参考、真实试听、保存声音包。
- 自由配音与工程配音共用声音包和运行层。
- 工程内保留逐句/批量生成、历史 Take、候选应用、时间轴及工程恢复。

明确不在本轮新增 GPT-SoVITS 或 IndexTTS 适配，不改写字幕、粗剪、统一工程和时间轴，不默认调用百炼付费接口。

## 2. 当前阶段状态

| 阶段 | 状态 | 说明 |
|---|---|---|
| P0：基线与故障定位 | 已完成 | 已定位旧创建入口/状态问题，并打通真实 Qwen 推理基线。 |
| P1：核心运行层 | 已完成 | 单活动 Qwen 长驻进程、模型注册、GPU 调度、进程取消/重启已验证。 |
| P2：Voice Package | 已完成 | SQLite v3、文件资产、版本、绑定、迁移及 `.scvoice formatVersion=1` 已实现。 |
| P3：缓存与存储 | 已完成 | 安全参考特征缓存、跨进程复用、资产保护和清理边界已验证。 |
| P4：工作台与快速创建 | 已完成 | 真实原生 UI、试听资源释放、工程切换和波形裁切均已通过。 |
| P5：工程、Take 与旧数据兼容 | 已完成 | 跨工程、历史 Take、工程恢复、PCM24 导出及完整编辑器回归已验证。 |
| P6：真实验收、全量回归与打包 | 已完成 | 真实工程、完整 CTest、最终打包/启动和资源清理验收均已完成。 |

## 3. 已完成的主要事项

### 3.1 旧创建故障与入口修复

已确认并处理旧版“创建音色无反应”的入口/状态问题，包括错误入口、空声音库按钮不可用、工程切换后创建会话静默结束等。新入口统一为 `VoiceCreationPanel` + `VoiceCreationController`，不再沿用旧三步向导的重复状态。

新流程允许：

- 一次导入一个或多个音频文件。
- 自动整理、质量检查、推荐参考片段。
- 已配置本地 ASR 时自动生成转写草稿。
- 缺少转写时明确提示人工填写，不把“未转写”显示为完整成功。
- 不保存声音包也能先生成真实试听。
- 区分“已验证声音包”和“未验证草稿”，不把即时克隆称为模型训练。

### 3.2 Qwen 模型运行与生命周期

已实现并验证：

- `open` / `batch` / `unload` / `shutdown` 长驻协议。
- 同一模型跨批次复用；同模型不同声音优先复用模型实例。
- GPU 推理单活动任务、CPU 音频处理和任务优先级协调。
- GPU 驱逐、崩溃后重启、进程树取消和工程关闭清理。
- 使用真实模型版本、运行环境和参考输入生成缓存身份。
- 不使用 `torch.cuda.empty_cache()` 冒充模型已经完整卸载。

本地模型保持离线，不从应用下载模型。

### 3.3 Voice Package、版本与导入导出

已实现：

- 稳定的 Voice Package / Voice Version / Reference Scheme / Engine Binding UUID。
- SQLite 保存元数据与引用关系；文件系统保存音频和特征，不把正式音频存入 BLOB。
- 原始参考与裁切派生资产均保留，原始资产先于派生资产提交。
- 新增版本不自动替换默认版本或旧工程引用。
- `.scvoice` ZIP 导入导出、完整性校验、重复导入幂等。
- 本地修改后导入同 ID 的冲突包时创建新 UUID，不覆盖本地修改。
- 特征缓存可恢复、可重算，不作为唯一声音资产。
- 不信任任意 `.pt`/pickle 序列化数据；缓存采用 JSON + safetensors。

主要实现：

- `src/core/tts/voice_package_types.h`
- `src/core/tts/voice_package_store.{h,cpp}`
- `src/core/tts/voice_package_archive.{h,cpp}`
- `src/core/tts/voice_library.{h,cpp}`：旧接口兼容门面。
- `src/app/voice_package_controller.{h,cpp}`
- `src/app/voice_creation_controller.{h,cpp}`

### 3.4 参考素材自动分析、缓存和资产保护

已实现并验证：

- 素材去重、静音/解码/质量检查、派生 WAV 和参考推荐。
- Qwen 参考条件的内存/磁盘缓存；模型、参考哈希、转写、参考语言及处理身份纳入缓存键。
- 损坏或不兼容的特征缓存删除后重算。
- ASR、VAD、波形等复用现有有容量上限的 AnalysisCache。
- 试听临时文件与正式工程音频分离。
- 清理不碰声音库资产、迁移备份、工程音频和历史 Take。

跨进程真实证据中，第一批参考条件为 `computed`，第二个进程为 `disk`。这只表示参考特征跨进程复用，不表示模型权重跨进程常驻。

### 3.5 原生工作台、日语参考与真实试听

已实现统一 AI 配音工作台，包含声音包选择、自由文本、工程文稿、句级候选、播放和波形区域。

近期修复：

- 创建按钮和保存按钮的原生窗口点击、弹窗查找及滚动定位。
- 保存后的列表刷新、默认版本和当前选择同步。
- 新增 ComboBox 的显式信号参数；语言下拉框使用 `languageIndex`，避免覆盖素材的 `index`。
- 真实 UI 用例以每次点击前的试听事件数为基线，等待新事件，不把自动试听旧信号当成新手动任务。
- 波形面板高度不足导致波形越出列表、鼠标误落滚动条的问题已修复；保留正常滚动功能。
- 波形必须完整处于列表可视区域内的边界断言已加入。

最新原生真实 UI 已覆盖：本地自动日语转写、人工核对参考文本、选择日语参考、生成中文真实试听、播放状态、保存已验证声音包、导出 `.scvoice`、再次生成，以及将归档导入独立 SQLite 后恢复。

自动 ASR 的结果是草稿；测试随后使用审核过的完整日语文本进行人工修正。这不是“ASR 已逐字无误”的证明。

### 3.6 工程、Take 与导出

已验证：

- 同一全局声音版本在两个工程中复用。
- 每个工程保存独立的参考资产副本和关联 ID。
- 逐句/批量生成、候选应用、局部重生成，已应用音频不被覆盖。
- 新身份字段 `voicePackageId`、`referenceSchemeId`、`engineBindingId` 纳入候选与工程状态指纹。
- 旧任务继续使用旧指纹规则；新身份存在时使用新规则。
- 工程保存、关闭、重新打开后，引用、Take 和导出结果恢复。
- 正式导出为 WAV、48 kHz、24-bit PCM、单声道。
- 直接检查 WAV 头验证位深，没有把 FFmpeg 内部 32-bit 解码缓冲区误当成文件位深。

### 3.7 自动语种识别的有限扩展

为声音参考分析增加了可选 `AsrRequest.language`；现有字幕识别仍默认中文。仅 Qwen 声音参考使用官方接口的自动语种识别，并将识别出的语种传给 Forced Aligner。

- 请求语种纳入 ASR 缓存键。
- 本地 Qwen ASR 已实际返回日语参考草稿。
- 没有为 FunASR 或其它引擎虚构相同的跨语言能力。

## 4. 已取得的验证结果

| 验证 | 实际结果 | 证据 |
|---|---|---|
| 最新真实 Voice Package 完整工程流程 | 3 passed，0 failed，363571 ms | `out/validation/voice-package-20261107/p6-real-tests.txt` |
| 真实原生 UI、试听释放与工程切换 | 3 passed，0 failed，95334 ms | `out/validation/voice-package-20261107/p6-ui-resource.utf8.txt` |
| 原生波形裁切和九种窗口尺寸 | 3 passed，0 failed，42174 ms | `out/validation/voice-package-20261107/p4-native.txt` |
| 工程存储兼容 | 35 passed，0 failed，2 skipped | `out/validation/voice-package-20261107/p6-project-store-fixed.txt` |
| ASR 队列及默认行为 | 22 passed，0 failed，5 skipped | `out/validation/voice-package-20261107/p6-asr-fixed.txt` |
| 独立完整编辑器回归 | 85 passed，0 failed，12 skipped，96791 ms | `out/validation/voice-package-20261107/p5-editor-final.utf8.txt` |
| **最终全量 CTest** | **42/42 passed，0 failed，138.33 秒** | `out/validation/voice-package-20261107/p6-ctest-final.txt` |
| Python Worker、离线与 TTS 规则 | 29 tests，OK | `out/validation/voice-package-20261107/p6-python.txt` |
| 最终目录打包、两种启动及重复启动 | 全部通过 | `p6-package-focused.txt`、`p6-package-validation.txt`（同目录） |

普通 CTest 中显式选择跳过的真实模型用例不计入真实验收，真实结果由单独脚本提供。编辑器回归中的 12 项 skip 不能写成已执行通过。

### 4.1 真实 UI 审计和截图

目录：

`out/validation/voice-package-20261107/p6-ui/3c58e6b8-0a74-40c7-a3d7-b5495dddee85/`

包含：

- `audit.json`：本地 ASR 来源、日语参考、中文输出、模型版本、音频质量、缓存和显存诊断。
- `creation.png`：日语参考、修正后的参考文本和“保存已验证声音包”。
- `free-voice.png`：保存后再次真实生成。
- `voice.scvoice`：实际导出的声音包。

审计中 `warnings` 为空，且 `diagnostics.referenceLanguage=Japanese`、`diagnostics.language=Chinese`。新试听和工程切换时先同步释放旧播放器，最新日志没有再出现 `QTemporaryDir` 清理警告。音频真实生成成功，但 `humanAudioAccepted=false`，不能据此宣称用户已认可音质。

### 4.2 真实工程与性能审计

`out/validation/voice-package-20261107/p6-real/11570d29-1c9c-4297-b81c-2618801f4636/audit.json`

已记录：

- 创建试听（含冷启动）约 28.241 秒。
- 20 句连续生成总计约 221.525 秒。
- 本次真实任务 `elapsedMs` 范围为 9.311–12.436 秒，不代表所有文本均有相同耗时。
- 本次任务中最高峰值 reserved 为 4,387,241,984 字节，约 4.086 GiB。
- 真实任务诊断包含模型加载次数、缓存命中和参考语种。

跨进程缓存证据：

`out/validation/voice-package-20261107/p3-real-cache/9db2ef37-312f-42de-86c5-f98fb25adb8c/audit.json`

两批均生成真实 WAV；峰值 reserved 分别约 3.19 GiB 和 3.15 GiB。

## 5. 最终交付与剩余边界

### 5.1 最终构建、打包与启动均已完成

- 最新代码的所有 C++ 目标已构建，最终串行全量 CTest 为 42/42 通过。
- 真实 Voice Package 全流程已在最新代码上重跑并通过。
- 试听切换和工程切换的播放器释放已修复，最新真实 UI 不再出现临时目录清理警告。
- 最终便携目录为 `dist/windows-x64-cuda/`。
- `SubCuePackagingTests`、`SubCueStartupTest`、`SubCueRoughCutStartupTest` 已在最终目录分别执行并通过；源码与便携包各做了五轮重复启动。
- 便携目录验收证据为 `p6-package-focused.txt` 和 `p6-package-validation.txt`；早期空匹配日志不作为通过依据。

压缩运行时与许可证已随包部署并进入清单：`z.dll`、`bz2.dll`、`liblzma.dll`、`zstd.dll`，以及 minizip-ng、zlib、bzip2、liblzma、zstd 的许可证；liblzma 另附完整的 `COPYING.0BSD`。CUDA 13 的 cuBLAS、cuBLASLt、cuDART 保留。

### 5.2 最终包大小

最终目录实际文件总量为 **5,103,057,101 字节，约 4.7526 GiB**，低于 4.8 GiB 目标，余量约 48.6 MiB。

- `torch/`：3,808,863,192 字节，约 3.5473 GiB，占 74.64%。
- 根目录 `cublas*.dll`：507,257,056 字节，约 483.76 MiB，占 9.94%。

`package-size.txt` 的统计不包含随后生成的少量包元数据，因此这里以最终目录的实际文件总量为准。不要为缩小包体积删除离线推理必需的 CUDA 运行时。CPU/Debug 包未在本轮重新验收。

### 5.3 发布部署边界

当前真实 Qwen TTS 使用外部环境：

- Python：`E:/AIModels/TTS/.venv/Scripts/python.exe`
- 模型：`E:/AIModels/TTS/models/Qwen3-TTS/Qwen3-TTS-12Hz-0.6B-Base`
- 模型版本：`sha256:6524443418213bc4340e475e11f3ce0485b4fba868b5388dedd3164b5f9dfe86`

ASR 使用 `.venv-inference/` 和外部 `E:/AIModels/ASR/models`。声音包不包含共享基础模型。当前 CUDA 便携包包含 ASR 推理运行时，但不能据此声称新机器上的 Qwen TTS 无需安装外部 Python 环境和模型。

若后续目标包含“全新机器开箱即用的 Qwen TTS”，还需要另行的环境部署方案；不得把外部模型权重复制到声音包或提交到仓库。

### 5.4 用户听感验收仍需单独进行

当前测试使用虚拟音频设备验证播放状态和音频内容结构，没有代替用户进行主观听感验收。中文内容、音色相似度、情绪、跨语言自然度仍需用户实际试听确认。

## 6. 关键实现文件

| 范围 | 文件 |
|---|---|
| 应用入口与上下文 | `src/app/main.cpp`、`src/app/application_context.{h,cpp}` |
| Qwen 运行与注册 | `src/core/tts/local_tts_runtime.{h,cpp}`、`src/core/tts/model_registry.{h,cpp}`、`src/core/tts/local_tts_provider.{h,cpp}` |
| GPU/进程生命周期 | `src/core/inference/inference_manager.{h,cpp}`、`src/core/inference/inference_process_group.{h,cpp}` |
| Voice Package | `src/core/tts/voice_package_*.{h,cpp}` |
| 兼容门面 | `src/core/tts/voice_library.{h,cpp}` |
| 快速创建和声音库控制器 | `src/app/voice_creation_controller.{h,cpp}`、`src/app/voice_package_controller.{h,cpp}` |
| 工作台与弹窗 | `src/app/qml/VoiceWorkspace.qml`、`VoiceCreationPanel.qml`、`VoicePackagePanel.qml`、`VoiceLibraryDialog.qml`、`AppRouter.qml` |
| 工程与 Take | `src/app/voice_studio_controller.{h,cpp}`、`src/app/tts_task_controller.cpp`、`src/core/project/project_store.cpp`、`src/core/tts/voice_document.cpp` |
| 存储清理 | `src/core/settings/storage_cleaner.{h,cpp}` |
| ASR 自动语种 | `src/core/asr/asr_types.h`、`src/core/asr/local_python_asr_service.cpp`、`tools/asr_python_worker.py` |
| Qwen Worker | `tools/tts_python_worker.py` |
| 打包 | `cmake/PackageWindows.cmake`、`tests/cpp/test_packaging.cpp`、`licenses/NOTICE.txt`、`docs/third-party-licenses.md` |
| 真实验收 | `tests/cpp/test_voice_package_real.cpp`、`test_voice_package_ui_real.cpp`、`test_editor_integration.cpp` |

## 7. 后续维护与复查

1. 后续代码变更先运行相关定向测试，再按实际影响执行真实 UI 或真实工程验收。
2. 发布前重新执行完整 CUDA 构建、全量 CTest 和打包启动检查，不复用旧包或旧日志作为新版本的证明。
3. 保留现有声音包、历史 Take、工程音频和模型资产；新引擎扩展另开任务，不改变本轮已验证的 Qwen 行为。

辅助脚本位于 `out/validation/voice-package-20261107/`：

- `p6-build.cmd`：相关 C++ 目标构建。
- `p4-native.cmd`：原生窗口波形和布局验收。
- `p6-ui.cmd`：真实 Qwen 原生 UI 验收。
- `p5-editor.cmd`：完整编辑器回归。
- `p6-real.cmd`：真实工程、跨工程、Take、恢复和 20 句性能流程。
- `p6-ctest.cmd`：完整或指定名称的 CTest；筛选结果必须实际匹配并运行测试。

## 8. 保留边界与注意事项

- 当前改动尚未提交 Git，也未推送。
- `third_party/whisper.cpp` 的既有修改不要碰。
- 保留 `vcpkg.json` 中的 FFmpeg 和 minizip-ng，不要卸载或手工回退依赖。
- `vcpkg_installed/` 中有依赖安装/构建产生的大量变化，不要手工清理或回退。
- 保留 `out/validation/voice-package-20261107/` 下的证据，不要为清理空间删除。
- 不修改或读取凭据文件；不下载模型；不修改既有模型权重。
- 任何清理只能先使用 `tools/clean-workspace.ps1` 的预览流程或应用内 StorageCleaner。
- 保留 CUDA 13 必需 DLL 和 Qt Basic 风格，不引入其它主题。
- 不把 Mock 音频、命令返回成功、单元测试、skip 或空测试匹配当成真实功能验收。
- 本次交付后没有仍在运行的后台任务。