#include "voice_creation_controller.h"

#include "application_context.h"
#include "cache/analysis_cache.h"
#include "asr/asr_provider_catalog.h"
#include "asr/asr_provider_factory.h"
#include "inference/inference_manager.h"
#include "project_session.h"
#include "settings/model_locator.h"
#include "tts/audio_quality.h"
#include "tts/model_registry.h"
#include "tts/reference_samples.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtGui/QGuiApplication>
#include <QtGui/QInputMethod>

namespace subcue {
namespace {

QString languageHint(const QString &transcript)
{
    for (const auto &ch : transcript) {
        const auto code = ch.unicode();
        if (code >= 0x3040 && code <= 0x30FF) return QStringLiteral("Japanese");
    }
    bool latin = false, cjk = false;
    for (const auto &ch : transcript) {
        const auto code = ch.unicode();
        if (code >= 0x4E00 && code <= 0x9FFF) cjk = true;
        else if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z')) latin = true;
    }
    if (cjk) return QStringLiteral("Chinese");
    if (latin) return QStringLiteral("English");
    return {};
}

} // namespace

VoiceCreationController::VoiceCreationController(ApplicationContext *context, ProjectSession *session, QString path, QObject *parent)
    : QObject(parent), context_(context), session_(session),
      store_(path.isEmpty() ? QFileInfo(context->settingsManager.path()).absoluteDir().filePath(QStringLiteral("voices.sqlite")) : std::move(path))
{
    const auto bundled = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("inference/tts_python_worker.py"));
    workerPath_ = QFileInfo::exists(bundled) ? bundled : QDir(QString::fromUtf8(SUBCUE_PROJECT_ROOT)).filePath(QStringLiteral("tools/tts_python_worker.py"));
    connect(session_, &ProjectSession::aboutToChange, this, &VoiceCreationController::cancelAndWait);
    if (!store_.initialize(&status_)) warning_ = true;
}

VoiceCreationController::~VoiceCreationController() { cancelAndWait(); }

void VoiceCreationController::cancel() { cancel_ = true; }

void VoiceCreationController::cancelAndWait()
{
    cancel_ = true;
    emit previewResetRequested();
    task_.waitForFinished(); ++epoch_; busy_ = false;
    sampleDirectory_.reset(); previewDirectory_.reset();
    previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {}; previewForCreation_ = false;
    creating_ = false; promptIndex_ = -1; samples_.clear();
    status_ = QStringLiteral("创建已取消，已保存的声音包保留。"); warning_ = true;
    emit changed();
}

bool VoiceCreationController::canAudition() const
{
    if (!creating_ || busy_ || promptIndex_ < 0 || promptIndex_ >= samples_.size()) return false;
    const auto sample = samples_[promptIndex_].toMap();
    return !sample.contains(QStringLiteral("error"))
        && !sample.value(QStringLiteral("transcript")).toString().trimmed().isEmpty()
        && sample.value(QStringLiteral("quality")).toMap().value(QStringLiteral("peak")).toDouble() > 0;
}

void VoiceCreationController::begin()
{
    if (busy_) { warning_ = true; status_ = QStringLiteral("请等待或取消当前操作。"); emit changed(); return; }
    emit previewResetRequested();
    targetPackageId_.clear();
    sampleDirectory_.reset(); previewDirectory_.reset(); samples_.clear(); previewPath_.clear(); previewSha256_.clear();
    previewModelVersion_.clear(); previewDiagnostics_ = {}; previewForCreation_ = false; savedPackageId_.clear();
    creating_ = true; warning_ = false; promptIndex_ = -1;
    status_ = QStringLiteral("添加参考音频，分析后生成真实试听，再保存声音包。"); emit changed();
}

void VoiceCreationController::beginVersion(const QString &packageId)
{
    if (QUuid(packageId).isNull() || !store_.packageSnapshot(packageId)) {
        warning_ = true; status_ = QStringLiteral("声音包不存在或标识无效，无法新增版本。"); emit changed(); return;
    }
    begin();
    if (!creating_) return;
    targetPackageId_ = packageId;
    status_ = QStringLiteral("为现有声音包添加参考和新版本；默认版本及旧工程引用保持不变。"); emit changed();
}

