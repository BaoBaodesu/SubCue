#include "tts/voice_library.h"

#include "roughcut/rough_cut_project.h"

#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include <cmath>

namespace subcue {
namespace {

bool fail(QString *error, const QString &message)
{
    if (error) *error = message;
    return false;
}

bool containsSecret(const QJsonValue &value, int depth = 0)
{
    if (depth > 16) return true;
    if (value.isArray()) {
        for (const auto &item : value.toArray()) if (containsSecret(item, depth + 1)) return true;
    } else if (value.isObject()) {
        const auto object = value.toObject();
        for (auto item = object.begin(); item != object.end(); ++item) {
            const auto key = item.key().toLower();
            if (key == QStringLiteral("apikey") || key == QStringLiteral("api_key") || key == QStringLiteral("secret")
                || key == QStringLiteral("accesstoken") || key == QStringLiteral("password") || key == QStringLiteral("authorization")) return true;
            if (containsSecret(item.value(), depth + 1)) return true;
        }
    }
    return false;
}

bool validLegacyMetadata(const QJsonObject &metadata)
{
    const auto json = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    if (metadata.isEmpty() || json.size() > 1024 * 1024) return false;
    if (metadata.contains(QStringLiteral("manualEmotion"))
        && (!metadata.value(QStringLiteral("manualEmotion")).isString()
            || !VoiceLibrary::validEmotionLabel(metadata.value(QStringLiteral("manualEmotion")).toString()))) return false;
    if (metadata.contains(QStringLiteral("emotionPrediction"))
        && !VoiceLibrary::validEmotionPrediction(metadata.value(QStringLiteral("emotionPrediction")).toObject())) return false;
    return !containsSecret(metadata);
}

bool validateLegacyVersion(const QJsonObject &metadata, const QString &referencePath, QString *error,
    const std::atomic<bool> *cancel)
{
    if (!validLegacyMetadata(metadata)) return fail(error, QStringLiteral("声音版本身份或元数据无效，请使用凭据引用。"));
    if (referencePath.isEmpty()) return true;
    const auto hash = RoughCutProjectSerializer::mediaSha256(referencePath, error, cancel);
    if (hash.isEmpty()) return fail(error, error && !error->isEmpty() ? *error : QStringLiteral("参考素材无法读取或操作已取消。"));
    if (metadata.contains(QStringLiteral("emotionPrediction"))
        && metadata.value(QStringLiteral("emotionPrediction")).toObject().value(QStringLiteral("assetSha256")).toString()
            != QString::fromLatin1(hash.toHex()))
        return fail(error, QStringLiteral("情绪预测与参考音频指纹不一致，请重新识别。"));
    if (metadata.contains(QStringLiteral("originalSha256"))
        && metadata.value(QStringLiteral("originalSha256")).toString() != QString::fromLatin1(hash.toHex()))
        return fail(error, QStringLiteral("原件在复制期间发生变化，请重新整理。"));
    if (metadata.value(QStringLiteral("qualityState")).toString() == QStringLiteral("approved")
        || !metadata.value(QStringLiteral("quality")).toObject().isEmpty()) {
        const auto checked = QByteArray::fromHex(metadata.value(QStringLiteral("quality")).toObject()
            .value(QStringLiteral("sha256")).toString().toLatin1());
        if (checked.size() != 32 || hash != checked)
            return fail(error, QStringLiteral("参考与审核指纹不一致，请重新检查。"));
    }
    return true;
}

QJsonObject packageVersion(const QJsonObject &entry)
{
    const auto metadata = entry.value(QStringLiteral("metadata")).toObject();
    QJsonObject version{{QStringLiteral("metadata"), metadata}};
    const auto reference = entry.value(QStringLiteral("referencePath")).toString();
    if (!reference.isEmpty()) {
        QJsonObject asset{{QStringLiteral("sourcePath"), reference},
            {QStringLiteral("kind"), metadata.value(QStringLiteral("sampleKind")).toString(QStringLiteral("reference"))}};
        QJsonObject scheme{{QStringLiteral("name"), QStringLiteral("默认参考")},
            {QStringLiteral("transcript"), metadata.value(QStringLiteral("referenceText")).toString()},
            {QStringLiteral("language"), metadata.value(QStringLiteral("referenceLanguage")).toString(QStringLiteral("Chinese"))},
            {QStringLiteral("processing"), QJsonObject{}}, {QStringLiteral("quality"), metadata.value(QStringLiteral("quality")).toObject()},
            {QStringLiteral("assets"), QJsonArray{asset}}};
        version.insert(QStringLiteral("schemes"), QJsonArray{scheme});
    }
    const auto provider = metadata.value(QStringLiteral("provider")).toString();
    if (!provider.isEmpty()) {
        version.insert(QStringLiteral("bindings"), QJsonArray{QJsonObject{{QStringLiteral("engine"), provider},
            {QStringLiteral("modelId"), metadata.value(QStringLiteral("model")).toString()},
            {QStringLiteral("modelVersion"), metadata.value(QStringLiteral("modelVersion")).toString()},
            {QStringLiteral("status"), QStringLiteral("legacy")}, {QStringLiteral("config"), metadata}}});
    }
    const auto preset = metadata.value(QStringLiteral("preset")).toObject();
    if (!preset.isEmpty()) {
        version.insert(QStringLiteral("presets"), QJsonArray{QJsonObject{{QStringLiteral("name"), preset.value(QStringLiteral("name")).toString()},
            {QStringLiteral("engine"), provider}, {QStringLiteral("parameters"), preset}}});
    }
    return version;
}

} // namespace

VoiceLibrary::VoiceLibrary(QString path) : store_(std::move(path)) {}

bool VoiceLibrary::initialize(QString *error)
{
    return store_.initialize(error);
}

bool VoiceLibrary::validEmotionLabel(const QString &label)
{
    return QStringList{QStringLiteral("unclassified"), QStringLiteral("angry"), QStringLiteral("disgusted"),
        QStringLiteral("fearful"), QStringLiteral("happy"), QStringLiteral("neutral"), QStringLiteral("other"),
        QStringLiteral("sad"), QStringLiteral("surprised"), QStringLiteral("unknown")}.contains(label);
}

bool VoiceLibrary::validEmotionPrediction(const QJsonObject &prediction)
{
    const QStringList labels{QStringLiteral("angry"), QStringLiteral("disgusted"), QStringLiteral("fearful"), QStringLiteral("happy"),
        QStringLiteral("neutral"), QStringLiteral("other"), QStringLiteral("sad"), QStringLiteral("surprised"), QStringLiteral("unknown")};
    const QRegularExpression hash(QStringLiteral("^[0-9a-f]{64}$"));
    for (const auto &key : {QStringLiteral("assetSha256"), QStringLiteral("modelVersion"), QStringLiteral("weightSha256")})
        if (!hash.match(prediction.value(key).toString()).hasMatch()) return false;
    if (prediction.value(QStringLiteral("model")).toString() != QStringLiteral("emotion2vec_plus_base")
        || prediction.value(QStringLiteral("policy")).toString() != QStringLiteral("review-v1-score0.6-margin0.15")
        || !prediction.value(QStringLiteral("requiresReview")).isBool() || !prediction.value(QStringLiteral("reviewed")).isBool()) return false;
    const auto scores = prediction.value(QStringLiteral("scores")).toArray();
    if (scores.size() != 9) return false;
    double sum = 0, first = -1, second = -1; int top = 0;
    for (int i = 0; i < scores.size(); ++i) {
        const auto value = scores[i].toDouble(-1);
        if (!std::isfinite(value) || value < 0 || value > 1) return false;
        sum += value;
        if (value > first) { second = first; first = value; top = i; }
        else if (value > second) second = value;
    }
    const bool review = first < 0.6 || first - second < 0.15 || labels[top] == QLatin1String("other") || labels[top] == QLatin1String("unknown");
    return std::abs(sum - 1) < 1e-4 && prediction.value(QStringLiteral("label")).toString() == labels[top]
        && std::abs(prediction.value(QStringLiteral("score")).toDouble(-1) - first) < 1e-6
        && std::abs(prediction.value(QStringLiteral("margin")).toDouble(-1) - (first - second)) < 1e-6
        && prediction.value(QStringLiteral("requiresReview")).toBool() == review;
}

std::optional<QString> VoiceLibrary::createProfile(const QString &name, QString *error)
{
    return store_.createPackage({{QStringLiteral("name"), name}}, {}, error);
}

std::optional<QString> VoiceLibrary::createWithVersions(const QString &name, const QJsonArray &entries,
    QString *error, const std::atomic<bool> *cancel)
{
    if (entries.isEmpty() || entries.size() > 2000) {
        fail(error, QStringLiteral("请填写音色名称并至少确认一个参考样本。")); return {};
    }
    QJsonArray versions;
    for (const auto &entry : entries) {
        const auto item = entry.toObject();
        if (!validateLegacyVersion(item.value(QStringLiteral("metadata")).toObject(),
            item.value(QStringLiteral("referencePath")).toString(), error, cancel)) return {};
        versions.append(packageVersion(item));
    }
    return store_.createPackage({{QStringLiteral("name"), name}}, versions, error, cancel);
}

bool VoiceLibrary::renameProfile(const QString &id, const QString &name, QString *error)
{
    return store_.renamePackage(id, name, {}, error);
}

bool VoiceLibrary::setProfileArchived(const QString &id, bool archived, QString *error)
{
    return store_.setPackageArchived(id, archived, error);
}

bool VoiceLibrary::setDefaultVersion(const QString &profileId, const QString &versionId, QString *error)
{
    const auto snapshot = store_.version(versionId, error);
    if (!snapshot || snapshot->value(QStringLiteral("voiceId")).toString() != profileId)
        return fail(error, QStringLiteral("默认版本不属于该声音档案。"));
    const auto package = store_.packageSnapshot(profileId, error);
    if (!package || package->value(QStringLiteral("archived")).toBool())
        return fail(error, QStringLiteral("声音档案不存在或已停用。"));
    const auto metadata = snapshot->value(QStringLiteral("metadata")).toObject();
    const auto reference = snapshot->value(QStringLiteral("referencePath")).toString();
    if ((!reference.isEmpty() && (metadata.value(QStringLiteral("qualityState")).toString() != QStringLiteral("approved")
            || metadata.value(QStringLiteral("referenceText")).toString().trimmed().isEmpty()
            || !QFileInfo(reference).isFile()))
        || (reference.isEmpty() && (metadata.value(QStringLiteral("provider")).toString() != QStringLiteral("qwen-cloud")
            || metadata.value(QStringLiteral("providerVoiceId")).toString().isEmpty())))
        return fail(error, QStringLiteral("默认参考必须已审核且文件可用；云音色需有明确绑定。"));
    return store_.setDefaultVersion(profileId, versionId, error);
}

QString VoiceLibrary::defaultVersion(const QString &profileId, QString *error) const
{
    return store_.defaultVersion(profileId, error);
}

QJsonArray VoiceLibrary::profiles(bool includeArchived, int offset, int limit, QString *error) const
{
    return store_.packages(includeArchived, offset, limit, error);
}

std::optional<QString> VoiceLibrary::addVersion(const QString &profileId, const QJsonObject &metadata,
    const QString &referencePath, QString *error, const std::atomic<bool> *cancel)
{
    if (!validateLegacyVersion(metadata, referencePath, error, cancel)) return {};
    return store_.addVersion(profileId, packageVersion({{QStringLiteral("metadata"), metadata},
        {QStringLiteral("referencePath"), referencePath}}), error, cancel);
}

std::optional<QJsonObject> VoiceLibrary::version(const QString &id, QString *error) const
{
    return store_.version(id, error);
}

QJsonArray VoiceLibrary::versions(const QString &profileId, int offset, int limit, QString *error) const
{
    return store_.versions(profileId, offset, limit, error);
}

bool VoiceLibrary::copyVersionToProject(const QString &id, ProjectStore &project, QString *error,
    const std::atomic<bool> *cancel) const
{
    return store_.copyVersionToProject(id, project, error, cancel);
}

} // namespace subcue
