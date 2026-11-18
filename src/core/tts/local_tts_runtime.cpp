#include "tts/local_tts_runtime.h"

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QUuid>

namespace subcue {

LocalTtsRuntime::LocalTtsRuntime(QString cacheDirectory)
    : cacheDirectory_(std::move(cacheDirectory)), residentId_(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    moveToThread(&thread_);
    thread_.start();
}

LocalTtsRuntime::~LocalTtsRuntime()
{
    cancelAndWait();
}

InferenceProcessResult LocalTtsRuntime::run(const QString &python, const QString &worker, const QByteArray &batch,
    const std::atomic<bool> *cancel, const std::function<void(const QByteArray &)> &event, int priority,
    const std::function<bool()> &stopRequested)
{
    InferenceProcessResult result;
    if (batch.isEmpty() || cancelAll_.load()) { result.cancelled = cancelAll_.load(); return result; }
    {
        QMutexLocker locker(&stateMutex_);
        if (running_) { result.standardError = "已有 Qwen 长驻批次正在执行。"; return result; }
        running_ = true;
    }
    auto lease = InferenceManager::instance().acquire(cancel, -1, QStringLiteral("Qwen 本地配音批次"), {}, priority, residentId_);
    if (!lease) {
        result.cancelled = cancel && cancel->load();
        result.timedOut = !result.cancelled;
        QMutexLocker locker(&stateMutex_); running_ = false; idle_.wakeAll();
        return result;
    }
    const bool invoked = QMetaObject::invokeMethod(this, [&] {
        result = runInThread(python, worker, batch, cancel, event, stopRequested);
    }, Qt::BlockingQueuedConnection);
    if (!invoked && result.standardError.isEmpty()) result.standardError = "Qwen 运行线程不可用。";
    {
        QMutexLocker locker(&stateMutex_); running_ = false; idle_.wakeAll();
    }
    return result;
}

bool LocalTtsRuntime::unload()
{
    if (!thread_.isRunning()) return true;
    bool released = false;
    const bool invoked = QMetaObject::invokeMethod(this, [&] { released = unloadInThread(); }, Qt::BlockingQueuedConnection);
    return invoked && released;
}

void LocalTtsRuntime::cancelAndWait()
{
    cancelAll_ = true;
    {
        QMutexLocker locker(&stateMutex_);
        while (running_) idle_.wait(&stateMutex_);
    }
    if (thread_.isRunning()) {
        QMetaObject::invokeMethod(this, [this] { resetProcessInThread(); }, Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
    }
}

InferenceProcessResult LocalTtsRuntime::runInThread(const QString &python, const QString &worker,
    const QByteArray &batch, const std::atomic<bool> *cancel, const std::function<void(const QByteArray &)> &event,
    const std::function<bool()> &stopRequested)
{
    InferenceProcessResult result;
    const auto request = QJsonDocument::fromJson(batch).object();
    const auto modelDirectory = request.value(QStringLiteral("modelDirectory")).toString();
    if (request.value(QStringLiteral("provider")).toString() != QStringLiteral("qwen-local")
        || request.value(QStringLiteral("action")).toString() != QStringLiteral("batch")
        || modelDirectory.isEmpty() || !QFileInfo(worker).isFile()) {
        result.standardError = "Qwen 长驻请求或 Worker 配置无效。";
        return result;
    }
    const auto key = python + QLatin1Char('\n') + worker + QLatin1Char('\n') + modelDirectory;
    if (process_ && processKey_ != key) unloadInThread();
    if (process_ && process_->state() == QProcess::NotRunning) resetProcessInThread();

    const auto trim = [&result](QByteArray &bytes) {
        constexpr qsizetype limit = 64 * 1024;
        if (bytes.size() > limit) { bytes.remove(0, bytes.size() - limit); result.outputTruncated = true; }
    };
    const auto waitFor = [&](const QString &target, bool forward, int timeoutMs = -1) {
        QElapsedTimer timer; timer.start();
        while (process_ && process_->state() != QProcess::NotRunning) {
            process_->setReadChannel(QProcess::StandardError);
            result.standardError.append(process_->readAllStandardError()); trim(result.standardError);
            process_->setReadChannel(QProcess::StandardOutput);
            while (process_->canReadLine()) {
                auto line = process_->readLine().trimmed();
                if (line.isEmpty()) continue;
                if (line.size() > 1024 * 1024) { result.outputTruncated = true; continue; }
                result.standardOutput.append(line + '\n'); trim(result.standardOutput);
                const auto document = QJsonDocument::fromJson(line);
                const auto type = document.object().value(QStringLiteral("type")).toString();
                if (forward && event) event(line);
                if (type == target) return true;
                if (type == QStringLiteral("fatal")) {
                    result.standardError = document.object().value(QStringLiteral("message")).toString().toUtf8();
                    return false;
                }
            }
            if ((cancel && cancel->load()) || cancelAll_.load() || (stopRequested && stopRequested())) {
                result.cancelled = (cancel && cancel->load()) || cancelAll_.load();
                if (group_) group_->terminate();
                process_->kill(); process_->waitForFinished();
                return false;
            }
            if (timeoutMs >= 0 && timer.elapsed() >= timeoutMs) { result.timedOut = true; return false; }
            process_->waitForReadyRead(100);
        }
        if (process_) {
            result.standardError.append(process_->readAllStandardError()); trim(result.standardError);
            result.exitCode = process_->exitCode();
            if (result.standardError.isEmpty()) result.standardError = QByteArrayLiteral("Qwen Worker 在完成事件前退出。");
        }
        return false;
    };

    if (!process_) {
        if (!QDir().mkpath(cacheDirectory_)) { result.standardError = "无法创建 Qwen 运行缓存目录。"; return result; }
        process_ = std::make_unique<QProcess>();
        group_ = std::make_unique<InferenceProcessGroup>();
        auto environment = QProcessEnvironment::systemEnvironment();
        for (const auto &name : {"DASHSCOPE_API_KEY", "DEEPSEEK_API_KEY", "MOONSHOT_API_KEY", "OPENAI_API_KEY"})
            environment.remove(QString::fromLatin1(name));
        for (const auto &name : {"HF_HOME", "TORCH_HOME", "NUMBA_CACHE_DIR", "CUDA_CACHE_PATH", "TEMP", "TMP"})
            environment.insert(QString::fromLatin1(name), cacheDirectory_);
        process_->setProcessEnvironment(environment);
        if (!group_->prepare(*process_)) { result.standardError = "无法创建 Qwen 进程组。"; resetProcessInThread(); return result; }
        process_->start(python, {QStringLiteral("-B"), worker});
        QElapsedTimer starting; starting.start();
        while (!(result.started = process_->waitForStarted(100)) && process_->state() == QProcess::Starting) {
            if ((cancel && cancel->load()) || cancelAll_.load() || starting.elapsed() >= 10000) break;
        }
        if (!result.started) {
            result.standardError.append(process_->readAllStandardError()); resetProcessInThread(); return result;
        }
        const auto open = QJsonDocument(QJsonObject{{QStringLiteral("action"), QStringLiteral("open")},
            {QStringLiteral("provider"), QStringLiteral("qwen-local")}, {QStringLiteral("modelDirectory"), modelDirectory},
            {QStringLiteral("outputDirectory"), cacheDirectory_}}).toJson(QJsonDocument::Compact) + '\n';
        if (process_->write(open) != open.size() || !waitFor(QStringLiteral("open"), false)) {
            if (result.standardError.isEmpty()) result.standardError = "Qwen 模型加载失败或长驻协议无效。";
            resetProcessInThread(); return result;
        }
        processKey_ = key;
        InferenceManager::instance().registerResident(residentId_, [weak = weak_from_this()] {
            if (const auto self = weak.lock()) return self->unload();
            return true;
        });
    }

    result.started = true;
    if (process_->write(batch) != batch.size()) { result.standardError = "无法发送 Qwen 批次。"; resetProcessInThread(); return result; }
    const bool finished = waitFor(QStringLiteral("batch_finished"), true);
    if (finished) result.exitCode = 0;
    if (!finished) {
        if (result.exitCode == -1 && process_ && process_->state() == QProcess::NotRunning) result.exitCode = process_->exitCode();
        resetProcessInThread();
    }
    return result;
}

bool LocalTtsRuntime::unloadInThread()
{
    if (!process_) { InferenceManager::instance().unregisterResident(residentId_); return true; }
    const auto request = QJsonDocument(QJsonObject{{QStringLiteral("action"), QStringLiteral("unload")}})
        .toJson(QJsonDocument::Compact) + '\n';
    bool unloaded = false;
    if (process_->state() != QProcess::NotRunning && process_->write(request) == request.size()) {
        QElapsedTimer timeout; timeout.start();
        while (process_->state() != QProcess::NotRunning && !unloaded && timeout.elapsed() < 10000) {
            process_->waitForReadyRead(100);
            while (process_->canReadLine()) {
                if (QJsonDocument::fromJson(process_->readLine()).object().value(QStringLiteral("type")).toString()
                    == QStringLiteral("unloaded")) unloaded = true;
            }
        }
    }
    const bool released = unloaded;
    if (process_->state() != QProcess::NotRunning) {
        const auto shutdown = QJsonDocument(QJsonObject{{QStringLiteral("action"), QStringLiteral("shutdown")}})
            .toJson(QJsonDocument::Compact) + '\n';
        process_->write(shutdown); process_->closeWriteChannel();
        if (!process_->waitForFinished(5000)) { if (group_) group_->terminate(); process_->kill(); process_->waitForFinished(); }
    }
    resetProcessInThread();
    return released;
}

void LocalTtsRuntime::resetProcessInThread()
{
    InferenceManager::instance().unregisterResident(residentId_);
    if (process_ && process_->state() != QProcess::NotRunning) {
        if (group_) group_->terminate();
        process_->kill(); process_->waitForFinished();
    }
    group_.reset(); process_.reset(); processKey_.clear();
}

} // namespace subcue
