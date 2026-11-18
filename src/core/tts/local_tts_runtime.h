#pragma once

#include "inference/inference_manager.h"
#include "inference/inference_process_group.h"

#include <QtCore/QObject>
#include <QtCore/QThread>
#include <QtCore/QMutex>
#include <QtCore/QWaitCondition>

#include <atomic>
#include <memory>

namespace subcue {

class LocalTtsRuntime final : public QObject, public std::enable_shared_from_this<LocalTtsRuntime> {
    Q_OBJECT
public:
    explicit LocalTtsRuntime(QString cacheDirectory);
    ~LocalTtsRuntime() override;

    InferenceProcessResult run(const QString &python, const QString &worker, const QByteArray &batch,
        const std::atomic<bool> *cancel = nullptr, const std::function<void(const QByteArray &)> &event = {},
        int priority = 1, const std::function<bool()> &stopRequested = {});
    bool unload();
    void cancelAndWait();

private:
    InferenceProcessResult runInThread(const QString &python, const QString &worker, const QByteArray &batch,
        const std::atomic<bool> *cancel, const std::function<void(const QByteArray &)> &event,
        const std::function<bool()> &stopRequested);
    bool unloadInThread();
    void resetProcessInThread();

    QThread thread_;
    QString cacheDirectory_;
    QString residentId_;
    std::unique_ptr<QProcess> process_;
    std::unique_ptr<InferenceProcessGroup> group_;
    QString processKey_;
    QMutex stateMutex_;
    QWaitCondition idle_;
    bool running_ = false;
    std::atomic<bool> cancelAll_{false};
};

} // namespace subcue
