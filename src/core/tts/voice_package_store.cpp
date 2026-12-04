#include "tts/voice_package_store.h"
#include "tts/reference_samples.h"

#include "project/asset_file.h"
#include "project/project_store.h"
#include "roughcut/rough_cut_project.h"
#include "tts/voice_package_types.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QLockFile>
#include <QtCore/QUuid>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

#include <algorithm>

namespace subcue {
namespace {

bool fail(QString *error, const QString &message)
{
    if (error) *error = message;
    return false;
}

QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString validUuid(const QString &value)
{
    const auto parsed = QUuid(value);
    return !parsed.isNull() && parsed.toString(QUuid::WithoutBraces) == value ? value : QString();
}

QByteArray json(const QJsonObject &value)
{
    return QJsonDocument(value).toJson(QJsonDocument::Compact);
}

QJsonObject object(const QByteArray &value)
{
    return QJsonDocument::fromJson(value).object();
}

QString text(const QJsonValue &value)
{
    const auto result = value.toString();
    return result.isNull() ? QStringLiteral("") : result;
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

bool validMetadata(const QJsonObject &metadata)
{
    return QJsonDocument(metadata).toJson(QJsonDocument::Compact).size() <= 1024 * 1024 && !containsSecret(metadata);
}

class Connection final {
public:
    explicit Connection(const QString &path)
        : name(uuid()), db(QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name))
    {
        db.setDatabaseName(path);
        db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=3000"));
    }
    ~Connection() { db.close(); db = {}; QSqlDatabase::removeDatabase(name); }
    bool open(QString *error)
    {
        if (!db.open()) return fail(error, db.lastError().text());
        QSqlQuery query(db);
        return query.exec(QStringLiteral("PRAGMA foreign_keys=ON")) || fail(error, query.lastError().text());
    }
    QString name;
    QSqlDatabase db;
};

bool createSchema(QSqlDatabase &db, QString *error)
{
    QSqlQuery query(db);
    for (const auto &sql : {
        "CREATE TABLE IF NOT EXISTS library(version INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS voice_packages(id TEXT PRIMARY KEY,name TEXT NOT NULL,description TEXT NOT NULL DEFAULT '',cover_asset_id TEXT,archived INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL,updated_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS reference_assets(id TEXT PRIMARY KEY,package_id TEXT NOT NULL REFERENCES voice_packages(id),kind TEXT NOT NULL,path TEXT NOT NULL,sha256 BLOB NOT NULL,size INTEGER NOT NULL,source_asset_id TEXT REFERENCES reference_assets(id),source_range TEXT NOT NULL DEFAULT '{}',metadata TEXT NOT NULL,created_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS reference_schemes(id TEXT PRIMARY KEY,package_id TEXT NOT NULL REFERENCES voice_packages(id),name TEXT NOT NULL,transcript TEXT NOT NULL,language TEXT NOT NULL,processing_json TEXT NOT NULL,quality_json TEXT NOT NULL,created_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS reference_scheme_assets(scheme_id TEXT NOT NULL REFERENCES reference_schemes(id),asset_id TEXT NOT NULL REFERENCES reference_assets(id),role TEXT NOT NULL,position INTEGER NOT NULL,PRIMARY KEY(scheme_id,asset_id,role))",
        "CREATE TABLE IF NOT EXISTS voice_versions(id TEXT PRIMARY KEY,package_id TEXT NOT NULL REFERENCES voice_packages(id),version_no INTEGER NOT NULL,default_scheme_id TEXT REFERENCES reference_schemes(id),metadata TEXT NOT NULL,created_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS voice_version_schemes(version_id TEXT NOT NULL REFERENCES voice_versions(id),scheme_id TEXT NOT NULL REFERENCES reference_schemes(id),position INTEGER NOT NULL,PRIMARY KEY(version_id,scheme_id))",
        "CREATE TABLE IF NOT EXISTS engine_bindings(id TEXT PRIMARY KEY,version_id TEXT NOT NULL REFERENCES voice_versions(id),engine TEXT NOT NULL,model_id TEXT NOT NULL,model_version TEXT NOT NULL,status TEXT NOT NULL,config_json TEXT NOT NULL)",
        "CREATE TABLE IF NOT EXISTS voice_presets(id TEXT PRIMARY KEY,version_id TEXT NOT NULL REFERENCES voice_versions(id),name TEXT NOT NULL,engine TEXT NOT NULL,parameters_json TEXT NOT NULL)",
        "CREATE TABLE IF NOT EXISTS package_defaults(package_id TEXT PRIMARY KEY REFERENCES voice_packages(id),version_id TEXT NOT NULL REFERENCES voice_versions(id))",
        "CREATE INDEX IF NOT EXISTS reference_assets_package ON reference_assets(package_id,created_at)",
        "CREATE INDEX IF NOT EXISTS voice_versions_package ON voice_versions(package_id,version_no)",
    }) {
        if (!query.exec(QString::fromLatin1(sql))) return fail(error, query.lastError().text());
    }
    return true;
}

bool tableExists(QSqlDatabase &db, const QString &name)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table' AND name=?"));
    query.addBindValue(name);
    return query.exec() && query.next();
}

bool migrateLegacy(QSqlDatabase &db, int legacyVersion, QString *error)
{
    if (!db.transaction()) return fail(error, db.lastError().text());
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("ALTER TABLE profiles RENAME TO legacy_profiles"))
        || !query.exec(QStringLiteral("ALTER TABLE voice_versions RENAME TO legacy_voice_versions"))
        || !createSchema(db, error)) {
        db.rollback(); return false;
    }
    if (legacyVersion >= 2 && tableExists(db, QStringLiteral("profile_defaults"))
        && !query.exec(QStringLiteral("ALTER TABLE profile_defaults RENAME TO legacy_profile_defaults"))) {
        db.rollback(); return fail(error, query.lastError().text());
    }
    const auto now = QDateTime::currentMSecsSinceEpoch();
    query.prepare(QStringLiteral("INSERT INTO voice_packages(id,name,archived,created_at,updated_at) SELECT id,name,archived,?,? FROM legacy_profiles"));
    query.addBindValue(now); query.addBindValue(now);
    if (!query.exec()) { db.rollback(); return fail(error, query.lastError().text()); }

    if (!query.exec(QStringLiteral("SELECT rowid,id,profile_id,metadata,reference_path,reference_sha256,created_at FROM legacy_voice_versions ORDER BY rowid"))) {
        db.rollback(); return fail(error, query.lastError().text());
    }
    while (query.next()) {
        const auto versionId = query.value(1).toString();
        const auto packageId = query.value(2).toString();
        const auto metadata = object(query.value(3).toByteArray());
        const auto referencePath = query.value(4).toString();
        const auto referenceHash = query.value(5).toByteArray();
        const auto createdAt = query.value(6).toLongLong();
        if (!validMetadata(metadata)) { db.rollback(); return fail(error, QStringLiteral("旧声音版本元数据无效。")); }
        QString schemeId;
        if (!referencePath.isEmpty()) {
            const auto assetId = uuid();
            schemeId = uuid();
            const auto fullPath = QDir(db.databaseName() + QStringLiteral(".assets")).filePath(referencePath);
            QJsonObject assetMetadata;
            if (!QFileInfo(fullPath).isFile()) assetMetadata.insert(QStringLiteral("missingAtMigration"), true);
            QSqlQuery write(db);
            write.prepare(QStringLiteral("INSERT INTO reference_assets VALUES(?,?,?,?,?,?,?,?,?,?)"));
            write.addBindValue(assetId); write.addBindValue(packageId); write.addBindValue(QStringLiteral("reference"));
            write.addBindValue(referencePath); write.addBindValue(referenceHash); write.addBindValue(QFileInfo(fullPath).isFile() ? QFileInfo(fullPath).size() : 0);
            write.addBindValue(QVariant()); write.addBindValue(QStringLiteral("{}")); write.addBindValue(json(assetMetadata)); write.addBindValue(createdAt);
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
            write.prepare(QStringLiteral("INSERT INTO reference_schemes VALUES(?,?,?,?,?,?,?,?)"));
            write.addBindValue(schemeId); write.addBindValue(packageId); write.addBindValue(QStringLiteral("默认参考"));
            write.addBindValue(text(metadata.value(QStringLiteral("referenceText"))));
            write.addBindValue(metadata.value(QStringLiteral("referenceLanguage")).toString(QStringLiteral("Chinese")));
            write.addBindValue(QStringLiteral("{}")); write.addBindValue(QJsonDocument(metadata.value(QStringLiteral("quality")).toObject()).toJson(QJsonDocument::Compact));
            write.addBindValue(createdAt);
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
            write.prepare(QStringLiteral("INSERT INTO reference_scheme_assets VALUES(?,?,?,0)"));
            write.addBindValue(schemeId); write.addBindValue(assetId); write.addBindValue(QStringLiteral("primary"));
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
        }
        QSqlQuery write(db);
        write.prepare(QStringLiteral("INSERT INTO voice_versions VALUES(?,?,?,?,?,?)"));
        write.addBindValue(versionId); write.addBindValue(packageId); write.addBindValue(query.value(0).toLongLong());
        write.addBindValue(schemeId.isEmpty() ? QVariant() : QVariant(schemeId)); write.addBindValue(json(metadata)); write.addBindValue(createdAt);
        if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
        if (!schemeId.isEmpty()) {
            write.prepare(QStringLiteral("INSERT INTO voice_version_schemes VALUES(?,?,0)"));
            write.addBindValue(versionId); write.addBindValue(schemeId);
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
        }
        const auto provider = metadata.value(QStringLiteral("provider")).toString();
        if (!provider.isEmpty()) {
            write.prepare(QStringLiteral("INSERT INTO engine_bindings VALUES(?,?,?,?,?,?,?)"));
            write.addBindValue(uuid()); write.addBindValue(versionId); write.addBindValue(provider);
            write.addBindValue(text(metadata.value(QStringLiteral("model"))));
            write.addBindValue(text(metadata.value(QStringLiteral("modelVersion"))));
            write.addBindValue(QStringLiteral("legacy")); write.addBindValue(json(metadata));
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
        }
        const auto preset = metadata.value(QStringLiteral("preset")).toObject();
        if (!preset.isEmpty()) {
            write.prepare(QStringLiteral("INSERT INTO voice_presets VALUES(?,?,?,?,?)"));
            write.addBindValue(uuid()); write.addBindValue(versionId); write.addBindValue(preset.value(QStringLiteral("name")).toString());
            write.addBindValue(provider); write.addBindValue(QJsonDocument(preset).toJson(QJsonDocument::Compact));
            if (!write.exec()) { db.rollback(); return fail(error, write.lastError().text()); }
        }
    }
    if (legacyVersion >= 2 && tableExists(db, QStringLiteral("legacy_profile_defaults"))
        && !query.exec(QStringLiteral("INSERT INTO package_defaults SELECT * FROM legacy_profile_defaults"))) {
        db.rollback(); return fail(error, query.lastError().text());
    }
    if (!query.exec(QStringLiteral("UPDATE library SET version=3"))
        || (legacyVersion >= 2 && tableExists(db, QStringLiteral("legacy_profile_defaults"))
            && !query.exec(QStringLiteral("DROP TABLE legacy_profile_defaults")))
        || !query.exec(QStringLiteral("DROP TABLE legacy_voice_versions"))
        || !query.exec(QStringLiteral("DROP TABLE legacy_profiles"))) {
        db.rollback(); return fail(error, query.lastError().text());
    }
    return db.commit() || fail(error, db.lastError().text());
}

} // namespace

