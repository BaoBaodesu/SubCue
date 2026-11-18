#include "project/project_store.h"
#include "project/asset_file.h"
#include "tts/audio_quality.h"
#include "tts/voice_library.h"
#include "tts/voice_package_store.h"
#include "tts/voice_document.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUuid>
#include <QtCore/QVariant>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>
#include <QtTest/QTest>

using namespace subcue;

namespace {

QString media()
{
    return QDir(QString::fromUtf8(SUBCUE_TEST_MEDIA_DIR)).filePath(QStringLiteral("audio.wav"));
}

QJsonObject versionWithReference(const QString &path, const QString &id = {})
{
    const auto quality = AudioQuality::inspect(path);
    const auto metadata = QJsonObject{{QStringLiteral("qualityState"), QStringLiteral("approved")},
        {QStringLiteral("quality"), quality->toJson()}, {QStringLiteral("referenceText"), QStringLiteral("测试参考文本")}};
    return {{QStringLiteral("id"), id}, {QStringLiteral("metadata"), metadata},
        {QStringLiteral("schemes"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("默认参考")},
            {QStringLiteral("transcript"), QStringLiteral("测试参考文本")}, {QStringLiteral("language"), QStringLiteral("Chinese")},
            {QStringLiteral("quality"), quality->toJson()}, {QStringLiteral("assets"), QJsonArray{QJsonObject{
                {QStringLiteral("sourcePath"), path}, {QStringLiteral("kind"), QStringLiteral("reference")}}}}}}},
        {QStringLiteral("bindings"), QJsonArray{QJsonObject{{QStringLiteral("engine"), QStringLiteral("qwen-local")},
            {QStringLiteral("modelId"), QStringLiteral("qwen-base")}, {QStringLiteral("modelVersion"), QStringLiteral("test-model")}}}}};
}

bool createLegacyLibrary(const QString &path, const QString &profile, const QString &versionId,
    const QString &cloudProfile, const QString &cloudVersion, const QString &reference, const AudioQuality &quality, QString *error)
{
    const auto connectionName = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    db.setDatabaseName(path);
    if (!db.open()) { *error = db.lastError().text(); return false; }
    QSqlQuery query(db);
    for (const auto &sql : {
        "CREATE TABLE library(version INTEGER NOT NULL)",
        "CREATE TABLE profiles(id TEXT PRIMARY KEY,name TEXT NOT NULL,archived INTEGER NOT NULL DEFAULT 0)",
        "CREATE TABLE voice_versions(id TEXT PRIMARY KEY,profile_id TEXT NOT NULL REFERENCES profiles(id),metadata TEXT NOT NULL,reference_path TEXT NOT NULL,reference_sha256 BLOB,created_at INTEGER NOT NULL)",
        "CREATE TABLE profile_defaults(profile_id TEXT PRIMARY KEY REFERENCES profiles(id),version_id TEXT NOT NULL REFERENCES voice_versions(id))",
        "INSERT INTO library VALUES(2)",
    }) {
        if (!query.exec(QString::fromLatin1(sql))) { *error = query.lastError().text(); db.close(); db = {}; QSqlDatabase::removeDatabase(connectionName); return false; }
    }
    query.prepare(QStringLiteral("INSERT INTO profiles VALUES(?,?,0)")); query.addBindValue(profile); query.addBindValue(QStringLiteral("旧本地声音"));
    if (!query.exec()) { *error = query.lastError().text(); return false; }
    query.prepare(QStringLiteral("INSERT INTO profiles VALUES(?,?,0)")); query.addBindValue(cloudProfile); query.addBindValue(QStringLiteral("旧云声音"));
    if (!query.exec()) { *error = query.lastError().text(); return false; }
    const auto copied = copyAssetFile(reference, path + QStringLiteral(".assets"), error, nullptr);
    if (!copied) return false;
    const auto metadata = QJsonObject{{QStringLiteral("qualityState"), QStringLiteral("approved")},
        {QStringLiteral("quality"), quality.toJson()}, {QStringLiteral("referenceText"), QStringLiteral("旧参考文本")},
        {QStringLiteral("referenceLanguage"), QStringLiteral("Japanese")}};
    query.prepare(QStringLiteral("INSERT INTO voice_versions VALUES(?,?,?,?,?,?)"));
    query.addBindValue(versionId); query.addBindValue(profile);
    query.addBindValue(QJsonDocument(metadata).toJson(QJsonDocument::Compact)); query.addBindValue(copied->first);
    query.addBindValue(copied->second); query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!query.exec()) { *error = query.lastError().text(); return false; }
    query.prepare(QStringLiteral("INSERT INTO profile_defaults VALUES(?,?)")); query.addBindValue(profile); query.addBindValue(versionId);
    if (!query.exec()) { *error = query.lastError().text(); return false; }
    const auto cloudMetadata = QJsonObject{{QStringLiteral("provider"), QStringLiteral("qwen-cloud")},
        {QStringLiteral("providerVoiceId"), QStringLiteral("cloud-voice")}};
    query.prepare(QStringLiteral("INSERT INTO voice_versions VALUES(?,?,?,?,?,?)"));
    query.addBindValue(cloudVersion); query.addBindValue(cloudProfile);
    query.addBindValue(QJsonDocument(cloudMetadata).toJson(QJsonDocument::Compact)); query.addBindValue(QStringLiteral(""));
    query.addBindValue(QVariant()); query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!query.exec()) { *error = query.lastError().text(); return false; }
    db.close(); db = {}; QSqlDatabase::removeDatabase(connectionName);
    return true;
}

