#include "tts/voice_package_archive.h"

#include "roughcut/rough_cut_project.h"
#include "tts/voice_package_types.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUuid>

#include <minizip-ng/unzip.h>
#include <minizip-ng/zip.h>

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

bool cancelled(const std::atomic<bool> *cancel)
{
    return cancel && cancel->load();
}

bool writeEntry(void *zip, const QString &name, const QByteArray &data, QString *error)
{
    zip_fileinfo info{};
    if (zipOpenNewFileInZip(zip, name.toUtf8().constData(), &info, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, 0) != ZIP_OK)
        return fail(error, QStringLiteral("无法在声音包中创建文件：%1").arg(name));
    const auto written = data.isEmpty() ? ZIP_OK : zipWriteInFileInZip(zip, data.constData(), static_cast<unsigned>(data.size()));
    if (written != ZIP_OK || zipCloseFileInZip(zip) != ZIP_OK) return fail(error, QStringLiteral("无法写入声音包文件：%1").arg(name));
    return true;
}

bool writeFile(void *zip, const QString &name, const QString &path, const std::atomic<bool> *cancel, QString *error)
{
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return fail(error, QStringLiteral("无法读取待打包文件：%1").arg(path));
    zip_fileinfo info{};
    if (zipOpenNewFileInZip(zip, name.toUtf8().constData(), &info, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, 0) != ZIP_OK)
        return fail(error, QStringLiteral("无法在声音包中创建文件：%1").arg(name));
    while (!input.atEnd()) {
        if (cancelled(cancel)) { zipCloseFileInZip(zip); return fail(error, QStringLiteral("声音包导出已取消。")); }
        const auto block = input.read(1024 * 1024);
        if (block.isEmpty() && input.error() != QFile::NoError) { zipCloseFileInZip(zip); return fail(error, input.errorString()); }
        if (zipWriteInFileInZip(zip, block.constData(), static_cast<unsigned>(block.size())) != ZIP_OK) {
            zipCloseFileInZip(zip); return fail(error, QStringLiteral("声音包写入失败：%1").arg(name));
        }
    }
    return zipCloseFileInZip(zip) == ZIP_OK || fail(error, QStringLiteral("声音包文件关闭失败：%1").arg(name));
}

QJsonObject readAssetFile(void *archive, QString *error)
{
    QByteArray data;
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (true) {
        const auto read = unzReadCurrentFile(archive, buffer.data(), buffer.size());
        if (read < 0) { fail(error, QStringLiteral("无法读取声音包 manifest。")); return {}; }
        if (read == 0) break;
        data.append(buffer.constData(), read);
        if (data.size() > 4 * 1024 * 1024) { fail(error, QStringLiteral("声音包 manifest 超过 4 MiB。")); return {}; }
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        fail(error, QStringLiteral("声音包 manifest 不是有效 JSON 对象。")); return {};
    }
    return document.object();
}

QString archivePath(const QString &name)
{
    auto path = QDir::cleanPath(QString::fromUtf8(name.toUtf8().replace('\\', '/')));
    if (path.startsWith(QLatin1Char('/')) || path.startsWith(QStringLiteral("../")) || path.contains(QStringLiteral("/../"))
        || path.contains(QLatin1Char(':')) || path.isEmpty() || path == QStringLiteral("..")) return {};
    return path;
}

QJsonObject normalized(const QJsonValue &value)
{
    auto object = value.toObject();
    object.remove(QStringLiteral("createdAt")); object.remove(QStringLiteral("updatedAt")); object.remove(QStringLiteral("versionNo"));
    object.remove(QStringLiteral("referencePath")); object.remove(QStringLiteral("sourcePath"));
    object.remove(QStringLiteral("path"));
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.value().isObject()) it.value() = normalized(it.value());
        else if (it.value().isArray()) {
            auto array = it.value().toArray();
            for (int index = 0; index < array.size(); ++index) {
                if (array[index].isObject()) array[index] = normalized(array[index]);
            }
            it.value() = array;
        }
    }
    return object;
}

QByteArray conflictKey(const QJsonObject &snapshot)
{
    return QJsonDocument(normalized(snapshot)).toJson(QJsonDocument::Compact);
}

QString mappedId(QHash<QString, QString> &ids, const QString &id)
{
    if (id.isEmpty()) return {};
    if (!ids.contains(id)) ids.insert(id, uuid());
    return ids.value(id);
}