namespace {

std::optional<QString> storeAsset(QSqlDatabase &db, const QString &libraryPath, const QString &packageId,
    const QJsonObject &asset, QString *error, const std::atomic<bool> *cancel, QStringList &createdAssets)
{
    const auto id = asset.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(asset.value(QStringLiteral("id")).toString());
    const auto kind = asset.value(QStringLiteral("kind")).toString(QStringLiteral("reference"));
    if (id.isEmpty() || kind.isEmpty() || kind.size() > 32) { fail(error, QStringLiteral("声音资产 ID 或类型无效。")); return {}; }
    const auto sourcePath = asset.value(QStringLiteral("sourcePath")).toString(asset.value(QStringLiteral("path")).toString());
    if (sourcePath.isEmpty()) { fail(error, QStringLiteral("声音资产缺少文件路径。")); return {}; }
    QString storedPath;
    QByteArray hash;
    qint64 size = 0;
    if (QFileInfo(sourcePath).isAbsolute()) {
        bool created = false;
        const auto copied = copyAssetFile(sourcePath, libraryPath + QStringLiteral(".assets"), error, cancel, &created);
        if (!copied) return {};
        storedPath = copied->first; hash = copied->second; size = QFileInfo(sourcePath).size();
        if (created) createdAssets.append(QDir(libraryPath + QStringLiteral(".assets")).filePath(storedPath));
    } else {
        storedPath = sourcePath;
        const auto fullPath = QDir(libraryPath + QStringLiteral(".assets")).filePath(storedPath);
        if (QFileInfo(storedPath).fileName() != storedPath || !QFileInfo(fullPath).isFile()) {
            fail(error, QStringLiteral("声音资产相对路径无效或文件不存在。")); return {};
        }
        hash = RoughCutProjectSerializer::mediaSha256(fullPath, error, cancel);
        if (hash.isEmpty()) return {};
        size = QFileInfo(fullPath).size();
    }
    const auto expected = QByteArray::fromHex(asset.value(QStringLiteral("sha256")).toString().toLatin1());
    if ((!asset.value(QStringLiteral("sha256")).toString().isEmpty() && expected != hash)
        || (cancel && cancel->load())) { fail(error, QStringLiteral("声音资产哈希不匹配或操作已取消。")); return {}; }
    const auto sourceAssetId = asset.value(QStringLiteral("sourceAssetId")).toString();
    if (!sourceAssetId.isEmpty() && validUuid(sourceAssetId).isEmpty()) { fail(error, QStringLiteral("派生资产来源 ID 无效。")); return {}; }
    const auto metadata = asset.value(QStringLiteral("metadata")).toObject();
    if (!validMetadata(metadata)) { fail(error, QStringLiteral("声音资产元数据无效。")); return {}; }
    const auto range = asset.value(QStringLiteral("sourceRange"));
    const auto rangeText = range.isString() ? range.toString() : QString::fromUtf8(QJsonDocument(range.toObject()).toJson(QJsonDocument::Compact));
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT INTO reference_assets VALUES(?,?,?,?,?,?,?,?,?,?)"));
    query.addBindValue(id); query.addBindValue(packageId); query.addBindValue(kind); query.addBindValue(storedPath);
    query.addBindValue(hash); query.addBindValue(size);
    query.addBindValue(sourceAssetId.isEmpty() ? QVariant() : QVariant(sourceAssetId));
    query.addBindValue(rangeText); query.addBindValue(json(metadata));
    query.addBindValue(asset.value(QStringLiteral("createdAt")).toInteger(QDateTime::currentMSecsSinceEpoch()));
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    return id;
}

std::optional<QString> storeScheme(QSqlDatabase &db, const QString &libraryPath, const QString &packageId,
    const QJsonObject &scheme, QString *error, const std::atomic<bool> *cancel, QStringList &createdAssets)
{
    const auto id = scheme.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(scheme.value(QStringLiteral("id")).toString());
    auto assets = scheme.value(QStringLiteral("assets")).toArray();
    if (id.isEmpty() || assets.isEmpty() || assets.size() > 2000) { fail(error, QStringLiteral("参考方案需要有效的 ID 和至少一个音频资产。")); return {}; }
    for (int index = 0; index < assets.size(); ++index) {
        auto asset = assets[index].toObject();
        if (asset.value(QStringLiteral("id")).toString().isEmpty()) asset.insert(QStringLiteral("id"), uuid());
        assets[index] = asset;
    }
    const auto processing = scheme.value(QStringLiteral("processing")).toObject();
    const auto quality = scheme.value(QStringLiteral("quality")).toObject();
    if (!validMetadata(processing) || !validMetadata(quality)) { fail(error, QStringLiteral("参考处理或质检元数据无效。")); return {}; }
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT INTO reference_schemes VALUES(?,?,?,?,?,?,?,?)"));
    query.addBindValue(id); query.addBindValue(packageId);
    query.addBindValue(scheme.value(QStringLiteral("name")).toString(QStringLiteral("默认参考")));
    query.addBindValue(text(scheme.value(QStringLiteral("transcript"))));
    query.addBindValue(scheme.value(QStringLiteral("language")).toString(QStringLiteral("Chinese")));
    query.addBindValue(QJsonDocument(processing).toJson(QJsonDocument::Compact));
    query.addBindValue(QJsonDocument(quality).toJson(QJsonDocument::Compact));
    query.addBindValue(scheme.value(QStringLiteral("createdAt")).toInteger(QDateTime::currentMSecsSinceEpoch()));
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    for (const bool sourcePass : {true, false}) {
        for (const auto &value : assets) {
            const auto asset = value.toObject();
            if (asset.value(QStringLiteral("sourceAssetId")).toString().isEmpty() != sourcePass) continue;
            if (!storeAsset(db, libraryPath, packageId, asset, error, cancel, createdAssets)) return {};
        }
    }
    int position = 0;
    for (const auto &value : assets) {
        const auto asset = value.toObject();
        query.prepare(QStringLiteral("INSERT INTO reference_scheme_assets VALUES(?,?,?,?)"));
        query.addBindValue(id); query.addBindValue(asset.value(QStringLiteral("id")).toString());
        query.addBindValue(position == 0 ? QStringLiteral("primary") : QStringLiteral("auxiliary"));
        query.addBindValue(position++);
        if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    }
    return id;
}

std::optional<QString> storeVersion(QSqlDatabase &db, const QString &libraryPath, const QString &packageId,
    const QJsonObject &version, QString *error, const std::atomic<bool> *cancel, QStringList &createdAssets)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT archived FROM voice_packages WHERE id=?")); query.addBindValue(packageId);
    if (!query.exec() || !query.next() || query.value(0).toBool()) { fail(error, QStringLiteral("声音包不存在或已停用。")); return {}; }
    if (version.isEmpty() || (version.value(QStringLiteral("metadata")).toObject().isEmpty()
        && version.value(QStringLiteral("schemes")).toArray().isEmpty()
        && version.value(QStringLiteral("bindings")).toArray().isEmpty()
        && version.value(QStringLiteral("presets")).toArray().isEmpty())) {
        fail(error, QStringLiteral("声音版本内容为空。")); return {};
    }
    const auto id = version.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(version.value(QStringLiteral("id")).toString());
    if (id.isEmpty()) { fail(error, QStringLiteral("声音版本 ID 无效。")); return {}; }
    auto metadata = version.value(QStringLiteral("metadata")).toObject();
    if (!validMetadata(metadata)) { fail(error, QStringLiteral("声音版本元数据无效。")); return {}; }
    QStringList schemeIds;
    const auto schemes = version.value(QStringLiteral("schemes")).toArray();
    if (schemes.size() > 2000) { fail(error, QStringLiteral("声音版本的参考方案过多。")); return {}; }
    QJsonObject defaultScheme;
    for (const auto &value : schemes) {
        const auto schemeId = storeScheme(db, libraryPath, packageId, value.toObject(), error, cancel, createdAssets);
        if (!schemeId) return {};
        schemeIds.append(*schemeId);
        if (defaultScheme.isEmpty()) defaultScheme = value.toObject();
    }
    auto defaultSchemeId = version.value(QStringLiteral("defaultSchemeId")).toString();
    if (defaultSchemeId.isEmpty() && !schemeIds.isEmpty()) defaultSchemeId = schemeIds.first();
    if (!defaultSchemeId.isEmpty() && !schemeIds.contains(defaultSchemeId)) { fail(error, QStringLiteral("默认参考方案不属于当前版本。")); return {}; }
    if (!defaultScheme.isEmpty()) {
    }
    query.prepare(QStringLiteral("SELECT COALESCE(MAX(version_no),0)+1 FROM voice_versions WHERE package_id=?")); query.addBindValue(packageId);
    if (!query.exec() || !query.next()) { fail(error, query.lastError().text()); return {}; }
    const auto versionNo = query.value(0).toLongLong();
    const auto createdAt = version.value(QStringLiteral("createdAt")).toInteger(QDateTime::currentMSecsSinceEpoch());
    query.prepare(QStringLiteral("INSERT INTO voice_versions VALUES(?,?,?,?,?,?)"));
    query.addBindValue(id); query.addBindValue(packageId); query.addBindValue(versionNo);
    query.addBindValue(defaultSchemeId.isEmpty() ? QVariant() : QVariant(defaultSchemeId));
    query.addBindValue(json(metadata)); query.addBindValue(createdAt);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    for (int index = 0; index < schemeIds.size(); ++index) {
        query.prepare(QStringLiteral("INSERT INTO voice_version_schemes VALUES(?,?,?)"));
        query.addBindValue(id); query.addBindValue(schemeIds[index]); query.addBindValue(index);
        if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    }
    for (const auto &value : version.value(QStringLiteral("bindings")).toArray()) {
        const auto binding = value.toObject(); const auto engine = binding.value(QStringLiteral("engine")).toString();
        const auto config = binding.value(QStringLiteral("config")).toObject();
        if (engine.isEmpty() || !validMetadata(config)) { fail(error, QStringLiteral("引擎绑定或配置无效。")); return {}; }
        query.prepare(QStringLiteral("INSERT INTO engine_bindings VALUES(?,?,?,?,?,?,?)"));
        query.addBindValue(binding.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(binding.value(QStringLiteral("id")).toString()));
        query.addBindValue(id); query.addBindValue(engine); query.addBindValue(text(binding.value(QStringLiteral("modelId"))));
        query.addBindValue(text(binding.value(QStringLiteral("modelVersion"))));
        query.addBindValue(binding.value(QStringLiteral("status")).toString(QStringLiteral("unverified")));
        query.addBindValue(json(config));
        if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    }
    for (const auto &value : version.value(QStringLiteral("presets")).toArray()) {
        const auto preset = value.toObject();
        if (preset.value(QStringLiteral("name")).toString().trimmed().isEmpty()) { fail(error, QStringLiteral("预设名称不能为空。")); return {}; }
        query.prepare(QStringLiteral("INSERT INTO voice_presets VALUES(?,?,?,?,?)"));
        query.addBindValue(preset.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(preset.value(QStringLiteral("id")).toString()));
        query.addBindValue(id); query.addBindValue(preset.value(QStringLiteral("name")).toString().trimmed());
        query.addBindValue(text(preset.value(QStringLiteral("engine"))));
        query.addBindValue(QJsonDocument(preset.value(QStringLiteral("parameters")).toObject()).toJson(QJsonDocument::Compact));
        if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    }
    return id;
}

