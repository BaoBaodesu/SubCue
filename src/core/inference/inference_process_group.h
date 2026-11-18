#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QProcess>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace subcue {

class InferenceProcessGroup final {
public:
    bool prepare(QProcess &process);
    void terminate();
    ~InferenceProcessGroup();

private:
#ifdef Q_OS_WIN
    HANDLE job_ = nullptr;
    STARTUPINFOEXW startup_{};
    QByteArray attributes_;
    bool initialized_ = false;
#endif
};

} // namespace subcue
