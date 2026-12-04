#pragma once

#include <QtCore/QLoggingCategory>

namespace subcue {
void installFileLogging(const QString &directory);
}

Q_DECLARE_LOGGING_CATEGORY(subcueLog)
Q_DECLARE_LOGGING_CATEGORY(subcueMediaLog)
Q_DECLARE_LOGGING_CATEGORY(subcuePlaybackLog)
Q_DECLARE_LOGGING_CATEGORY(subcueCacheLog)
Q_DECLARE_LOGGING_CATEGORY(subcueWaveformLog)
Q_DECLARE_LOGGING_CATEGORY(subcueTimelineLog)
Q_DECLARE_LOGGING_CATEGORY(subcueAsrLog)
Q_DECLARE_LOGGING_CATEGORY(subcueAiLog)
Q_DECLARE_LOGGING_CATEGORY(subcueAppLog)