void rollbackAssets(QSqlDatabase &db, const QStringList &createdAssets)
{
    db.rollback();
    for (const auto &path : createdAssets) QFile::remove(path);
}

} // namespace

VoicePackageStore::VoicePackageStore(QString path) : path_(std::move(path)) {}

bool VoicePackageStore::initialize(QString *error)
{
    if (!QDir().mkpath(QFileInfo(path_).absolutePath())) return fail(error, QStringLiteral("无法创建声音包目录。"));
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) return fail(error, QStringLiteral("声音库正在被其他操作使用。"));
    Connection connection(path_);
    if (!connection.open(error)) return false;
    if (!tableExists(connection.db, QStringLiteral("library"))) {
        if (!connection.db.transaction() || !createSchema(connection.db, error)) return false;
        QSqlQuery query(connection.db);
        if (!query.exec(QStringLiteral("INSERT INTO library VALUES(3)"))) { connection.db.rollback(); return fail(error, query.lastError().text()); }
        return connection.db.commit() || fail(error, connection.db.lastError().text());
    }
    QSqlQuery query(connection.db);
    if (!query.exec(QStringLiteral("SELECT version FROM library")) || !query.next()) return fail(error, QStringLiteral("声音库版本记录无效。"));
    const auto version = query.value(0).toInt();
    if (query.next()) return fail(error, QStringLiteral("声音库版本记录无效。"));
    if (version == kVoicePackageSchemaVersion) return createSchema(connection.db, error);
    if (version != 1 && version != 2) return fail(error, QStringLiteral("不支持的声音库版本。"));
    const auto backupDirectory = QFileInfo(path_).absoluteDir().filePath(QStringLiteral("voice-migration-backups"));
    const auto backup = QDir(backupDirectory).filePath(QStringLiteral("voices-v%1-%2-%3.sqlite")
        .arg(version).arg(QDateTime::currentMSecsSinceEpoch()).arg(uuid()));
    if (!QDir().mkpath(backupDirectory) || !QFile::copy(path_, backup)) return fail(error, QStringLiteral("无法备份旧声音库，未执行迁移。"));
    return migrateLegacy(connection.db, version, error);
}

