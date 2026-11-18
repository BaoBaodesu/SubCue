#include "tts/model_registry.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QUuid>

namespace subcue {

TtsModelDescriptor TtsModelRegistry::qwenBase(const QJsonObject &settings)
{
    const auto configuration = settings.value(QStringLiteral("ttsEngines")).toObject()
        .value(QStringLiteral("qwen")).toObject();
    const auto configured = configuration.value(QStringLiteral("directory")).toString().trimmed();
    const auto directory = configured.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(configured).absoluteFilePath());
    const auto canonical = QFileInfo(directory).canonicalFilePath();
    const auto identity = canonical.isEmpty() ? directory : canonical;
    return {QUuid::createUuidV5(QUuid(), QStringLiteral("SubCue/Qwen3-TTS/Base/") + identity)
            .toString(QUuid::WithoutBraces),
        QStringLiteral("qwen-local"), QStringLiteral("Qwen3-TTS-12Hz-0.6B-Base"),
        configuration.value(QStringLiteral("python")).toString().trimmed(), directory};
}

} // namespace subcue
