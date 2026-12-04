#include "voice_creation_controller.h"
#include <QtCore/QSaveFile>
#include <QtCore/QSet>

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
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtGui/QGuiApplication>
#include <QtGui/QInputMethod>
#include <algorithm>

namespace subcue {
namespace {

QJsonObject sampleRange(const QVariantMap &sample)
{
    if (sample.contains(QStringLiteral("storedRange"))) return QJsonObject::fromVariantMap(sample.value(QStringLiteral("storedRange")).toMap());
    return {{QStringLiteral("startSeconds"), sample.value(QStringLiteral("startSeconds")).toDouble()},
        {QStringLiteral("endSeconds"), sample.value(QStringLiteral("endSeconds")).toDouble()},
        {QStringLiteral("sourceSampleRate"), sample.value(QStringLiteral("sourceSampleRate")).toInt()},
        {QStringLiteral("sourceStartSample"), sample.value(QStringLiteral("sourceStartSample")).toString()},
        {QStringLiteral("sourceEndSample"), sample.value(QStringLiteral("sourceEndSample")).toString()}};
}

bool usableSample(const QVariantMap &sample)
{
    return !sample.contains(QStringLiteral("error"))
        && sample.value(QStringLiteral("quality")).toMap().value(QStringLiteral("peak")).toDouble() > 0;
}

QJsonObject sampleAsset(const QVariantMap &sample)
{
    return {{QStringLiteral("sha256"), sample.value(QStringLiteral("referenceSha256")).toString()},
        {QStringLiteral("sourceRange"), sampleRange(sample)}};
}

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

void VoiceCreationController::setEngine(const QString &engine)
{
    if (busy_ || engine_ == engine) return;
    engine_ = engine;
    emit previewResetRequested();
    previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    emit changed();
}

bool VoiceCreationController::canAudition() const
{
    if (!creating_ || busy_ || promptIndex_ < 0 || promptIndex_ >= samples_.size()) return false;
    if (!usableSample(samples_[promptIndex_].toMap())) return false;
    return std::all_of(samples_.cbegin(), samples_.cend(), [this](const QVariant &value) {
        const auto sample = value.toMap();
        return !usableSample(sample) || (sample.value(QStringLiteral("transcriptConfirmed")).toBool()
            && (engine_ == QStringLiteral("index") || !sample.value(QStringLiteral("transcript")).toString().trimmed().isEmpty()));
    });
}

QString VoiceCreationController::draftFile() const
{
    return QFileInfo(context_->settingsManager.path()).absoluteDir().filePath(QStringLiteral("voice-creation/draft.json"));
}

namespace {
void removeDraftReferences(const QString &manifest, const QVariantList &oldSamples, const QVariantList &retained = {})
{
    const auto root = QFileInfo(QFileInfo(manifest).absolutePath()).canonicalFilePath();
    if (root.isEmpty()) return;
    QSet<QString> keep, directories;
    for (const auto &value : retained) keep.insert(value.toMap().value(QStringLiteral("referencePath")).toString());
    for (const auto &value : oldSamples) {
        const auto path = value.toMap().value(QStringLiteral("referencePath")).toString();
        const QFileInfo file(path), directory(file.absolutePath());
        if (keep.contains(path) || file.isSymLink() || directory.isSymLink()
            || !directory.fileName().startsWith(QStringLiteral("reference-"))
            || QFileInfo(directory.absolutePath()).canonicalFilePath() != root) continue;
        if (QFile::remove(path)) directories.insert(directory.absoluteFilePath());
    }
    for (const auto &directory : directories) QDir().rmdir(directory);
}
}

void VoiceCreationController::saveDraft()
{
    if (!creating_ || samples_.isEmpty()) return;
    const auto path = draftFile();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        status_ = QStringLiteral("无法创建参考草稿目录。"); warning_ = true; return;
    }
    QFile previous(path);
    auto oldSamples = previous.open(QIODevice::ReadOnly) && previous.size() <= 16 * 1024 * 1024
        ? QJsonDocument::fromJson(previous.readAll()).object().value(QStringLiteral("samples")).toArray().toVariantList()
        : QVariantList{};
    previous.close();
    QSaveFile file(path);
    const auto bytes = QJsonDocument(QJsonObject{{QStringLiteral("samples"), QJsonArray::fromVariantList(samples_)},
        {QStringLiteral("prompt"), promptIndex_}, {QStringLiteral("target"), targetPackageId_}}).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        status_ = QStringLiteral("参考草稿保存失败：%1").arg(file.errorString());
        warning_ = true;
        return;
    }
    if (sampleDirectory_) sampleDirectory_->setAutoRemove(false);
    removeDraftReferences(path, oldSamples, samples_);
}