void VoiceCreationController::prepareSamples(const QList<QUrl> &files, bool split)
{
    if (busy_ || !creating_) { warning_ = true; status_ = QStringLiteral("请先开始新的声音创建，或等待当前操作结束。"); emit changed(); return; }
    if (files.isEmpty()) { warning_ = true; status_ = QStringLiteral("请选择参考音频文件。"); emit changed(); return; }
    sampleDirectory_ = std::make_shared<QTemporaryDir>();
    if (!sampleDirectory_->isValid()) { warning_ = true; status_ = QStringLiteral("无法创建参考临时目录。"); emit changed(); return; }
    QStringList paths;
    for (const auto &file : files) {
        if (!file.isLocalFile()) { warning_ = true; status_ = QStringLiteral("参考素材必须是本地文件。"); emit changed(); return; }
        paths.append(file.toLocalFile());
    }
    busy_ = true; cancel_ = false; warning_ = false; status_ = split ? QStringLiteral("正在拆分和检查参考素材…") : QStringLiteral("正在导入参考素材…");
    const auto epoch = ++epoch_; const QPointer<VoiceCreationController> self(this); const auto directory = sampleDirectory_; auto *cancel = &cancel_;
    task_ = context_->submitAudioProcessing([self, epoch, paths, directory, split, cancel] {
        QString error; QJsonArray prepared;
        try { prepared = ReferenceSamples::prepare(paths, directory->path(), &error, cancel, {}, split); }
        catch (...) { error = QStringLiteral("参考素材处理失败。"); }
        if (self) QMetaObject::invokeMethod(self.data(), [self, epoch, prepared, error] {
            if (!self || self->epoch_ != epoch) return;
            self->busy_ = false;
            self->samples_ = prepared.toVariantList(); self->promptIndex_ = -1;
            self->warning_ = !error.isEmpty() || self->samples_.isEmpty();
            self->status_ = self->samples_.isEmpty() ? error : QStringLiteral("已导入 %1 段参考，下一步自动分析。").arg(self->samples_.size());
            emit self->changed(); emit self->finished(!self->warning_);
        }, Qt::QueuedConnection);
    });
    emit changed();
}

