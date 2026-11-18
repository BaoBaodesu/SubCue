#pragma once

#include "tts/voice_package_archive.h"

#include <QtCore/QFuture>
#include <QtCore/QObject>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>

#include <atomic>
#include <functional>
#include <memory>

namespace subcue {

class ApplicationContext;

class VoicePackageController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList packages READ packages NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
public:
    explicit VoicePackageController(ApplicationContext *context, QString path = {}, QObject *parent = nullptr);
    ~VoicePackageController() override;

    QVariantList packages() const { return packages_; }
    bool busy() const { return busy_; }
    QString statusText() const { return status_; }

    Q_INVOKABLE void refresh(bool includeArchived = false);
    Q_INVOKABLE void renamePackage(const QString &id, const QString &name, const QString &description = {});
    Q_INVOKABLE void setArchived(const QString &id, bool archived);
    Q_INVOKABLE void setDefaultVersion(const QString &packageId, const QString &versionId);
    Q_INVOKABLE void exportPackage(const QString &id, const QUrl &destination);
    Q_INVOKABLE void importPackage(const QUrl &source);
    Q_INVOKABLE void cancel();
    void cancelAndWait();

signals:
    void changed();
    void finished(bool success);

private:
    void run(const std::function<bool(QString &)> &operation, const QString &successText, bool notify = true,
        std::function<void()> onCompleted = {});
    ApplicationContext *context_;
    VoicePackageStore store_;
    QFuture<void> task_;
    QVariantList packages_;
    QString status_;
    std::atomic<bool> cancel_{false};
    quint64 epoch_ = 0;
    bool busy_ = false;
    bool includeArchived_ = false;
    bool refreshQueued_ = false;
};

} // namespace subcue