class VoicePackageTests final : public QObject {
    Q_OBJECT
private slots:
    void createVersionDefaultAndProjectCopy()
    {
        QTemporaryDir directory; const auto path = directory.filePath(QStringLiteral("voices.sqlite"));
        VoicePackageStore store(path); QString error; QVERIFY2(store.initialize(&error), qPrintable(error));
        const auto packageId = store.createPackage({{QStringLiteral("name"), QStringLiteral("测试声音")},
            {QStringLiteral("coverAsset"), QJsonObject{{QStringLiteral("sourcePath"), media()}}}},
            {versionWithReference(media())}, &error); QVERIFY2(packageId, qPrintable(error));
        QCOMPARE(store.packages().size(), 1); QCOMPARE(store.versions(*packageId).size(), 1);
        const auto original = store.packageSnapshot(*packageId); QVERIFY(original);
        QCOMPARE(original->value(QStringLiteral("coverAsset")).toObject().value(QStringLiteral("kind")).toString(), QStringLiteral("cover"));
        QCOMPARE(original->value(QStringLiteral("coverAssetId")).toString(), original->value(QStringLiteral("coverAsset")).toObject().value(QStringLiteral("id")).toString());
        QCOMPARE(original->value(QStringLiteral("defaultVersionId")).toString(), store.defaultVersion(*packageId));
        const auto versionId = store.defaultVersion(*packageId); QVERIFY(!versionId.isEmpty());
        const auto version = store.version(versionId); QVERIFY2(version, qPrintable(error));
        QCOMPARE(version->value(QStringLiteral("voicePackageId")).toString(), *packageId);
        QCOMPARE(version->value(QStringLiteral("metadata")).toObject().value(QStringLiteral("referenceText")).toString(), QStringLiteral("测试参考文本"));
        QVERIFY(QFileInfo(version->value(QStringLiteral("referencePath")).toString()).isFile());
        QCOMPARE(version->value(QStringLiteral("schemes")).toArray().size(), 1);
        QCOMPARE(version->value(QStringLiteral("bindings")).toArray().size(), 1);
        const auto projectPath = directory.filePath(QStringLiteral("project.subcue-project"));
        ProjectStore project(projectPath); QVERIFY(project.create(&error));
        QVERIFY2(store.copyVersionToProject(versionId, project, &error), qPrintable(error));
        const auto copied = project.voiceVersion(versionId, &error); QVERIFY2(copied, qPrintable(error));
        QCOMPARE(copied->value(QStringLiteral("voiceId")).toString(), *packageId);
        QVERIFY(QFileInfo(copied->value(QStringLiteral("referencePath")).toString()).isFile());
        QVERIFY2(store.renamePackage(*packageId, QStringLiteral("新名称"), QStringLiteral("描述"), &error), qPrintable(error));
        QVERIFY(store.setPackageArchived(*packageId, true, &error)); QCOMPARE(store.packages().size(), 0);
        QVERIFY(store.setPackageArchived(*packageId, false, &error)); QCOMPARE(store.packages().size(), 1);
        const auto second = store.addVersion(*packageId, versionWithReference(media()), &error); QVERIFY2(second, qPrintable(error));
        QVERIFY(*second != versionId); QCOMPARE(store.versions(*packageId).size(), 2);
        QCOMPARE(QDir(path + QStringLiteral(".assets")).entryList(QDir::Files).size(), 1);
        QVERIFY2(store.setDefaultVersion(*packageId, *second, &error), qPrintable(error));
        QCOMPARE(store.defaultVersion(*packageId), *second);
        VoicePackageStore reopened(path);
        const auto restored = reopened.packageSnapshot(*packageId); QVERIFY(restored);
        QCOMPARE(restored->value(QStringLiteral("defaultVersionId")).toString(), *second);
        QVERIFY(QFileInfo(restored->value(QStringLiteral("coverAsset")).toObject().value(QStringLiteral("path")).toString()).isRelative());
        QVERIFY(QFileInfo(reopened.resolveAssetPath(restored->value(QStringLiteral("coverAsset")).toObject().value(QStringLiteral("path")).toString())).isFile());
    }