void VoiceCreationController::analyze()
{
    if (busy_) { warning_ = true; status_ = QStringLiteral("请等待或取消当前分析。"); emit changed(); return; }
    if (!creating_ || samples_.isEmpty()) { warning_ = true; status_ = QStringLiteral("请先导入参考音频。"); emit changed(); return; }
    busy_ = true; cancel_ = false; warning_ = false; status_ = QStringLiteral("正在分析音频…"); emit changed();
    const auto settings = context_->settings;
    const auto provider = AsrProviderFactory::providerIdFromSettings(settings);
    const bool local = provider == QLatin1String("qwen3") || provider == QLatin1String("funasr");
    const auto python = settings.value(QStringLiteral("localAsrPython")).toString();
    const bool asrReady = local && QFileInfo(python.isEmpty() || python == QLatin1String("python") ? QString::fromUtf8(SUBCUE_PROJECT_INFERENCE_PYTHON) : python).isFile()
        && ModelLocator::modelReady(ModelLocator::directoryFor(AsrProviderCatalog::byId(provider).modelKind, settings))
        && (provider != QLatin1String("qwen3") || ModelLocator::modelReady(ModelLocator::directoryFor(ModelKind::Qwen3ForcedAligner, settings)));
    const auto inputs = samples_; const auto epoch = ++epoch_; const QPointer<VoiceCreationController> self(this); auto *cancel = &cancel_;
    task_ = context_->submitAudioProcessing([self, epoch, inputs, settings, asrReady, cancel] {
        QVariantList updated = inputs; QString error;
        try {
            std::unique_ptr<IAsrService> service;
            std::optional<InferenceManager::Lease> lease;
            if (asrReady) {
                lease = InferenceManager::instance().acquire(cancel, -1, QStringLiteral("声音包参考分析"), {}, 3);
                if (lease) service = AsrProviderFactory(nullptr).create(settings, {});
            }
            for (int index = 0; index < updated.size(); ++index) {
                if (cancel->load()) break;
                auto sample = updated[index].toMap();
                if (sample.contains(QStringLiteral("error"))) continue;
                QString qualityError;
                AnalysisCache cache;
                const auto key = cache.keyFor(sample.value(QStringLiteral("referencePath")).toString(),
                    QStringLiteral("audio-quality"), {}, {{QStringLiteral("reviewVersion"), 1}}, QStringLiteral("voice-reference-v1"), cancel);
                std::optional<QJsonObject> review;
                if (std::holds_alternative<QString>(key)) {
                    review = cache.load(std::get<QString>(key));
                    if (review && review->value(QStringLiteral("sha256")).toString()
                        != sample.value(QStringLiteral("referenceSha256")).toString()) review.reset();
                }
                const bool cacheHit = review.has_value();
                if (!review) {
                    const auto quality = AudioQuality::inspect(sample.value(QStringLiteral("referencePath")).toString(), &qualityError, cancel);
                    if (quality && quality->peak > 0) review = quality->referenceReview();
                    if (quality && review && std::holds_alternative<QString>(key)) (void)cache.store(std::get<QString>(key), *review);
                    if (!quality || quality->peak == 0) {
                        sample.insert(QStringLiteral("error"), qualityError.isEmpty() ? QStringLiteral("音频全为静音或无法解码") : qualityError);
                        sample.insert(QStringLiteral("analysisState"), QStringLiteral("failed")); updated[index] = sample; continue;
                    }
                }
                sample.insert(QStringLiteral("quality"), review->toVariantMap());
                sample.insert(QStringLiteral("analysisCacheHit"), cacheHit);
                auto transcript = sample.value(QStringLiteral("transcript")).toString().trimmed();
                if (transcript.isEmpty() && service) {
                    const auto language = settings.value(QStringLiteral("asrProvider")) == QLatin1String("qwen3")
                        ? QStringLiteral("Auto") : QStringLiteral("Chinese");
                    const auto result = service->transcribe({sample.value(QStringLiteral("referencePath")).toString(), cancel, {}, true, language});
                    if (std::holds_alternative<Transcript>(result)) {
                        for (const auto &word : std::get<Transcript>(result).words) transcript += word.text;
                        transcript = transcript.trimmed(); sample.insert(QStringLiteral("transcript"), transcript);
                        sample.insert(QStringLiteral("transcriptOrigin"), QStringLiteral("local-asr"));
                    } else {
                        sample.insert(QStringLiteral("transcriptError"), std::get<AppError>(result).userMessage());
                    }
                }
                if (transcript.isEmpty()) {
                    sample.insert(QStringLiteral("transcriptWarning"), service
                        ? QStringLiteral("自动转写未完成，请手工核对参考文本与语言。")
                        : QStringLiteral("未配置可用本地 ASR，请手工填写参考文本与语言。"));
                }
                const auto hint = languageHint(transcript);
                sample.insert(QStringLiteral("detectedLanguage"), hint);
                if (!hint.isEmpty()) sample.insert(QStringLiteral("referenceLanguage"), hint);
                sample.insert(QStringLiteral("analysisState"), transcript.isEmpty() ? QStringLiteral("needs-transcript") : QStringLiteral("analyzed"));
                updated[index] = sample;
            }
        } catch (...) { error = QStringLiteral("分析参考素材时发生异常，已完成的结果保留。"); }
        int best = -1; double bestScore = -1e9;
        for (int index = 0; index < updated.size(); ++index) {
            const auto sample = updated[index].toMap();
            if (sample.contains(QStringLiteral("error"))) continue;
            const auto duration = sample.value(QStringLiteral("endSeconds")).toDouble() - sample.value(QStringLiteral("startSeconds")).toDouble();
            double score = sample.value(QStringLiteral("transcript")).toString().trimmed().isEmpty() ? 0 : 100;
            if (duration >= 6 && duration <= 12) score += 20; else if (duration >= 3 && duration <= 20) score += 10;
            if (score > bestScore) { bestScore = score; best = index; }
        }
        if (self) QMetaObject::invokeMethod(self.data(), [self, epoch, updated, error, best, cancel] {
            if (!self || self->epoch_ != epoch) return;
            const bool needsTranscript = best >= 0 && updated[best].toMap().value(QStringLiteral("transcript")).toString().trimmed().isEmpty();
            self->busy_ = false; self->samples_ = updated; self->promptIndex_ = best;
            self->warning_ = best < 0 || needsTranscript || !error.isEmpty() || cancel->load();
            self->status_ = best < 0 ? QStringLiteral("没有可用参考，请检查素材。")
                : needsTranscript ? QStringLiteral("音频已分析，请核对默认参考的转写与语言。")
                                  : QStringLiteral("分析完成，已选择第 %1 段作为默认参考。").arg(best + 1);
            emit self->changed(); emit self->finished(!self->warning_);
        }, Qt::QueuedConnection);
    });
}