std::optional<QString> VoicePackageStore::createPackage(QJsonObject package, const QJsonArray &versions,
    QString *error, const std::atomic<bool> *cancel)
{
    const auto name = package.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty() || name.size() > 256 || versions.size() > 2000) {
        fail(error, QStringLiteral("声音包名称为空、过长或版本过多。")); return {};
    }
    const auto id = package.value(QStringLiteral("id")).toString().isEmpty() ? uuid() : validUuid(package.value(QStringLiteral("id")).toString());
    if (id.isEmpty()) { fail(error, QStringLiteral("声音包 UUID 无效。")); return {}; }
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) { fail(error, QStringLiteral("声音库正在被其他操作使用。")); return {}; }
    Connection connection(path_);
    if (!connection.open(error) || !connection.db.transaction()) return {};
    QStringList createdAssets;
    QSqlQuery query(connection.db);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto createdAt = package.value(QStringLiteral("createdAt")).toInteger(now);
    query.prepare(QStringLiteral("INSERT INTO voice_packages(id,name,description,archived,created_at,updated_at) VALUES(?,?,?,0,?,?)"));
    query.addBindValue(id); query.addBindValue(name);
    query.addBindValue(text(package.value(QStringLiteral("description"))));
    query.addBindValue(createdAt); query.addBindValue(package.value(QStringLiteral("updatedAt")).toInteger(now));
    if (!query.exec()) { rollbackAssets(connection.db, createdAssets); fail(error, query.lastError().text()); return {}; }
    const auto cover = package.value(QStringLiteral("coverAsset")).toObject();
    if (!cover.isEmpty()) {
        auto coverAsset = cover; coverAsset.insert(QStringLiteral("kind"), QStringLiteral("cover"));
        const auto coverId = storeAsset(connection.db, path_, id, coverAsset, error, cancel, createdAssets);
        if (!coverId) { rollbackAssets(connection.db, createdAssets); return {}; }
        query.prepare(QStringLiteral("UPDATE voice_packages SET cover_asset_id=? WHERE id=?"));
        query.addBindValue(*coverId); query.addBindValue(id);
        if (!query.exec()) { rollbackAssets(connection.db, createdAssets); fail(error, query.lastError().text()); return {}; }
    }
    QString defaultId = package.value(QStringLiteral("defaultVersionId")).toString();
    for (const auto &value : versions) {
        if (cancel && cancel->load()) { rollbackAssets(connection.db, createdAssets); fail(error, QStringLiteral("声音包创建已取消。")); return {}; }
        const auto versionId = storeVersion(connection.db, path_, id, value.toObject(), error, cancel, createdAssets);
        if (!versionId) { rollbackAssets(connection.db, createdAssets); return {}; }
        if (defaultId.isEmpty()) defaultId = *versionId;
    }
    if (!defaultId.isEmpty()) {
        query.prepare(QStringLiteral("INSERT INTO package_defaults VALUES(?,?)")); query.addBindValue(id); query.addBindValue(defaultId);
        if (!query.exec()) { rollbackAssets(connection.db, createdAssets); fail(error, query.lastError().text()); return {}; }
    }
    if (package.value(QStringLiteral("archived")).toBool()) {
        query.prepare(QStringLiteral("UPDATE voice_packages SET archived=1 WHERE id=?")); query.addBindValue(id);
        if (!query.exec()) { rollbackAssets(connection.db, createdAssets); fail(error, query.lastError().text()); return {}; }
    }
    if (!connection.db.commit()) { rollbackAssets(connection.db, createdAssets); fail(error, connection.db.lastError().text()); return {}; }
    return id;
}

