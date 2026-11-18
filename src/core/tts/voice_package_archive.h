#pragma once

#include "tts/voice_package_store.h"

namespace subcue {

class VoicePackageArchive final {
public:
    static bool exportPackage(VoicePackageStore &store, const QString &packageId, const QString &destination,
        QString *error = nullptr, const std::atomic<bool> *cancel = nullptr);
    static std::optional<QString> importPackage(VoicePackageStore &store, const QString &source,
        QString *error = nullptr, const std::atomic<bool> *cancel = nullptr);
};

} // namespace subcue