void VoiceCreationController::resumeDraft()
{
    if (creating_ || busy_) return;
    begin();
    QFile file(draftFile());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return;
    const auto draft = QJsonDocument::fromJson(file.readAll()).object();
    samples_ = draft.value(QStringLiteral("samples")).toArray().toVariantList();
    promptIndex_ = draft.value(QStringLiteral("prompt")).toInt(-1);
    targetPackageId_ = draft.value(QStringLiteral("target")).toString();
    if (samples_.isEmpty()) return;
    status_ = QStringLiteral("参考草稿已恢复，可以继续校对和试听。");
    emit changed();
}

void VoiceCreationController::discardDraft()
{
    if (busy_) return;
    if (QFile::remove(draftFile())) removeDraftReferences(draftFile(), samples_);
    begin();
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

bool VoiceCreationController::beginReferenceReview(const QString &versionId)
{
    if (busy_) return false;
    QString error;
    const auto version = store_.version(versionId, &error);
    if (!version) {
        warning_ = true; status_ = error.isEmpty() ? QStringLiteral("找不到所选声音版本。") : error; emit changed(); return false;
    }
    QVariantList samples;
    int defaultIndex = -1;
    bool needsAnalysis = false;
    for (const auto &value : version->value(QStringLiteral("schemes")).toArray()) {
        const auto scheme = value.toObject();
        const auto assets = scheme.value(QStringLiteral("assets")).toArray();
        if (assets.isEmpty()) continue;
        const auto asset = assets.first().toObject();
        const auto path = store_.resolveAssetPath(asset.value(QStringLiteral("path")).toString());
        if (!QFileInfo(path).isFile()) {
            warning_ = true; status_ = QStringLiteral("找不到所选版本的参考音频：%1").arg(path); emit changed(); return false;
        }
        const auto sourceId = asset.value(QStringLiteral("sourceAssetId")).toString();
        QString sourcePath, sourceHash;
        for (const auto &sourceValue : assets) {
            const auto source = sourceValue.toObject();
            if (sourceId.isEmpty() || source.value(QStringLiteral("id")).toString() != sourceId) continue;
            const auto storedSource = store_.resolveAssetPath(source.value(QStringLiteral("path")).toString());
            if (QFileInfo(storedSource).isFile()) {
                sourcePath = storedSource;
                sourceHash = source.value(QStringLiteral("sha256")).toString();
            }
        }
        const auto range = ReferenceSamples::sourceRange(asset.value(QStringLiteral("sourceRange")));
        const auto quality = scheme.value(QStringLiteral("quality")).toObject();
        const auto processing = scheme.value(QStringLiteral("processing")).toObject();
        QVariantMap sample{{QStringLiteral("sourcePath"), sourcePath}, {QStringLiteral("sourceSha256"), sourceHash},
            {QStringLiteral("referencePath"), path}, {QStringLiteral("referenceSha256"), asset.value(QStringLiteral("sha256")).toString()},
            {QStringLiteral("storedRange"), range.toVariantMap()}, {QStringLiteral("startSeconds"), range.value(QStringLiteral("startSeconds")).toDouble()},
            {QStringLiteral("endSeconds"), range.value(QStringLiteral("endSeconds")).toDouble()},
            {QStringLiteral("transcript"), scheme.value(QStringLiteral("transcript")).toString()},
            {QStringLiteral("referenceLanguage"), scheme.value(QStringLiteral("language")).toString()},
            {QStringLiteral("quality"), quality.toVariantMap()},
            {QStringLiteral("analysisState"), processing.value(QStringLiteral("analysisState")).toString()},
            {QStringLiteral("transcriptReview"), processing.value(QStringLiteral("transcriptReview")).toObject().toVariantMap()},
            {QStringLiteral("transcriptConfirmed"), ReferenceSamples::transcriptConfirmed(scheme, asset)}};
        if (scheme.value(QStringLiteral("id")) == version->value(QStringLiteral("defaultSchemeId"))) defaultIndex = samples.size();
        needsAnalysis |= !usableSample(sample);
        samples.append(sample);
    }
    if (samples.isEmpty() || defaultIndex < 0) {
        warning_ = true; status_ = QStringLiteral("该声音版本没有可补核对的参考片段。"); emit changed(); return false;
    }
    begin();
    targetPackageId_ = version->value(QStringLiteral("voicePackageId")).toString();
    samples_ = std::move(samples);
    promptIndex_ = defaultIndex;
    status_ = QStringLiteral("请逐段试听，核对转写和语言。保存后生成新的参考版本。");
    saveDraft();
    emit changed();
    if (needsAnalysis) analyze();
    return true;
}

void VoiceCreationController::prepareSamples(const QList<QUrl> &files, bool split)
{
    if (busy_ || !creating_) { warning_ = true; status_ = QStringLiteral("请先开始新的声音创建，或等待当前操作结束。"); emit changed(); return; }
    if (files.isEmpty()) { warning_ = true; status_ = QStringLiteral("请选择参考音频文件。"); emit changed(); return; }
    const auto root = QFileInfo(draftFile()).absolutePath();
    if (!QDir().mkpath(root)) { warning_ = true; status_ = QStringLiteral("无法打开音色草稿目录。"); emit changed(); return; }
    sampleDirectory_ = std::make_shared<QTemporaryDir>(QDir(root).filePath(QStringLiteral("reference-XXXXXX")));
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
            self->saveDraft();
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
                const auto oldTranscript = sample.value(QStringLiteral("transcript")).toString();
                const auto oldLanguage = sample.value(QStringLiteral("referenceLanguage")).toString();
                auto transcript = oldTranscript.trimmed();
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
                if (!hint.isEmpty() && sample.value(QStringLiteral("referenceLanguage")).toString().isEmpty())
                    sample.insert(QStringLiteral("referenceLanguage"), hint);
                if (oldTranscript != sample.value(QStringLiteral("transcript")).toString()
                    || oldLanguage != sample.value(QStringLiteral("referenceLanguage")).toString()) {
                    sample.remove(QStringLiteral("transcriptReview"));
                    sample.insert(QStringLiteral("transcriptConfirmed"), false);
                }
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
                : needsTranscript ? QStringLiteral("音频已分析，请逐段核对转写与语言。")
                                  : QStringLiteral("分析完成，请逐段核对转写与语言。默认参考为第 %1 段。").arg(best + 1);
            self->saveDraft(); emit self->changed(); emit self->finished(!self->warning_);
        }, Qt::QueuedConnection);
    });
}