std::optional<QString> VoicePackageStore::addVersion(const QString &packageId, const QJsonObject &version,
    QString *error, const std::atomic<bool> *cancel)
{
    if (validUuid(packageId).isEmpty()) { fail(error, QStringLiteral("声音包 UUID 无效。")); return {}; }
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) { fail(error, QStringLiteral("声音库正在被其他操作使用。")); return {}; }
    Connection connection(path_);
    if (!connection.open(error) || !connection.db.transaction()) return {};
    QStringList createdAssets;
    const auto id = storeVersion(connection.db, path_, packageId, version, error, cancel, createdAssets);
    if (!id) { rollbackAssets(connection.db, createdAssets); return {}; }
    if (cancel && cancel->load()) {
        rollbackAssets(connection.db, createdAssets); fail(error, QStringLiteral("声音版本创建已取消。")); return {};
    }
    if (!connection.db.commit()) { rollbackAssets(connection.db, createdAssets); fail(error, connection.db.lastError().text()); return {}; }
    return id;
}

bool VoicePackageStore::renamePackage(const QString &id, const QString &name, const QString &description, QString *error)
{
    if (validUuid(id).isEmpty() || name.trimmed().isEmpty() || name.size() > 256 || description.size() > 4096)
        return fail(error, QStringLiteral("声音包身份、名称或描述无效。"));
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) return fail(error, QStringLiteral("声音库正在被其他操作使用。"));
    Connection connection(path_); if (!connection.open(error)) return false;
    QSqlQuery query(connection.db);
    query.prepare(QStringLiteral("UPDATE voice_packages SET name=?,description=?,updated_at=? WHERE id=?"));
    query.addBindValue(name.trimmed()); query.addBindValue(description.isNull() ? QStringLiteral("") : description);
    query.addBindValue(QDateTime::currentMSecsSinceEpoch()); query.addBindValue(id);
    if (!query.exec()) return fail(error, query.lastError().text());
    return query.numRowsAffected() == 1 || fail(error, QStringLiteral("声音包不存在或重命名失败：%1（影响行数 %2）").arg(id).arg(query.numRowsAffected()));
}