QJsonObject remapPackage(QJsonObject package, QJsonArray versions)
{
    QHash<QString, QString> versionIds, schemeIds, assetIds, bindingIds, presetIds;
    const auto packageId = uuid();
    package.insert(QStringLiteral("id"), packageId);
    if (package.contains(QStringLiteral("coverAsset")) && !package.value(QStringLiteral("coverAsset")).toObject().isEmpty()) {
        auto cover = package.value(QStringLiteral("coverAsset")).toObject();
        cover.insert(QStringLiteral("id"), mappedId(assetIds, cover.value(QStringLiteral("id")).toString()));
        cover.insert(QStringLiteral("sourceAssetId"), mappedId(assetIds, cover.value(QStringLiteral("sourceAssetId")).toString()));
        package.insert(QStringLiteral("coverAsset"), cover);
        package.insert(QStringLiteral("coverAssetId"), cover.value(QStringLiteral("id")));
    }
    if (package.contains(QStringLiteral("defaultVersionId")))
        package.insert(QStringLiteral("defaultVersionId"), mappedId(versionIds, package.value(QStringLiteral("defaultVersionId")).toString()));
    for (int index = 0; index < versions.size(); ++index) {
        auto version = versions[index].toObject();
        version.insert(QStringLiteral("id"), mappedId(versionIds, version.value(QStringLiteral("id")).toString()));
        version.insert(QStringLiteral("voiceId"), packageId); version.insert(QStringLiteral("voicePackageId"), packageId);
        version.insert(QStringLiteral("defaultSchemeId"), mappedId(schemeIds, version.value(QStringLiteral("defaultSchemeId")).toString()));
        version.insert(QStringLiteral("referenceSchemeId"), mappedId(schemeIds, version.value(QStringLiteral("referenceSchemeId")).toString()));
        version.insert(QStringLiteral("referenceAssetId"), mappedId(assetIds, version.value(QStringLiteral("referenceAssetId")).toString()));
        auto schemes = version.value(QStringLiteral("schemes")).toArray();
        for (int schemeIndex = 0; schemeIndex < schemes.size(); ++schemeIndex) {
            auto scheme = schemes[schemeIndex].toObject();
            scheme.insert(QStringLiteral("id"), mappedId(schemeIds, scheme.value(QStringLiteral("id")).toString()));
            auto assets = scheme.value(QStringLiteral("assets")).toArray();
            for (int assetIndex = 0; assetIndex < assets.size(); ++assetIndex) {
                auto asset = assets[assetIndex].toObject();
                asset.insert(QStringLiteral("id"), mappedId(assetIds, asset.value(QStringLiteral("id")).toString()));
                asset.insert(QStringLiteral("sourceAssetId"), mappedId(assetIds, asset.value(QStringLiteral("sourceAssetId")).toString()));
                assets[assetIndex] = asset;
            }
            scheme.insert(QStringLiteral("assets"), assets); schemes[schemeIndex] = scheme;
        }
        version.insert(QStringLiteral("schemes"), schemes);
        auto bindings = version.value(QStringLiteral("bindings")).toArray();
        for (int bindingIndex = 0; bindingIndex < bindings.size(); ++bindingIndex) {
            auto binding = bindings[bindingIndex].toObject();
            binding.insert(QStringLiteral("id"), mappedId(bindingIds, binding.value(QStringLiteral("id")).toString()));
            bindings[bindingIndex] = binding;
        }
        version.insert(QStringLiteral("bindings"), bindings);
        auto presets = version.value(QStringLiteral("presets")).toArray();
        for (int presetIndex = 0; presetIndex < presets.size(); ++presetIndex) {
            auto preset = presets[presetIndex].toObject();
            preset.insert(QStringLiteral("id"), mappedId(presetIds, preset.value(QStringLiteral("id")).toString()));
            presets[presetIndex] = preset;
        }
        version.insert(QStringLiteral("presets"), presets); versions[index] = version;
    }
    package.insert(QStringLiteral("versions"), versions);
    return package;
}

} // namespace

