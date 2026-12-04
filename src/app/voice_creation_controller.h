#pragma once

#include "tts/local_tts_provider.h"
#include "tts/voice_package_store.h"

#include <QtCore/QFuture>
#include <QtCore/QObject>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>

#include <atomic>
#include <memory>

namespace subcue {

class ApplicationContext;
class ProjectSession;

class VoiceCreationController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool creating READ creating NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(bool statusIsWarning READ statusIsWarning NOTIFY changed)
    Q_PROPERTY(QVariantList samples READ samples NOTIFY changed)
    Q_PROPERTY(int promptIndex READ promptIndex NOTIFY changed)
    Q_PROPERTY(bool canAudition READ canAudition NOTIFY changed)
    Q_PROPERTY(bool verified READ verified NOTIFY changed)
    Q_PROPERTY(QString previewPath READ previewPath NOTIFY changed)
    Q_PROPERTY(QString previewSha256 READ previewSha256 NOTIFY changed)
    Q_PROPERTY(QVariantMap previewDiagnostics READ previewDiagnostics NOTIFY changed)
    Q_PROPERTY(QString savedPackageId READ savedPackageId NOTIFY changed)
public:
    VoiceCreationController(ApplicationContext *context, ProjectSession *session, QString path = {}, QObject *parent = nullptr);
    ~VoiceCreationController() override;

    bool creating() const { return creating_; }
    bool busy() const { return busy_; }
    QString statusText() const { return status_; }
    bool statusIsWarning() const { return warning_; }
    QVariantList samples() const { return samples_; }
    int promptIndex() const { return promptIndex_; }
    bool canAudition() const;
    bool verified() const { return !previewPath_.isEmpty() && previewForCreation_; }
    QString previewPath() const { return previewPath_; }
    QString previewSha256() const { return previewSha256_; }
    QVariantMap previewDiagnostics() const { return previewDiagnostics_.toVariantMap(); }
    QString savedPackageId() const { return savedPackageId_; }

    Q_INVOKABLE void begin();
    Q_INVOKABLE void resumeDraft();
    Q_INVOKABLE void discardDraft();
    Q_INVOKABLE void setEngine(const QString &engine);
    Q_INVOKABLE void beginVersion(const QString &packageId);
    Q_INVOKABLE bool beginReferenceReview(const QString &versionId);
    Q_INVOKABLE void prepareSamples(const QList<QUrl> &files, bool split = true);
    Q_INVOKABLE void analyze();
    Q_INVOKABLE void setPrompt(int index);
    Q_INVOKABLE void editTranscript(int index, const QString &text, const QString &language = {});
    Q_INVOKABLE void confirmTranscript(int index, const QString &text, const QString &language);
    Q_INVOKABLE void generateAudition(const QString &text = {}, const QString &python = {}, const QString &directory = {},
        const QString &language = QStringLiteral("Chinese"));
    Q_INVOKABLE void generateFromVersion(const QVariantMap &version, int schemeIndex, const QString &text,
        const QString &language = QStringLiteral("Chinese"), const QString &python = {}, const QString &directory = {});
    Q_INVOKABLE void savePackage(const QString &name, bool allowUnverified = false);
    Q_INVOKABLE void cancel();
    void cancelAndWait();

signals:
    void changed();
    void finished(bool success);
    void auditionRequested(const QString &path, const QString &sha256);
    void previewResetRequested();
    void packageSaved(const QString &id);

private:
    QString draftFile() const;
    void saveDraft();
    void generate(const QVariantMap &sample, const QString &voiceVersionId, const QString &referenceAssetId,
        const QString &text, const QString &language, QJsonObject engineSettings, bool forCreation);
    ApplicationContext *context_;
    ProjectSession *session_;
    VoicePackageStore store_;
    QFuture<void> task_;
    std::shared_ptr<QTemporaryDir> sampleDirectory_;
    std::shared_ptr<QTemporaryDir> previewDirectory_;
    QVariantList samples_;
    QString status_;
    QString previewPath_;
    QString previewSha256_;
    QString previewModelVersion_;
    QJsonObject previewDiagnostics_;
    QJsonObject engineSettings_;
    QString targetPackageId_;
    QString savedPackageId_;
    QString workerPath_;
    QString engine_ = QStringLiteral("qwen");
    std::atomic<bool> cancel_{false};
    quint64 epoch_ = 0;
    bool creating_ = false;
    bool busy_ = false;
    bool warning_ = false;
    bool previewForCreation_ = false;
    int promptIndex_ = -1;
};

} // namespace subcue