bool VoicePackageStore::setPackageArchived(const QString &id, bool archived, QString *error)
{
    if (validUuid(id).isEmpty()) return fail(error, QStringLiteral("声音包 UUID 无效。"));
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) return fail(error, QStringLiteral("声音库正在被其他操作使用。"));
    Connection connection(path_); if (!connection.open(error)) return false;
    QSqlQuery query(connection.db); query.prepare(QStringLiteral("UPDATE voice_packages SET archived=?,updated_at=? WHERE id=?"));
    query.addBindValue(archived); query.addBindValue(QDateTime::currentMSecsSinceEpoch()); query.addBindValue(id);
    return (query.exec() && query.numRowsAffected() == 1) || fail(error, QStringLiteral("声音包不存在或状态更新失败。"));
}

bool VoicePackageStore::setDefaultVersion(const QString &packageId, const QString &versionId, QString *error)
{
    if (validUuid(packageId).isEmpty() || validUuid(versionId).isEmpty()) return fail(error, QStringLiteral("声音包或版本 UUID 无效。"));
    QLockFile lock(path_ + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) return fail(error, QStringLiteral("声音库正在被其他操作使用。"));
    Connection connection(path_); if (!connection.open(error)) return false;
    QSqlQuery query(connection.db);
    query.prepare(QStringLiteral("SELECT voice_versions.metadata,reference_assets.path FROM voice_versions LEFT JOIN reference_schemes ON reference_schemes.id=voice_versions.default_scheme_id LEFT JOIN reference_scheme_assets ON reference_scheme_assets.scheme_id=reference_schemes.id AND reference_scheme_assets.role='primary' LEFT JOIN reference_assets ON reference_assets.id=reference_scheme_assets.asset_id WHERE voice_versions.id=? AND voice_versions.package_id=?"));
    query.addBindValue(versionId); query.addBindValue(packageId);
    if (!query.exec() || !query.next()) return fail(error, QStringLiteral("默认版本不属于该声音包。"));
    const auto metadata = object(query.value(0).toByteArray());
    const auto reference = query.value(1).toString();
    if (!reference.isEmpty() && (metadata.value(QStringLiteral("qualityState")).toString() != QStringLiteral("approved")
            || !QFileInfo(QDir(path_ + QStringLiteral(".assets")).filePath(reference)).isFile()))
        return fail(error, QStringLiteral("默认参考必须已完成质检且文件可用。"));
    if (reference.isEmpty() && metadata.value(QStringLiteral("providerVoiceId")).toString().isEmpty()
        && metadata.value(QStringLiteral("qualityState")).toString() != QStringLiteral("approved"))
        return fail(error, QStringLiteral("无参考的版本尚未通过验证，不能设为默认。"));
    query.prepare(QStringLiteral("INSERT INTO package_defaults VALUES(?,?) ON CONFLICT(package_id) DO UPDATE SET version_id=excluded.version_id"));
    query.addBindValue(packageId); query.addBindValue(versionId);
    return query.exec() || fail(error, query.lastError().text());
}

QString VoicePackageStore::defaultVersion(const QString &packageId, QString *error) const
{
    if (!QFileInfo::exists(path_)) return {};
    Connection connection(path_); if (!connection.open(error)) return {};
    QSqlQuery query(connection.db); query.prepare(QStringLiteral("SELECT version_id FROM package_defaults WHERE package_id=?"));
    query.addBindValue(packageId);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    return query.next() ? query.value(0).toString() : QString();
}

namespace {

QJsonObject readAsset(QSqlDatabase &db, const QString &id)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT id,kind,path,sha256,size,source_asset_id,source_range,metadata,created_at FROM reference_assets WHERE id=?"));
    query.addBindValue(id);
    if (!query.exec() || !query.next()) return {};
    return {{QStringLiteral("id"), query.value(0).toString()}, {QStringLiteral("kind"), query.value(1).toString()},
        {QStringLiteral("path"), query.value(2).toString()}, {QStringLiteral("sha256"), QString::fromLatin1(query.value(3).toByteArray().toHex())},
        {QStringLiteral("size"), query.value(4).toLongLong()}, {QStringLiteral("sourceAssetId"), query.value(5).toString()},
        {QStringLiteral("sourceRange"), query.value(6).toString()}, {QStringLiteral("metadata"), object(query.value(7).toByteArray())},
        {QStringLiteral("createdAt"), query.value(8).toLongLong()}};
}