bool VoicePackageArchive::exportPackage(VoicePackageStore &store, const QString &packageId, const QString &destination,
    QString *error, const std::atomic<bool> *cancel)
{
    const auto snapshot = store.packageSnapshot(packageId, error);
    if (!snapshot) { fail(error, QStringLiteral("声音包不存在或无法读取。")); return false; }
    if (cancelled(cancel)) return fail(error, QStringLiteral("声音包导出已取消。"));
    if (QFileInfo::exists(destination)) return fail(error, QStringLiteral("目标声音包已存在，未覆盖。"));
    if (!QDir().mkpath(QFileInfo(destination).absolutePath())) return fail(error, QStringLiteral("无法创建声音包输出目录。"));
    auto package = *snapshot;
    auto versions = package.take(QStringLiteral("versions")).toArray();
    QHash<QString, QJsonObject> assets;
    const auto collect = [&](const QJsonObject &asset) {
        const auto id = asset.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || assets.contains(id)) return;
        const auto relative = QStringLiteral("references/") + id + QStringLiteral(".asset");
        const auto fullPath = store.resolveAssetPath(asset.value(QStringLiteral("path")).toString());
        const auto expected = asset.value(QStringLiteral("sha256")).toString().toLatin1();
        const auto actual = RoughCutProjectSerializer::mediaSha256(fullPath, error, cancel);
        if (actual.isEmpty() || actual.toHex() != expected) { fail(error, QStringLiteral("声音包资产缺失或哈希变化：%1").arg(fullPath)); return; }
        QJsonObject collected{{QStringLiteral("archivePath"), relative}, {QStringLiteral("sourcePath"), fullPath},
            {QStringLiteral("sha256"), QString::fromLatin1(expected)}, {QStringLiteral("size"), QFileInfo(fullPath).size()}};
        assets.insert(id, collected);
    };
    for (int versionIndex = 0; versionIndex < versions.size(); ++versionIndex) {
        auto version = versions[versionIndex].toObject();
        version.remove(QStringLiteral("referencePath"));
        auto schemes = version.value(QStringLiteral("schemes")).toArray();
        for (int schemeIndex = 0; schemeIndex < schemes.size(); ++schemeIndex) {
            auto scheme = schemes[schemeIndex].toObject();
            auto schemeAssets = scheme.value(QStringLiteral("assets")).toArray();
            for (int assetIndex = 0; assetIndex < schemeAssets.size(); ++assetIndex) {
                auto asset = schemeAssets[assetIndex].toObject();
                collect(asset);
                const auto id = asset.value(QStringLiteral("id")).toString();
                if (!id.isEmpty() && !assets.contains(id)) return false;
                asset.insert(QStringLiteral("path"), QStringLiteral("references/") + id + QStringLiteral(".asset"));
                schemeAssets[assetIndex] = asset;
            }
            scheme.insert(QStringLiteral("assets"), schemeAssets); schemes[schemeIndex] = scheme;
        }
        version.insert(QStringLiteral("schemes"), schemes); versions[versionIndex] = version;
    }
    if (package.contains(QStringLiteral("coverAsset")) && !package.value(QStringLiteral("coverAsset")).toObject().isEmpty()) {
        const auto cover = package.value(QStringLiteral("coverAsset")).toObject();
        collect(cover);
        if (!cover.value(QStringLiteral("id")).toString().isEmpty()
            && !assets.contains(cover.value(QStringLiteral("id")).toString())) return false;
        auto updated = cover;
        updated.insert(QStringLiteral("path"), QStringLiteral("references/") + cover.value(QStringLiteral("id")).toString() + QStringLiteral(".asset"));
        package.insert(QStringLiteral("coverAsset"), updated);
    }
    QJsonArray files;
    for (const auto &asset : assets) files.append(QJsonObject{{QStringLiteral("path"), asset.value(QStringLiteral("archivePath"))},
        {QStringLiteral("sha256"), asset.value(QStringLiteral("sha256"))}, {QStringLiteral("size"), asset.value(QStringLiteral("size"))}});
    const auto manifest = QJsonDocument(QJsonObject{{QStringLiteral("format"), QStringLiteral("scvoice")},
        {QStringLiteral("formatVersion"), kScvoiceFormatVersion}, {QStringLiteral("package"), package},
        {QStringLiteral("versions"), versions}, {QStringLiteral("files"), files}}).toJson(QJsonDocument::Compact);
    if (manifest.size() > 4 * 1024 * 1024) return fail(error, QStringLiteral("声音包 manifest 超过 4 MiB。"));
    const auto temporary = destination + QStringLiteral(".part-") + uuid();
    void *zip = zipOpen(temporary.toUtf8().constData(), APPEND_STATUS_CREATE);
    if (!zip) return fail(error, QStringLiteral("无法创建声音包：%1").arg(temporary));
    bool ok = writeEntry(zip, QStringLiteral("manifest.json"), manifest, error);
    for (const auto &asset : assets) {
        if (!ok || cancelled(cancel)) { ok = false; break; }
        ok = writeFile(zip, asset.value(QStringLiteral("archivePath")).toString(), asset.value(QStringLiteral("sourcePath")).toString(), cancel, error);
        if (!ok) break;
    }
    if (zipClose(zip, nullptr) != ZIP_OK) { fail(error, QStringLiteral("无法关闭声音包。")); ok = false; }
    if (cancelled(cancel)) { fail(error, QStringLiteral("声音包导出已取消。")); ok = false; }
    if (!ok || !QFile::rename(temporary, destination)) { QFile::remove(temporary); return fail(error, QStringLiteral("声音包发布失败。")); }
    return true;
}