    void schemesArePortableAcrossProjects()
    {
        QTemporaryDir directory; const auto path = directory.filePath(QStringLiteral("voices.sqlite"));
        VoicePackageStore store(path); QString error; QVERIFY(store.initialize(&error));
        auto version = versionWithReference(media());
        auto schemes = version.value(QStringLiteral("schemes")).toArray();
        auto alternate = schemes.first().toObject();
        alternate.insert(QStringLiteral("name"), QStringLiteral("第二参考")); alternate.insert(QStringLiteral("transcript"), QStringLiteral("別の参照文"));
        alternate.insert(QStringLiteral("language"), QStringLiteral("Japanese")); schemes.append(alternate);
        version.insert(QStringLiteral("schemes"), schemes);
        const auto packageId = store.createPackage({{QStringLiteral("name"), QStringLiteral("跨工程声音")}}, {version}, &error);
        QVERIFY2(packageId, qPrintable(error));
        const auto versionId = store.defaultVersion(*packageId); QVERIFY(!versionId.isEmpty());
        QStringList assetIds;
        for (const auto &name : {QStringLiteral("first.subcue-project"), QStringLiteral("second.subcue-project")}) {
            ProjectStore project(directory.filePath(name)); QVERIFY(project.create(&error));
            QVERIFY2(store.copyVersionToProject(versionId, project, &error), qPrintable(error));
            const auto copied = project.voiceVersion(versionId, &error); QVERIFY(copied);
            QCOMPARE(copied->value(QStringLiteral("voiceId")).toString(), *packageId);
            const auto metadata = copied->value(QStringLiteral("metadata")).toObject();
            QCOMPARE(metadata.value(QStringLiteral("voicePackageId")).toString(), *packageId);
            QCOMPARE(metadata.value(QStringLiteral("voiceVersionId")).toString(), versionId);
            const auto copiedSchemes = metadata.value(QStringLiteral("voicePackage")).toObject().value(QStringLiteral("schemes")).toArray();
            QCOMPARE(copiedSchemes.size(), 2);
            for (const auto &schemeValue : copiedSchemes) {
                const auto scheme = schemeValue.toObject(); const auto asset = scheme.value(QStringLiteral("asset")).toObject();
                QVERIFY(!asset.value(QStringLiteral("projectAssetId")).toString().isEmpty());
                QVERIFY(QFileInfo(asset.value(QStringLiteral("referencePath")).toString()).isFile());
                QVERIFY(!asset.contains(QStringLiteral("path")));
                assetIds.append(asset.value(QStringLiteral("projectAssetId")).toString());
            }
        }
        QVERIFY(assetIds[0] != assetIds[2]);
        QJsonObject item{{QStringLiteral("spoken"), QStringLiteral("文本")}, {QStringLiteral("text"), QStringLiteral("文本")},
            {QStringLiteral("manualSpoken"), false}, {QStringLiteral("provider"), QStringLiteral("qwen-local")},
            {QStringLiteral("model"), QStringLiteral("Qwen3-TTS-12Hz-0.6B-Base")}, {QStringLiteral("modelVersion"), QStringLiteral("test-model")},
            {QStringLiteral("language"), QStringLiteral("Chinese")}, {QStringLiteral("voiceVersionId"), versionId}, {QStringLiteral("parameters"), QJsonObject{}}};
        auto document = VoiceDocument::empty();
        const auto legacyHash = VoiceDocument::inputKey(document, item);
        item.insert(QStringLiteral("voicePackageId"), *packageId);
        item.insert(QStringLiteral("referenceSchemeId"), QStringLiteral("scheme-a")); item.insert(QStringLiteral("engineBindingId"), QStringLiteral("binding-a"));
        const auto firstHash = VoiceDocument::inputKey(document, item);
        item.insert(QStringLiteral("referenceSchemeId"), QStringLiteral("scheme-b"));
        QVERIFY(firstHash != VoiceDocument::inputKey(document, item));
        item.remove(QStringLiteral("voicePackageId")); item.remove(QStringLiteral("referenceSchemeId")); item.remove(QStringLiteral("engineBindingId"));
        QCOMPARE(VoiceDocument::inputKey(document, item), legacyHash);
        item.insert(QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        item.insert(QStringLiteral("inputVersion"), QStringLiteral("1")); item.insert(QStringLiteral("selectedTake"), QJsonObject{});
        item.insert(QStringLiteral("voicePackageId"), *packageId);
        item.insert(QStringLiteral("referenceSchemeId"), QStringLiteral("scheme-a")); item.insert(QStringLiteral("engineBindingId"), QStringLiteral("binding-a"));
        document.insert(QStringLiteral("segments"), QJsonArray{item});
        ProjectStore project(directory.filePath(QStringLiteral("state.subcue-project"))); QVERIFY(project.create(&error));
        const auto jobId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QJsonObject input{{QStringLiteral("segmentId"), item.value(QStringLiteral("id"))}, {QStringLiteral("inputVersion"), QStringLiteral("1")},
            {QStringLiteral("spokenText"), QStringLiteral("文本")}, {QStringLiteral("provider"), item.value(QStringLiteral("provider"))},
            {QStringLiteral("model"), item.value(QStringLiteral("model"))}, {QStringLiteral("modelVersion"), item.value(QStringLiteral("modelVersion"))},
            {QStringLiteral("language"), item.value(QStringLiteral("language"))}, {QStringLiteral("voiceVersionId"), versionId},
            {QStringLiteral("parameters"), QJsonObject{}}, {QStringLiteral("voicePackageId"), *packageId},
            {QStringLiteral("referenceSchemeId"), QStringLiteral("scheme-a")}, {QStringLiteral("engineBindingId"), QStringLiteral("binding-a")}};
        QVERIFY2(project.enqueue(jobId, input, &error), qPrintable(error));
        QVERIFY2(project.finish(jobId, QUuid::createUuid().toString(QUuid::WithoutBraces), media(), &error), qPrintable(error));
        const auto states = project.voiceGenerationStates(document, &error); QVERIFY2(!states.isEmpty(), qPrintable(error));
        QCOMPARE(states.value(item.value(QStringLiteral("id")).toString()).toObject().value(QStringLiteral("state")).toString(), QStringLiteral("candidate"));
    }

    void failedVersionRollsBackOnlyNewAssets()
    {
        QTemporaryDir directory; const auto path = directory.filePath(QStringLiteral("voices.sqlite"));
        VoicePackageStore store(path); QString error; QVERIFY(store.initialize(&error));
        const auto packageId = store.createPackage({{QStringLiteral("name"), QStringLiteral("空包")}}, {}, &error); QVERIFY(packageId);
        auto invalid = versionWithReference(media());
        invalid.insert(QStringLiteral("presets"), QJsonArray{QJsonObject{{QStringLiteral("name"), QString()}}});
        QVERIFY(!store.addVersion(*packageId, invalid, &error));
        QCOMPARE(store.versions(*packageId).size(), 0);
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".assets"))
            || QDir(path + QStringLiteral(".assets")).entryList(QDir::Files).isEmpty());
    }

    void migratesLegacyLibraryAndPreservesIds()
    {
        QTemporaryDir directory; const auto path = directory.filePath(QStringLiteral("legacy.sqlite"));
        const auto profile = QUuid::createUuid().toString(QUuid::WithoutBraces), versionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cloudProfile = QUuid::createUuid().toString(QUuid::WithoutBraces), cloudVersion = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto quality = AudioQuality::inspect(media()); QVERIFY(quality);
        QString error;
        QVERIFY2(createLegacyLibrary(path, profile, versionId, cloudProfile, cloudVersion, media(), *quality, &error), qPrintable(error));
        VoicePackageStore store(path); QVERIFY2(store.initialize(&error), qPrintable(error));
        QCOMPARE(store.packages(true).size(), 2);
        const auto migrated = store.version(versionId); QVERIFY2(migrated, qPrintable(error));
        QCOMPARE(migrated->value(QStringLiteral("voicePackageId")).toString(), profile);
        QCOMPARE(migrated->value(QStringLiteral("metadata")).toObject().value(QStringLiteral("referenceLanguage")).toString(), QStringLiteral("Japanese"));
        QCOMPARE(migrated->value(QStringLiteral("referenceSha256")).toString(), QString::fromLatin1(quality->sha256.toHex()));
        QCOMPARE(store.defaultVersion(profile), versionId);
        const auto cloud = store.version(cloudVersion); QVERIFY(cloud);
        QCOMPARE(cloud->value(QStringLiteral("metadata")).toObject().value(QStringLiteral("providerVoiceId")).toString(), QStringLiteral("cloud-voice"));
        QVERIFY(QFileInfo(path + QStringLiteral(".assets")).isDir());
        const auto backupRoot = directory.filePath(QStringLiteral("voice-migration-backups"));
        QCOMPARE(QDir(backupRoot).entryList({QStringLiteral("*.sqlite")}, QDir::Files).size(), 1);
    }
};

} // namespace

QTEST_GUILESS_MAIN(VoicePackageTests)
#include "test_voice_package.moc"