void VoiceCreationController::setPrompt(int index)
{
    if (busy_ || index < 0 || index >= samples_.size() || samples_[index].toMap().contains(QStringLiteral("error"))) return;
    if (index != promptIndex_) {
        emit previewResetRequested();
        previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    }
    promptIndex_ = index; warning_ = false; status_ = QStringLiteral("已选择第 %1 段作为默认参考。").arg(index + 1); saveDraft(); emit changed();
}

void VoiceCreationController::editTranscript(int index, const QString &text, const QString &language)
{
    if (busy_ || index < 0 || index >= samples_.size() || text.size() > 65536) return;
    auto sample = samples_[index].toMap();
    const auto oldLanguage = sample.value(QStringLiteral("referenceLanguage")).toString();
    if (text == sample.value(QStringLiteral("transcript")).toString() && (language.isEmpty() || language == oldLanguage)) return;
    sample.insert(QStringLiteral("transcript"), text);
    sample.remove(QStringLiteral("transcriptReview"));
    sample.insert(QStringLiteral("transcriptConfirmed"), false);
    emit previewResetRequested();
    sample.insert(QStringLiteral("transcriptOrigin"), QStringLiteral("manual"));
    sample.remove(QStringLiteral("transcriptWarning")); sample.remove(QStringLiteral("transcriptError"));
    if (QStringList{QStringLiteral("Chinese"), QStringLiteral("English"), QStringLiteral("Japanese")}.contains(language))
        sample.insert(QStringLiteral("referenceLanguage"), language);
    sample.insert(QStringLiteral("analysisState"), text.trimmed().isEmpty() ? QStringLiteral("needs-transcript") : QStringLiteral("analyzed"));
    samples_[index] = sample;
    previewPath_.clear(); previewSha256_.clear(); previewModelVersion_.clear(); previewDiagnostics_ = {};
    warning_ = text.trimmed().isEmpty();
    status_ = warning_ ? QStringLiteral("请填写与参考音频一致的转写。") : QStringLiteral("参考文本或语言已更新，请重新试听并确认。");
    saveDraft(); emit changed();
}