namespace {

bool extractCurrentFile(void *archive, const QString &path, const std::atomic<bool> *cancel, QString *error)
{
    if (unzOpenCurrentFile(archive) != UNZ_OK) return fail(error, QStringLiteral("无法打开声音包内文件。"));
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) { unzCloseCurrentFile(archive); return fail(error, QStringLiteral("无法创建导入临时目录。")); }
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)) { unzCloseCurrentFile(archive); return fail(error, QStringLiteral("导入临时文件已存在或不可写。")); }
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (true) {
        if (cancelled(cancel)) { output.cancelWriting(); unzCloseCurrentFile(archive); return fail(error, QStringLiteral("声音包导入已取消。")); }
        const auto read = unzReadCurrentFile(archive, buffer.data(), buffer.size());
        if (read < 0) { output.cancelWriting(); unzCloseCurrentFile(archive); return fail(error, QStringLiteral("读取声音包资源失败。")); }
        if (read == 0) break;
        if (output.write(buffer.constData(), read) != read) { output.cancelWriting(); unzCloseCurrentFile(archive); return fail(error, QStringLiteral("导入资源写入失败。")); }
    }
    if (!output.commit()) { unzCloseCurrentFile(archive); return fail(error, QStringLiteral("导入资源发布失败。")); }
    return unzCloseCurrentFile(archive) == UNZ_OK || fail(error, QStringLiteral("声音包资源关闭失败。"));
}

} // namespace