void VoiceCreationController::setPrompt(int index)
{
    if (busy_ || index < 0 || index >= samples_.size() || samples_[index].toMap().contains(QStringLiteral("error"))) return;
    if (index != promptIndex_) {
        previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    }
    promptIndex_ = index; warning_ = false; status_ = QStringLiteral("已选择第 %1 段作为默认参考。").arg(index + 1); emit changed();
}

void VoiceCreationController::editTranscript(int index, const QString &text, const QString &language)
{
    if (busy_ || index < 0 || index >= samples_.size() || text.size() > 65536) return;
    auto sample = samples_[index].toMap(); sample.insert(QStringLiteral("transcript"), text);
    sample.insert(QStringLiteral("transcriptOrigin"), QStringLiteral("manual"));
    sample.remove(QStringLiteral("transcriptWarning")); sample.remove(QStringLiteral("transcriptError"));
    if (QStringList{QStringLiteral("Chinese"), QStringLiteral("English"), QStringLiteral("Japanese")}.contains(language))
        sample.insert(QStringLiteral("referenceLanguage"), language);
    sample.insert(QStringLiteral("analysisState"), text.trimmed().isEmpty() ? QStringLiteral("needs-transcript") : QStringLiteral("analyzed"));
    samples_[index] = sample;
    previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    warning_ = text.trimmed().isEmpty();
    status_ = warning_ ? QStringLiteral("请填写与参考音频一致的转写。") : QStringLiteral("参考文本与语言已更新，请生成真实试听。");
    emit changed();
}

