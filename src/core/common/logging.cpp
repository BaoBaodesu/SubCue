#include "common/logging.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QLockFile>
#include <QtCore/QMutex>

#include <cstdio>

Q_LOGGING_CATEGORY(subcueLog, "subcue")
Q_LOGGING_CATEGORY(subcueMediaLog, "subcue.media")
Q_LOGGING_CATEGORY(subcuePlaybackLog, "subcue.playback")
Q_LOGGING_CATEGORY(subcueCacheLog, "subcue.cache")
Q_LOGGING_CATEGORY(subcueWaveformLog, "subcue.waveform")
Q_LOGGING_CATEGORY(subcueTimelineLog, "subcue.timeline")
Q_LOGGING_CATEGORY(subcueAsrLog, "subcue.asr")
Q_LOGGING_CATEGORY(subcueAiLog, "subcue.ai")
Q_LOGGING_CATEGORY(subcueAppLog, "subcue.app")

namespace subcue {
namespace {
QString logDirectory;
QtMessageHandler previousHandler = nullptr;
QMutex logMutex;

void fileMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const QByteArrayView category(context.category ? context.category : "");
    // 云端错误可能包含上游返回的文字，文件日志只收录本机诊断。
    if (type != QtDebugMsg && (category == "subcue" || category == "subcue.playback"
        || category == "subcue.app" || category == "subcue.asr")) {
        const auto line = QStringLiteral("%1 [%2] %3\n")
            .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs),
                QString::fromUtf8(category), message).toUtf8();
        const QMutexLocker locker(&logMutex);
        QDir directory(logDirectory);
        if (directory.exists() || QDir().mkpath(logDirectory)) {
            QLockFile lock(directory.filePath(QStringLiteral("app.log.lock")));
            if (lock.tryLock(20)) {
                const auto path = directory.filePath(QStringLiteral("app.log"));
                QFile log(path);
                if (log.size() + line.size() > 5 * 1024 * 1024) {
                    QFile::remove(path + QStringLiteral(".2"));
                    QFile::rename(path + QStringLiteral(".1"), path + QStringLiteral(".2"));
                    QFile::rename(path, path + QStringLiteral(".1"));
                }
                if (log.open(QIODevice::WriteOnly | QIODevice::Append)) log.write(line);
            }
        }
    }
    if (previousHandler) previousHandler(type, context, message);
    else {
        const auto formatted = qFormatLogMessage(type, context, message).toLocal8Bit();
        std::fprintf(stderr, "%s\n", formatted.constData());
    }
}
}

void installFileLogging(const QString &directory)
{
    logDirectory = directory;
    previousHandler = qInstallMessageHandler(fileMessageHandler);
}
}