QJsonObject readScheme(QSqlDatabase &db, const QString &id)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT id,name,transcript,language,processing_json,quality_json,created_at FROM reference_schemes WHERE id=?"));
    query.addBindValue(id);
    if (!query.exec() || !query.next()) return {};
    QJsonArray assets;
    QSqlQuery links(db);
    links.prepare(QStringLiteral("SELECT asset_id FROM reference_scheme_assets WHERE scheme_id=? ORDER BY position"));
    links.addBindValue(id);
    if (!links.exec()) return {};
    while (links.next()) assets.append(readAsset(db, links.value(0).toString()));
    QJsonObject scheme{{QStringLiteral("id"), query.value(0).toString()}, {QStringLiteral("name"), query.value(1).toString()},
        {QStringLiteral("transcript"), query.value(2).toString()}, {QStringLiteral("language"), query.value(3).toString()},
        {QStringLiteral("processing"), object(query.value(4).toByteArray())}, {QStringLiteral("quality"), object(query.value(5).toByteArray())},
        {QStringLiteral("createdAt"), query.value(6).toLongLong()}, {QStringLiteral("assets"), assets}};
    scheme.insert(QStringLiteral("transcriptConfirmed"), !assets.isEmpty() && ReferenceSamples::transcriptConfirmed(scheme, assets.first().toObject()));
    return scheme;
}

std::optional<QJsonObject> readVersion(QSqlDatabase &db, const QString &libraryPath, const QString &id, QString *error)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT package_id,version_no,default_scheme_id,metadata,created_at FROM voice_versions WHERE id=?"));
    query.addBindValue(id);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    if (!query.next()) return {};
    const auto packageId = query.value(0).toString();
    const auto versionNo = query.value(1).toLongLong();
    const auto schemeId = query.value(2).toString();
    auto metadata = object(query.value(3).toByteArray());
    if (!validMetadata(metadata)) { fail(error, QStringLiteral("声音版本元数据损坏。")); return {}; }
    const auto createdAt = query.value(4).toLongLong();
    QString referenceId, referencePath, referenceHash;
    if (!schemeId.isEmpty()) {
        const auto scheme = readScheme(db, schemeId);
        if (scheme.isEmpty()) { fail(error, QStringLiteral("声音版本的默认参考方案缺失。")); return {}; }
        const auto assets = scheme.value(QStringLiteral("assets")).toArray();
        if (!assets.isEmpty()) {
            const auto asset = assets.first().toObject();
            referenceId = asset.value(QStringLiteral("id")).toString();
            referencePath = QDir(libraryPath + QStringLiteral(".assets")).filePath(asset.value(QStringLiteral("path")).toString());
            referenceHash = asset.value(QStringLiteral("sha256")).toString();
        }
    }
    QJsonArray schemes;
    query.prepare(QStringLiteral("SELECT scheme_id FROM voice_version_schemes WHERE version_id=? ORDER BY position")); query.addBindValue(id);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    while (query.next()) {
        const auto scheme = readScheme(db, query.value(0).toString());
        if (scheme.isEmpty()) { fail(error, QStringLiteral("声音版本参考方案缺失。")); return {}; }
        schemes.append(scheme);
    }
    QJsonArray bindings;
    query.prepare(QStringLiteral("SELECT id,engine,model_id,model_version,status,config_json FROM engine_bindings WHERE version_id=? ORDER BY rowid")); query.addBindValue(id);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    while (query.next()) bindings.append(QJsonObject{{QStringLiteral("id"), query.value(0).toString()}, {QStringLiteral("engine"), query.value(1).toString()},
        {QStringLiteral("modelId"), query.value(2).toString()}, {QStringLiteral("modelVersion"), query.value(3).toString()},
        {QStringLiteral("status"), query.value(4).toString()}, {QStringLiteral("config"), object(query.value(5).toByteArray())}});
    QJsonArray presets;
    query.prepare(QStringLiteral("SELECT id,name,engine,parameters_json FROM voice_presets WHERE version_id=? ORDER BY rowid")); query.addBindValue(id);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    while (query.next()) presets.append(QJsonObject{{QStringLiteral("id"), query.value(0).toString()}, {QStringLiteral("name"), query.value(1).toString()},
        {QStringLiteral("engine"), query.value(2).toString()}, {QStringLiteral("parameters"), object(query.value(3).toByteArray())}});
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("voiceId"), packageId}, {QStringLiteral("voicePackageId"), packageId},
        {QStringLiteral("versionNo"), versionNo}, {QStringLiteral("defaultSchemeId"), schemeId}, {QStringLiteral("referenceSchemeId"), schemeId},
        {QStringLiteral("referenceAssetId"), referenceId}, {QStringLiteral("referencePath"), referencePath},
        {QStringLiteral("referenceSha256"), referenceHash}, {QStringLiteral("metadata"), metadata}, {QStringLiteral("createdAt"), createdAt},
        {QStringLiteral("schemes"), schemes}, {QStringLiteral("bindings"), bindings}, {QStringLiteral("presets"), presets}};
}

} // namespace

QJsonArray VoicePackageStore::packages(bool includeArchived, int offset, int limit, QString *error) const
{
    QJsonArray result;
    if (!QFileInfo::exists(path_)) return result;
    Connection connection(path_); if (!connection.open(error)) return result;
    QSqlQuery query(connection.db);
    query.prepare(QStringLiteral("SELECT id,name,description,archived,created_at,updated_at,(SELECT version_id FROM package_defaults WHERE package_id=voice_packages.id) FROM voice_packages WHERE archived=0 OR ?=1 ORDER BY name,id LIMIT ? OFFSET ?"));
    query.addBindValue(includeArchived ? 1 : 0); query.addBindValue(std::clamp(limit, 1, 200)); query.addBindValue(std::max(0, offset));
    if (!query.exec()) { fail(error, query.lastError().text()); return result; }
    while (query.next()) result.append(QJsonObject{{QStringLiteral("id"), query.value(0).toString()}, {QStringLiteral("name"), query.value(1).toString()},
        {QStringLiteral("description"), query.value(2).toString()}, {QStringLiteral("archived"), query.value(3).toBool()},
        {QStringLiteral("createdAt"), query.value(4).toLongLong()}, {QStringLiteral("updatedAt"), query.value(5).toLongLong()},
        {QStringLiteral("defaultVersionId"), query.value(6).toString()}});
    return result;
}