namespace {

QJsonObject packageVersion(const QVariantList &samples, int promptIndex, const QString &modelId,
    const QString &modelVersion, const QJsonObject &diagnostics, const QString &audioSha)
{
    QJsonArray schemes;
    const auto append = [&](const QVariantMap &sample) {
        if (sample.contains(QStringLiteral("error")) || sample.value(QStringLiteral("quality")).toMap().value(QStringLiteral("peak")).toDouble() <= 0) return;
        const auto language = sample.value(QStringLiteral("referenceLanguage")).toString();
        const auto originalId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QJsonObject original{{QStringLiteral("id"), originalId},
            {QStringLiteral("sourcePath"), sample.value(QStringLiteral("sourcePath")).toString()},
            {QStringLiteral("sha256"), sample.value(QStringLiteral("sourceSha256")).toString()},
            {QStringLiteral("kind"), QStringLiteral("original")}};
        const QJsonObject range{{QStringLiteral("startSeconds"), sample.value(QStringLiteral("startSeconds")).toDouble()},
            {QStringLiteral("endSeconds"), sample.value(QStringLiteral("endSeconds")).toDouble()},
            {QStringLiteral("sourceSampleRate"), sample.value(QStringLiteral("sourceSampleRate")).toInt()},
            {QStringLiteral("sourceStartSample"), sample.value(QStringLiteral("sourceStartSample")).toString()},
            {QStringLiteral("sourceEndSample"), sample.value(QStringLiteral("sourceEndSample")).toString()}};
        const QJsonObject asset{{QStringLiteral("sourcePath"), sample.value(QStringLiteral("referencePath")).toString()},
            {QStringLiteral("kind"), QStringLiteral("derived")}, {QStringLiteral("sourceAssetId"), originalId},
            {QStringLiteral("sourceRange"), range}};
        const QJsonObject processing{{QStringLiteral("analysisState"), sample.value(QStringLiteral("analysisState")).toString()},
            {QStringLiteral("promptSelected"), sample.value(QStringLiteral("promptSelected")).toBool()}};
        schemes.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("参考 %1").arg(QFileInfo(sample.value(QStringLiteral("sourcePath")).toString()).fileName())},
            {QStringLiteral("transcript"), sample.value(QStringLiteral("transcript")).toString()},
            {QStringLiteral("language"), language.isEmpty() ? QStringLiteral("Chinese") : language},
            {QStringLiteral("processing"), processing},
            {QStringLiteral("quality"), QJsonObject::fromVariantMap(sample.value(QStringLiteral("quality")).toMap())},
            {QStringLiteral("assets"), QJsonArray{asset, original}}});
    };
    for (int index = 0; index < samples.size(); ++index) {
        auto sample = samples[index].toMap(); sample.insert(QStringLiteral("promptSelected"), index == promptIndex);
        if (index == promptIndex) append(sample);
    }
    for (int index = 0; index < samples.size(); ++index) {
        auto sample = samples[index].toMap(); sample.insert(QStringLiteral("promptSelected"), index == promptIndex);
        if (index != promptIndex) append(sample);
    }
    const auto prompt = samples[promptIndex].toMap();
    QJsonObject verification;
    verification.insert(QStringLiteral("state"), audioSha.isEmpty() ? QStringLiteral("unverified") : QStringLiteral("verified"));
    verification.insert(QStringLiteral("audioSha256"), audioSha);
    verification.insert(QStringLiteral("modelVersion"), modelVersion);
    verification.insert(QStringLiteral("diagnostics"), diagnostics);
    const auto language = prompt.value(QStringLiteral("referenceLanguage")).toString();
    QJsonObject metadata;
    metadata.insert(QStringLiteral("qualityState"), QStringLiteral("approved"));
    metadata.insert(QStringLiteral("quality"), QJsonObject::fromVariantMap(prompt.value(QStringLiteral("quality")).toMap()));
    metadata.insert(QStringLiteral("referenceText"), prompt.value(QStringLiteral("transcript")).toString());
    metadata.insert(QStringLiteral("referenceLanguage"), language.isEmpty() ? QStringLiteral("Chinese") : language);
    metadata.insert(QStringLiteral("verification"), verification);
    QJsonObject binding;
    binding.insert(QStringLiteral("engine"), QStringLiteral("qwen-local"));
    binding.insert(QStringLiteral("modelId"), modelId);
    binding.insert(QStringLiteral("modelVersion"), modelVersion);
    binding.insert(QStringLiteral("status"), audioSha.isEmpty() ? QStringLiteral("unverified") : QStringLiteral("verified"));
    binding.insert(QStringLiteral("config"), verification);
    QJsonObject preset;
    preset.insert(QStringLiteral("name"), QStringLiteral("默认"));
    preset.insert(QStringLiteral("engine"), QStringLiteral("qwen-local"));
    preset.insert(QStringLiteral("parameters"), QJsonObject{{QStringLiteral("seed"), 12345}});
    QJsonObject version;
    version.insert(QStringLiteral("metadata"), metadata);
    version.insert(QStringLiteral("schemes"), schemes);
    version.insert(QStringLiteral("bindings"), QJsonArray{binding});
    version.insert(QStringLiteral("presets"), QJsonArray{preset});
    return version;
}

} // namespace

void VoiceCreationController::generateAudition(const QString &text, const QString &python, const QString &directory, const QString &language)
{
    if (!canAudition()) { warning_ = true; status_ = QStringLiteral("请先完成分析，并核对默认参考的转写。"); emit changed(); return; }
    const auto sample = samples_[promptIndex_].toMap();
    const auto voiceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject settings = context_->settings;
    auto engines = settings.value(QStringLiteral("ttsEngines")).toObject();
    auto qwen = engines.value(QStringLiteral("qwen")).toObject();
    if (!python.trimmed().isEmpty()) qwen.insert(QStringLiteral("python"), python.trimmed());
    if (!directory.trimmed().isEmpty()) qwen.insert(QStringLiteral("directory"), directory.trimmed());
    engines.insert(QStringLiteral("qwen"), qwen); settings.insert(QStringLiteral("ttsEngines"), engines);
    generate(sample, voiceId, voiceId, text.isEmpty() ? QStringLiteral("这是新建声音包的真实试听。") : text,
        language, settings, true);
}

