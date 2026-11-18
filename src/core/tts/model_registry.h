#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace subcue {

struct TtsModelDescriptor final {
    QString id;
    QString engine;
    QString name;
    QString python;
    QString directory;
    bool operator==(const TtsModelDescriptor &) const = default;
};

class TtsModelRegistry final {
public:
    static TtsModelDescriptor qwenBase(const QJsonObject &settings);
};

} // namespace subcue