QJsonArray VoicePackageStore::versions(const QString &packageId, int offset, int limit, QString *error) const
{
    QJsonArray result;
    if (!QFileInfo::exists(path_)) return result;
    Connection connection(path_); if (!connection.open(error)) return result;
    QSqlQuery query(connection.db);
    query.prepare(QStringLiteral("SELECT id,created_at,version_no FROM voice_versions WHERE package_id=? ORDER BY version_no DESC,id LIMIT ? OFFSET ?"));
    query.addBindValue(packageId); query.addBindValue(std::clamp(limit, 1, 200)); query.addBindValue(std::max(0, offset));
    if (!query.exec()) { fail(error, query.lastError().text()); return result; }
    while (query.next()) result.append(QJsonObject{{QStringLiteral("id"), query.value(0).toString()},
        {QStringLiteral("createdAt"), query.value(1).toLongLong()}, {QStringLiteral("versionNo"), query.value(2).toLongLong()}});
    return result;
}

std::optional<QJsonObject> VoicePackageStore::version(const QString &id, QString *error) const
{
    if (!QFileInfo::exists(path_)) return {};
    Connection connection(path_); if (!connection.open(error)) return {};
    return readVersion(connection.db, path_, id, error);
}

std::optional<QJsonObject> VoicePackageStore::packageSnapshot(const QString &id, QString *error) const
{
    if (!QFileInfo::exists(path_)) return {};
    Connection connection(path_); if (!connection.open(error)) return {};
    QSqlQuery query(connection.db);
    query.prepare(QStringLiteral("SELECT name,description,cover_asset_id,archived,created_at,updated_at,(SELECT version_id FROM package_defaults WHERE package_id=voice_packages.id) FROM voice_packages WHERE id=?"));
    query.addBindValue(id);
    if (!query.exec()) { fail(error, query.lastError().text()); return {}; }
    if (!query.next()) return {};
    QJsonArray versions;
    QSqlQuery list(connection.db); list.prepare(QStringLiteral("SELECT id FROM voice_versions WHERE package_id=? ORDER BY version_no")); list.addBindValue(id);
    if (!list.exec()) { fail(error, list.lastError().text()); return {}; }
    while (list.next()) {
        const auto version = readVersion(connection.db, path_, list.value(0).toString(), error);
        if (!version) return {};
        versions.append(*version);
    }
    const auto coverAssetId = query.value(2).toString();
    const auto coverAsset = coverAssetId.isEmpty() ? QJsonObject{} : readAsset(connection.db, coverAssetId);
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), query.value(0).toString()},
        {QStringLiteral("description"), query.value(1).toString()}, {QStringLiteral("coverAssetId"), coverAssetId},
        {QStringLiteral("coverAsset"), coverAsset},
        {QStringLiteral("archived"), query.value(3).toBool()}, {QStringLiteral("createdAt"), query.value(4).toLongLong()},
        {QStringLiteral("updatedAt"), query.value(5).toLongLong()}, {QStringLiteral("defaultVersionId"), query.value(6).toString()},
        {QStringLiteral("versions"), versions}};
}

bool VoicePackageStore::copyVersionToProject(const QString &id, ProjectStore &project, QString *error,
    const std::atomic<bool> *cancel) const
{
    const auto snapshot = version(id, error);
    if (!snapshot) return fail(error, QStringLiteral("声音版本不存在或无法读取。"));
    auto metadata = snapshot->value(QStringLiteral("metadata")).toObject();
    const auto bindings = snapshot->value(QStringLiteral("bindings")).toArray();
    QString bindingId;
    for (const auto &value : bindings) {
        const auto binding = value.toObject();
        if (binding.value(QStringLiteral("engine")).toString() == QLatin1String("qwen-local")) {
            bindingId = binding.value(QStringLiteral("id")).toString(); break;
        }
    }
    const auto schemeId = snapshot->value(QStringLiteral("defaultSchemeId")).toString();
    if (!schemeId.isEmpty() && !bindingId.isEmpty()) {
        metadata.insert(QStringLiteral("voicePackageId"), snapshot->value(QStringLiteral("voicePackageId")).toString());
        metadata.insert(QStringLiteral("voiceVersionId"), id);
        metadata.insert(QStringLiteral("referenceSchemeId"), schemeId);
        metadata.insert(QStringLiteral("engineBindingId"), bindingId);
        QJsonArray schemes;
        for (const auto &schemeValue : snapshot->value(QStringLiteral("schemes")).toArray()) {
            auto scheme = schemeValue.toObject();
            const auto assets = scheme.value(QStringLiteral("assets")).toArray();
            for (const auto &assetValue : assets) {
                auto asset = assetValue.toObject();
                if (asset.value(QStringLiteral("kind")).toString() == QLatin1String("original")) continue;
                asset.insert(QStringLiteral("path"), resolveAssetPath(asset.value(QStringLiteral("path")).toString()));
                scheme.insert(QStringLiteral("asset"), asset);
                break;
            }
            scheme.remove(QStringLiteral("assets"));
            if (scheme.contains(QStringLiteral("asset"))) schemes.append(scheme);
        }
        metadata.insert(QStringLiteral("voicePackage"), QJsonObject{{QStringLiteral("schemes"), schemes}, {QStringLiteral("bindings"), bindings}});
    }
    return project.importVoiceVersion(snapshot->value(QStringLiteral("voiceId")).toString(), id,
        snapshot->value(QStringLiteral("referencePath")).toString(), QByteArray::fromHex(snapshot->value(QStringLiteral("referenceSha256")).toString().toLatin1()),
        metadata, error, cancel);
}

QString VoicePackageStore::resolveAssetPath(const QString &storedPath) const
{
    return QFileInfo(storedPath).isAbsolute() ? storedPath : QDir(path_ + QStringLiteral(".assets")).absoluteFilePath(storedPath);
}

QString VoicePackageStore::assetsDirectory() const
{
    return path_ + QStringLiteral(".assets");
}

} // namespace subcue