void VoiceCreationController::generateFromVersion(const QVariantMap &version, int schemeIndex, const QString &text,
    const QString &language, const QString &python, const QString &directory)
{
    if (busy_) { warning_ = true; status_ = QStringLiteral("请等待或取消当前试听。"); emit changed(); return; }
    if (text.trimmed().isEmpty() || !QStringList{QStringLiteral("Chinese"), QStringLiteral("English"), QStringLiteral("Japanese")}.contains(language)) {
        warning_ = true; status_ = QStringLiteral("请输入试听文本并选择中文、日语或英语。"); emit changed(); return;
    }
    const auto metadata = version.value(QStringLiteral("metadata")).toMap();
    const auto provider = metadata.value(QStringLiteral("provider")).toString();
    bool supported = provider.isEmpty() || provider == QLatin1String("qwen-local");
    const auto bindings = version.value(QStringLiteral("bindings")).toList();
    if (!bindings.isEmpty()) {
        supported = false;
        for (const auto &binding : bindings) supported |= binding.toMap().value(QStringLiteral("engine")).toString() == QLatin1String("qwen-local");
    }
    if (!supported) { warning_ = true; status_ = QStringLiteral("第一轮自由试听仅支持 Qwen 声音绑定，未切换其它引擎。"); emit changed(); return; }
    QVariantMap sample;
    QString assetId;
    const auto schemes = version.value(QStringLiteral("schemes")).toList();
    int selectedScheme = schemeIndex >= 0 && schemeIndex < schemes.size() ? schemeIndex : -1;
    if (selectedScheme < 0) {
        const auto defaultId = version.value(QStringLiteral("defaultSchemeId")).toString();
        for (int index = 0; index < schemes.size(); ++index) {
            if (schemes[index].toMap().value(QStringLiteral("id")).toString() == defaultId) { selectedScheme = index; break; }
        }
    }
    if (selectedScheme >= 0) {
        const auto scheme = schemes[selectedScheme].toMap();
        const auto assets = scheme.value(QStringLiteral("assets")).toList();
        if (!assets.isEmpty()) {
            const auto asset = assets.first().toMap();
            sample.insert(QStringLiteral("referencePath"), store_.resolveAssetPath(asset.value(QStringLiteral("path")).toString()));
            sample.insert(QStringLiteral("referenceSha256"), asset.value(QStringLiteral("sha256")).toString());
            assetId = asset.value(QStringLiteral("id")).toString();
        }
        sample.insert(QStringLiteral("transcript"), scheme.value(QStringLiteral("transcript")).toString());
        sample.insert(QStringLiteral("referenceLanguage"), scheme.value(QStringLiteral("language")).toString());
    } else {
        sample.insert(QStringLiteral("referencePath"), version.value(QStringLiteral("referencePath")).toString());
        sample.insert(QStringLiteral("referenceSha256"), version.value(QStringLiteral("referenceSha256")).toString());
        sample.insert(QStringLiteral("transcript"), metadata.value(QStringLiteral("referenceText")).toString());
        sample.insert(QStringLiteral("referenceLanguage"), metadata.value(QStringLiteral("referenceLanguage")).toString());
        assetId = version.value(QStringLiteral("referenceAssetId")).toString();
    }
    if (sample.value(QStringLiteral("transcript")).toString().trimmed().isEmpty()) {
        warning_ = true; status_ = QStringLiteral("所选参考方案缺少转写，请先在声音创建中补齐。"); emit changed(); return;
    }
    QJsonObject settings = context_->settings;
    auto engines = settings.value(QStringLiteral("ttsEngines")).toObject();
    auto qwen = engines.value(QStringLiteral("qwen")).toObject();
    if (!python.trimmed().isEmpty()) qwen.insert(QStringLiteral("python"), python.trimmed());
    if (!directory.trimmed().isEmpty()) qwen.insert(QStringLiteral("directory"), directory.trimmed());
    engines.insert(QStringLiteral("qwen"), qwen); settings.insert(QStringLiteral("ttsEngines"), engines);
    generate(sample, version.value(QStringLiteral("id")).toString(), assetId, text, language, settings, false);
}

