#pragma once

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <atomic>
#include <optional>

namespace subcue {

class ProjectStore;

class VoicePackageStore final {
public:
    explicit VoicePackageStore(QString path);

    bool initialize(QString *error = nullptr);
    std::optional<QString> createPackage(QJsonObject package, const QJsonArray &versions,
        QString *error = nullptr, const std::atomic<bool> *cancel = nullptr);
    std::optional<QString> addVersion(const QString &packageId, const QJsonObject &version,
        QString *error = nullptr, const std::atomic<bool> *cancel = nullptr);
    bool renamePackage(const QString &id, const QString &name, const QString &description, QString *error = nullptr);
    bool setPackageArchived(const QString &id, bool archived, QString *error = nullptr);
    bool setDefaultVersion(const QString &packageId, const QString &versionId, QString *error = nullptr);
    QString defaultVersion(const QString &packageId, QString *error = nullptr) const;
    QJsonArray packages(bool includeArchived = false, int offset = 0, int limit = 50, QString *error = nullptr) const;
    QJsonArray versions(const QString &packageId, int offset = 0, int limit = 50, QString *error = nullptr) const;
    std::optional<QJsonObject> version(const QString &id, QString *error = nullptr) const;
    std::optional<QJsonObject> packageSnapshot(const QString &id, QString *error = nullptr) const;
    bool copyVersionToProject(const QString &id, ProjectStore &project, QString *error = nullptr,
        const std::atomic<bool> *cancel = nullptr) const;
    QString resolveAssetPath(const QString &storedPath) const;
    QString assetsDirectory() const;

private:
    QString path_;
};

} // namespace subcue