std::optional<QString> VoicePackageArchive::importPackage(VoicePackageStore &store, const QString &source,
    QString *error, const std::atomic<bool> *cancel)
{
    void *archive = unzOpen(source.toUtf8().constData());
    if (!archive) { fail(error, QStringLiteral("无法打开 .scvoice 文件。")); return {}; }
    unz_global_info64 global{};
    if (unzGetGlobalInfo64(archive, &global) != UNZ_OK || global.number_entry > 4096) {
        unzClose(archive); fail(error, QStringLiteral("声音包目录无效或文件过多。")); return {};
    }
    QTemporaryDir staging;
    if (!staging.isValid()) { unzClose(archive); fail(error, QStringLiteral("无法创建导入临时目录。")); return {}; }
    QJsonObject manifest;
    QHash<QString, QString> extracted;
    qint64 totalBytes = 0;
    bool ok = true;
    if (global.number_entry > 0 && unzGoToFirstFile(archive) != UNZ_OK) {
        fail(error, QStringLiteral("无法定位声音包文件。")); return {};
    }
    for (quint64 index = 0; index < global.number_entry && ok; ++index) {
        if (cancelled(cancel)) { fail(error, QStringLiteral("声音包导入已取消。")); ok = false; break; }
        unz_file_info64 info{};
        char name[4097] = {};
        if (unzGetCurrentFileInfo64(archive, &info, name, sizeof(name) - 1, nullptr, 0, nullptr, 0) != UNZ_OK) {
            fail(error, QStringLiteral("无法读取声音包目录项。")); ok = false; break;
        }
        const auto relative = archivePath(QString::fromUtf8(name));
        if (relative.isEmpty() || info.uncompressed_size > 4ull * 1024 * 1024 * 1024) {
            fail(error, QStringLiteral("声音包包含不安全路径或超大文件。")); ok = false; break;
        }
        totalBytes += static_cast<qint64>(info.uncompressed_size);
        if (totalBytes > 8ll * 1024 * 1024 * 1024) { fail(error, QStringLiteral("声音包解压后超过 8 GiB。")); ok = false; break; }
        if (relative == QStringLiteral("manifest.json")) {
            if (unzOpenCurrentFile(archive) != UNZ_OK) { fail(error, QStringLiteral("无法打开 manifest。")); ok = false; break; }
            manifest = readAssetFile(archive, error);
            unzCloseCurrentFile(archive);
            if (manifest.isEmpty()) ok = false;
        } else if (relative.startsWith(QStringLiteral("references/")) || relative.startsWith(QStringLiteral("engine_data/"))
            || relative.startsWith(QStringLiteral("presets/"))) {
            const auto fullPath = staging.filePath(relative);
            if (!extractCurrentFile(archive, fullPath, cancel, error)) { ok = false; break; }
            extracted.insert(relative, fullPath);
        }
        if (index + 1 < global.number_entry && unzGoToNextFile(archive) != UNZ_OK) {
            fail(error, QStringLiteral("无法遍历声音包目录。")); ok = false; break;
        }
    }
    unzClose(archive);
    if (!ok || cancelled(cancel)) { fail(error, QStringLiteral("声音包导入失败或已取消。")); return {}; }
    if (manifest.value(QStringLiteral("format")).toString() != QStringLiteral("scvoice")
        || manifest.value(QStringLiteral("formatVersion")).toInt() != kScvoiceFormatVersion
        || !manifest.value(QStringLiteral("package")).isObject() || !manifest.value(QStringLiteral("versions")).isArray()
        || !manifest.value(QStringLiteral("files")).isArray()) {
        fail(error, QStringLiteral("声音包格式或版本不受支持。")); return {};
    }
    const auto files = manifest.value(QStringLiteral("files")).toArray();
    for (const auto &value : files) {
        const auto file = value.toObject(); const auto relative = archivePath(file.value(QStringLiteral("path")).toString());
        if (relative.isEmpty() || !extracted.contains(relative)) { fail(error, QStringLiteral("声音包缺少资源文件。")); return {}; }
        const auto actual = RoughCutProjectSerializer::mediaSha256(extracted.value(relative), error, cancel);
        if (actual.isEmpty() || actual.toHex() != file.value(QStringLiteral("sha256")).toString().toLatin1()
            || QFileInfo(extracted.value(relative)).size() != file.value(QStringLiteral("size")).toInteger()) {
            fail(error, QStringLiteral("声音包资源哈希或大小不匹配：%1").arg(relative)); return {};
        }
    }
    auto package = manifest.value(QStringLiteral("package")).toObject();
    auto versions = manifest.value(QStringLiteral("versions")).toArray();
    const auto id = package.value(QStringLiteral("id")).toString();
    if (QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id) { fail(error, QStringLiteral("声音包 UUID 无效。")); return {}; }
    for (int versionIndex = 0; versionIndex < versions.size(); ++versionIndex) {
        auto version = versions[versionIndex].toObject();
        auto schemes = version.value(QStringLiteral("schemes")).toArray();
        for (int schemeIndex = 0; schemeIndex < schemes.size(); ++schemeIndex) {
            auto scheme = schemes[schemeIndex].toObject();
            auto assets = scheme.value(QStringLiteral("assets")).toArray();
            for (int assetIndex = 0; assetIndex < assets.size(); ++assetIndex) {
                auto asset = assets[assetIndex].toObject();
                const auto relative = archivePath(asset.value(QStringLiteral("path")).toString());
                if (relative.isEmpty() || !extracted.contains(relative)) { fail(error, QStringLiteral("参考方案引用的文件缺失。")); return {}; }
                asset.insert(QStringLiteral("sourcePath"), extracted.value(relative)); assets[assetIndex] = asset;
            }
            scheme.insert(QStringLiteral("assets"), assets); schemes[schemeIndex] = scheme;
        }
        version.insert(QStringLiteral("schemes"), schemes); versions[versionIndex] = version;
    }
    if (package.contains(QStringLiteral("coverAsset")) && !package.value(QStringLiteral("coverAsset")).toObject().isEmpty()) {
        auto cover = package.value(QStringLiteral("coverAsset")).toObject();
        const auto relative = archivePath(cover.value(QStringLiteral("path")).toString());
        if (relative.isEmpty() || !extracted.contains(relative)) { fail(error, QStringLiteral("封面文件缺失。")); return {}; }
        cover.insert(QStringLiteral("sourcePath"), extracted.value(relative)); package.insert(QStringLiteral("coverAsset"), cover);
    }
    const auto existing = store.packageSnapshot(id, error);
    const auto incoming = QJsonObject{{QStringLiteral("package"), package}, {QStringLiteral("versions"), versions}};
    if (existing) {
        auto currentPackage = *existing;
        const auto currentVersions = currentPackage.take(QStringLiteral("versions")).toArray();
        QJsonObject current;
        current.insert(QStringLiteral("package"), currentPackage);
        current.insert(QStringLiteral("versions"), currentVersions);
        if (conflictKey(current) == conflictKey(incoming)) return id;
        auto copy = remapPackage(package, versions);
        const auto remappedVersions = copy.take(QStringLiteral("versions")).toArray();
        return store.createPackage(copy, remappedVersions, error, cancel);
    }
    return store.createPackage(package, versions, error, cancel);
}

} // namespace subcue