void VoiceCreationController::generate(const QVariantMap &sample, const QString &voiceVersionId, const QString &referenceAssetId,
    const QString &text, const QString &language, QJsonObject engineSettings, bool forCreation)
{
    const auto model = TtsModelRegistry::qwenBase(engineSettings);
    if (model.python.isEmpty() || model.directory.isEmpty()) { warning_ = true; status_ = QStringLiteral("请先在设置中配置 Qwen Python 和模型目录。"); emit changed(); return; }
    const auto spoken = text.trimmed();
    if (spoken.isEmpty() || spoken.size() > 4096) { warning_ = true; status_ = QStringLiteral("试听文本需为 1～4096 字符。"); emit changed(); return; }
    const auto auditionRoot = QFileInfo(context_->settingsManager.path()).absoluteDir().filePath(QStringLiteral("voice-auditions"));
    if (!QDir().mkpath(auditionRoot)) { warning_ = true; status_ = QStringLiteral("无法创建试听缓存目录。"); emit changed(); return; }
    emit previewResetRequested();
    previewDirectory_ = std::make_shared<QTemporaryDir>(QDir(auditionRoot).filePath(QStringLiteral("preview-XXXXXX")));
    if (!previewDirectory_->isValid()) { warning_ = true; status_ = QStringLiteral("无法创建试听目录。"); emit changed(); return; }
    engineSettings_ = engineSettings;
    previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    previewForCreation_ = forCreation;
    busy_ = true; cancel_ = false; warning_ = false; status_ = QStringLiteral("正在预检并加载 Qwen…"); emit changed();
    const auto epoch = ++epoch_; const QPointer<VoiceCreationController> self(this); const auto directory = previewDirectory_; auto *cancel = &cancel_;
    const auto worker = workerPath_; const auto runtime = context_->qwenRuntime();
    task_ = context_->submitAudioProcessing([self, epoch, model, sample, spoken, language, voiceVersionId, referenceAssetId, directory, cancel, worker, runtime] {
        QString error; TtsBatchReport report; QJsonObject checked;
        try {
            LocalTtsProvider provider(LocalTtsProvider::Kind::QwenBase, model.python, worker, model.directory, runtime);
            checked = provider.check(&error, cancel);
            if (checked.isEmpty()) report.error = error.isEmpty() ? QStringLiteral("Qwen 环境预检失败。") : error;
            TtsJob job; job.id = QUuid::createUuid().toString(QUuid::WithoutBraces); job.priority = 0;
            job.input.projectId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.projectGeneration = 1;
            job.input.segmentId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.inputVersion = 1;
            job.input.spokenText = spoken; job.input.language = language;
            job.input.provider = QStringLiteral("qwen-local"); job.input.model = QStringLiteral("Qwen3-TTS-12Hz-0.6B-Base");
            job.input.modelVersion = checked.value(QStringLiteral("modelVersion")).toString();
            job.input.voiceVersionId = voiceVersionId; job.input.referenceAssetId = referenceAssetId;
            job.input.referenceSha256 = QByteArray::fromHex(sample.value(QStringLiteral("referenceSha256")).toString().toLatin1());
            job.input.referenceText = sample.value(QStringLiteral("transcript")).toString();
            const auto referenceLanguage = sample.value(QStringLiteral("referenceLanguage")).toString();
            job.input.referenceLanguage = referenceLanguage.isEmpty() ? QStringLiteral("Chinese") : referenceLanguage;
            job.input.effectiveParameters = QJsonObject{{QStringLiteral("seed"), 12345}};
            job.referencePath = sample.value(QStringLiteral("referencePath")).toString();
            if (report.error.isEmpty()) report = provider.generate({job}, directory->path(), cancel);
        } catch (const std::exception &exception) { report.error = QString::fromUtf8(exception.what()); }
        catch (...) { report.error = QStringLiteral("试听生成发生异常。"); }
        QString previewPath, previewSha, previewError;
        for (const auto &result : report.results) {
            const auto quality = AudioQuality::inspect(result.audioPath, &previewError, cancel);
            if (quality && quality->peak > 0) { previewPath = result.audioPath; previewSha = QString::fromLatin1(quality->sha256.toHex()); }
        }
        if (self) QMetaObject::invokeMethod(self.data(), [self, epoch, report, checked, previewPath, previewSha, previewError, cancel] {
            if (!self || self->epoch_ != epoch) return;
            self->busy_ = false;
            const auto valid = !previewPath.isEmpty() && report.error.isEmpty() && report.failures.isEmpty() && !cancel->load();
            self->warning_ = !valid;
            if (valid) {
                self->previewPath_ = previewPath; self->previewSha256_ = previewSha;
                self->previewModelVersion_ = checked.value(QStringLiteral("modelVersion")).toString();
                self->previewDiagnostics_ = report.results.first().diagnostics;
                self->status_ = self->previewForCreation_ ? QStringLiteral("真实试听已生成，请播放确认后保存声音包。") : QStringLiteral("真实试听已生成，可直接播放。");
                emit self->auditionRequested(previewPath, previewSha);
            } else {
                self->previewPath_.clear(); self->previewSha256_.clear(); self->previewModelVersion_.clear();
                self->status_ = cancel->load() ? QStringLiteral("试听已取消，已保存的声音包保留。") : !report.error.isEmpty() ? report.error
                    : !report.failures.isEmpty() ? report.failures.first().toObject().value(QStringLiteral("message")).toString()
                    : previewError.isEmpty() ? QStringLiteral("试听没有产生有效音频。") : previewError;
            }
            emit self->changed(); emit self->finished(!self->warning_);
        }, Qt::QueuedConnection);
    });
}