void VoiceCreationController::confirmTranscript(int index, const QString &text, const QString &language)
{
    if (busy_ || index < 0 || index >= samples_.size() || text.size() > 65536
        || !QStringList{QStringLiteral("Chinese"), QStringLiteral("English"), QStringLiteral("Japanese")}.contains(language)) return;
    if (!usableSample(samples_[index].toMap()) || (engine_ != QStringLiteral("index") && text.trimmed().isEmpty())) return;
    editTranscript(index, text, language);
    auto sample = samples_[index].toMap();
    const auto fingerprint = ReferenceSamples::reviewFingerprint(sampleAsset(sample), text, language);
    if (fingerprint.isEmpty()) {
        warning_ = true; status_ = QStringLiteral("参考音频缺少内容指纹，请重新导入素材。"); emit changed(); return;
    }
    sample.insert(QStringLiteral("transcriptReview"), QVariantMap{{QStringLiteral("version"), 1},
        {QStringLiteral("confirmedAtMs"), QDateTime::currentMSecsSinceEpoch()}, {QStringLiteral("sha256"), fingerprint}});
    sample.insert(QStringLiteral("transcriptConfirmed"), true);
    samples_[index] = sample;
    warning_ = false;
    status_ = QStringLiteral("已确认第 %1 段参考。").arg(index + 1);
    saveDraft(); emit changed();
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
        const auto sourcePath = sample.value(QStringLiteral("sourcePath")).toString();
        const auto referencePath = sample.value(QStringLiteral("referencePath")).toString();
        auto asset = sampleAsset(sample);
        asset.insert(QStringLiteral("sourcePath"), referencePath);
        asset.insert(QStringLiteral("kind"), QStringLiteral("derived"));
        QJsonArray assets;
        if (!sourcePath.isEmpty()) {
            asset.insert(QStringLiteral("sourceAssetId"), originalId);
            assets = {asset, original};
        } else {
            assets = {asset};
        }
        QJsonObject processing{{QStringLiteral("analysisState"), sample.value(QStringLiteral("analysisState")).toString()},
            {QStringLiteral("promptSelected"), sample.value(QStringLiteral("promptSelected")).toBool()}};
        if (sample.value(QStringLiteral("transcriptConfirmed")).toBool())
            processing.insert(QStringLiteral("transcriptReview"), QJsonObject::fromVariantMap(sample.value(QStringLiteral("transcriptReview")).toMap()));
        schemes.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("参考 %1").arg(QFileInfo(sourcePath.isEmpty() ? referencePath : sourcePath).fileName())},
            {QStringLiteral("transcript"), sample.value(QStringLiteral("transcript")).toString()},
            {QStringLiteral("language"), language.isEmpty() ? QStringLiteral("Chinese") : language},
            {QStringLiteral("processing"), processing},
            {QStringLiteral("quality"), QJsonObject::fromVariantMap(sample.value(QStringLiteral("quality")).toMap())},
            {QStringLiteral("assets"), assets}});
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
    if (!canAudition()) { warning_ = true; status_ = QStringLiteral("请先逐段试听并确认参考转写与语言。"); emit changed(); return; }
    const auto sample = samples_[promptIndex_].toMap();
    const auto voiceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject settings = context_->settings;
    auto engines = settings.value(QStringLiteral("ttsEngines")).toObject();
    auto config = engines.value(engine_).toObject();
    if (!python.trimmed().isEmpty()) config.insert(QStringLiteral("python"), python.trimmed());
    if (!directory.trimmed().isEmpty()) config.insert(QStringLiteral("directory"), directory.trimmed());
    engines.insert(engine_, config);
    settings.insert(QStringLiteral("ttsEngines"), engines);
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
            if (!ReferenceSamples::transcriptConfirmed(QJsonObject::fromVariantMap(scheme), QJsonObject::fromVariantMap(asset))) {
                warning_ = true; status_ = QStringLiteral("参考转写尚未核对，请在声音包中补核对并选择新版本。"); emit changed(); return;
            }
            sample.insert(QStringLiteral("referencePath"), store_.resolveAssetPath(asset.value(QStringLiteral("path")).toString()));
            sample.insert(QStringLiteral("referenceSha256"), asset.value(QStringLiteral("sha256")).toString());
            assetId = asset.value(QStringLiteral("id")).toString();
        }
        sample.insert(QStringLiteral("transcript"), scheme.value(QStringLiteral("transcript")).toString());
        sample.insert(QStringLiteral("referenceLanguage"), scheme.value(QStringLiteral("language")).toString());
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
    const auto engine = forCreation ? engine_ : QStringLiteral("qwen");
    const auto kind = engine == QStringLiteral("index") ? LocalTtsProvider::Kind::Index25
        : engine == QStringLiteral("gpt") ? LocalTtsProvider::Kind::GptProPlus : LocalTtsProvider::Kind::QwenBase;
    const auto config = engineSettings.value(QStringLiteral("ttsEngines")).toObject().value(engine).toObject();
    const auto python = config.value(QStringLiteral("python")).toString();
    const auto modelDirectory = config.value(QStringLiteral("directory")).toString();
    if (python.isEmpty() || modelDirectory.isEmpty()) { warning_ = true; status_ = QStringLiteral("请先在设置中配置当前引擎的 Python 和模型目录。"); emit changed(); return; }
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
    busy_ = true; cancel_ = false; warning_ = false; status_ = QStringLiteral("正在检查环境并准备模型…"); emit changed();
    const auto epoch = ++epoch_; const QPointer<VoiceCreationController> self(this); const auto directory = previewDirectory_; auto *cancel = &cancel_;
    const auto worker = workerPath_; const auto runtime = context_->qwenRuntime();
    task_ = context_->submitAudioProcessing([self, epoch, kind, python, modelDirectory, sample, spoken, language, voiceVersionId, referenceAssetId, directory, cancel, worker, runtime] {
        QString error; TtsBatchReport report; QJsonObject checked;
        try {
            LocalTtsProvider provider(kind, python, worker, modelDirectory, runtime);
            const auto capabilities = provider.capabilities();
            checked = provider.check(&error, cancel);
            if (checked.isEmpty()) report.error = error.isEmpty() ? QStringLiteral("Qwen 环境预检失败。") : error;
            TtsJob job; job.id = QUuid::createUuid().toString(QUuid::WithoutBraces); job.priority = 0;
            job.input.projectId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.projectGeneration = 1;
            job.input.segmentId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.inputVersion = 1;
            job.input.spokenText = spoken; job.input.language = language;
            job.input.provider = capabilities.provider; job.input.model = capabilities.model;
            job.input.modelVersion = checked.value(QStringLiteral("modelVersion")).toString();
            job.input.voiceVersionId = voiceVersionId; job.input.referenceAssetId = referenceAssetId;
            job.input.referenceSha256 = QByteArray::fromHex(sample.value(QStringLiteral("referenceSha256")).toString().toLatin1());
            if (capabilities.transcriptRequired) job.input.referenceText = sample.value(QStringLiteral("transcript")).toString();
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
    auto version = packageVersion(samples_, promptIndex_, model.id, previewModelVersion_, previewDiagnostics_, previewSha256_);
    if (engine_ != QStringLiteral("qwen")) {
        const auto capabilities = LocalTtsProvider(engine_ == QStringLiteral("index") ? LocalTtsProvider::Kind::Index25
            : LocalTtsProvider::Kind::GptProPlus, {}, {}).capabilities();
        auto binding = version.value(QStringLiteral("bindings")).toArray().first().toObject();
        binding.insert(QStringLiteral("engine"), capabilities.provider);
        binding.insert(QStringLiteral("modelId"), QUuid::createUuidV5(QUuid(), (capabilities.model + previewModelVersion_).toUtf8()).toString(QUuid::WithoutBraces));
        version.insert(QStringLiteral("bindings"), QJsonArray{binding});
        auto preset = version.value(QStringLiteral("presets")).toArray().first().toObject();
        preset.insert(QStringLiteral("engine"), capabilities.provider);
        version.insert(QStringLiteral("presets"), QJsonArray{preset});
    }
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
                if (QFile::remove(self->draftFile())) removeDraftReferences(self->draftFile(), self->samples_);
                if (self->sampleDirectory_) self->sampleDirectory_->setAutoRemove(true);
                self->savedPackageId_ = *id; self->creating_ = false; self->samples_.clear(); self->sampleDirectory_.reset();
                self->status_ = QStringLiteral("声音包已保存并进入全局声音库。"); emit self->packageSaved(*id);
            } else self->status_ = error;
            emit self->changed(); emit self->finished(id.has_value());
        }, Qt::QueuedConnection);
    });
}

} // namespace subcue