void VoiceCreationController::savePackage(const QString &name, bool allowUnverified)
{
    if (busy_) { warning_ = true; status_ = QStringLiteral("请等待或取消当前操作。"); emit changed(); return; }
    if (QGuiApplication::inputMethod()) QGuiApplication::inputMethod()->commit();
    if (name.trimmed().isEmpty()) { warning_ = true; status_ = QStringLiteral("请填写声音包名称。"); emit changed(); return; }
    if (!creating_ || promptIndex_ < 0 || promptIndex_ >= samples_.size()) { warning_ = true; status_ = QStringLiteral("请先导入并分析参考素材。"); emit changed(); return; }
    if (!verified() && !allowUnverified) { warning_ = true; status_ = QStringLiteral("请先生成当前参考的真实试听，或明确保存为未验证草稿。"); emit changed(); return; }
    busy_ = true; cancel_ = false; warning_ = false; status_ = QStringLiteral("正在保存声音包…"); emit changed();
    const auto epoch = ++epoch_; const QPointer<VoiceCreationController> self(this);
    const auto model = TtsModelRegistry::qwenBase(engineSettings_.isEmpty() ? context_->settings : engineSettings_);
    const auto version = packageVersion(samples_, promptIndex_, model.id, previewModelVersion_, previewDiagnostics_, previewSha256_);
    const auto trimmed = name.trimmed(); auto *cancel = &cancel_; const auto target = targetPackageId_;
    task_ = context_->submitProjectStorage([self, epoch, trimmed, target, version, cancel] {
        QString error;
        auto id = target.isEmpty() ? self->store_.createPackage({{QStringLiteral("name"), trimmed}}, {version}, &error, cancel)
            : self->store_.addVersion(target, version, &error, cancel);
        if (id && !target.isEmpty()) id = target;
        if (self) QMetaObject::invokeMethod(self.data(), [self, epoch, id, error] {
            if (!self || self->epoch_ != epoch) return;
            self->busy_ = false; self->warning_ = !id.has_value();
            if (id) {
                // 先停参考试听再释放素材目录，否则被占用的临时文件会让整个目录残留在系统临时区。
                emit self->previewResetRequested();
                self->savedPackageId_ = *id; self->creating_ = false; self->samples_.clear(); self->sampleDirectory_.reset();
                self->status_ = QStringLiteral("声音包已保存并进入全局声音库。"); emit self->packageSaved(*id);
            } else self->status_ = error;
            emit self->changed(); emit self->finished(id.has_value());
        }, Qt::QueuedConnection);
    });
}

} // namespace subcue
