#include "tts/voice_package_archive.h"
#include "tts/audio_quality.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

using namespace subcue;

namespace {

QString media()
{
    return QDir(QString::fromUtf8(SUBCUE_TEST_MEDIA_DIR)).filePath(QStringLiteral("audio.wav"));
}

QJsonObject referenceVersion()
{
    const auto quality = AudioQuality::inspect(media());
    return {{QStringLiteral("metadata"), QJsonObject{{QStringLiteral("qualityState"), QStringLiteral("approved")},
        {QStringLiteral("quality"), quality->toJson()}, {QStringLiteral("referenceText"), QStringLiteral("测试参考文本")}}},
        {QStringLiteral("schemes"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("默认参考")},
            {QStringLiteral("transcript"), QStringLiteral("测试参考文本")}, {QStringLiteral("language"), QStringLiteral("Chinese")},
            {QStringLiteral("quality"), quality->toJson()}, {QStringLiteral("assets"), QJsonArray{QJsonObject{
                {QStringLiteral("sourcePath"), media()}, {QStringLiteral("kind"), QStringLiteral("reference")}}}}}}},
        {QStringLiteral("bindings"), QJsonArray{QJsonObject{{QStringLiteral("engine"), QStringLiteral("qwen-local")},
            {QStringLiteral("modelId"), QStringLiteral("qwen-base")}, {QStringLiteral("modelVersion"), QStringLiteral("test-model")}}}}};
}

class VoicePackageArchiveTests final : public QObject {
    Q_OBJECT
private slots:
    void exportImportIsIdempotentAndConflictSafe()
    {
        QTemporaryDir directory;
        const auto firstPath = directory.filePath(QStringLiteral("first.sqlite"));
        VoicePackageStore first(firstPath); QString error; QVERIFY(first.initialize(&error));
        const auto id = first.createPackage({{QStringLiteral("name"), QStringLiteral("便携声音")}},
            {referenceVersion(), referenceVersion()}, &error);
        QVERIFY2(id, qPrintable(error));
        const auto archive = directory.filePath(QStringLiteral("voice.scvoice"));
        QVERIFY2(VoicePackageArchive::exportPackage(first, *id, archive, &error), qPrintable(error));
        QVERIFY(QFileInfo::exists(archive));
        const auto secondPath = directory.filePath(QStringLiteral("second.sqlite"));
        VoicePackageStore second(secondPath); QVERIFY(second.initialize(&error));
        const auto imported = VoicePackageArchive::importPackage(second, archive, &error);
        QVERIFY2(imported, qPrintable(error)); QCOMPARE(*imported, *id);
        QCOMPARE(second.versions(*id).size(), 2);
        const auto version = second.version(second.defaultVersion(*id)); QVERIFY(version);
        QVERIFY(QFileInfo(version->value(QStringLiteral("referencePath")).toString()).isFile());
        QCOMPARE(version->value(QStringLiteral("referenceSha256")).toString(), AudioQuality::inspect(media())->sha256.toHex());
        const auto repeated = VoicePackageArchive::importPackage(second, archive, &error);
        QVERIFY2(repeated, qPrintable(error)); QCOMPARE(*repeated, *id);
        QCOMPARE(second.packages(true).size(), 1);
        QVERIFY2(second.renamePackage(*id, QStringLiteral("已改变"), {}, &error), qPrintable(error));
        const auto copy = VoicePackageArchive::importPackage(second, archive, &error);
        QVERIFY2(copy, qPrintable(error)); QVERIFY(*copy != *id);
        QCOMPARE(second.packages(true).size(), 2);
        const auto copied = second.version(second.defaultVersion(*copy)); QVERIFY(copied);
        QCOMPARE(copied->value(QStringLiteral("voicePackageId")).toString(), *copy);
        QVERIFY(QFileInfo(copied->value(QStringLiteral("referencePath")).toString()).isFile());
    }

    void invalidPackageIsRejected()
    {
        QTemporaryDir directory; const auto archive = directory.filePath(QStringLiteral("invalid.scvoice"));
        QFile file(archive); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("not a zip"); file.close();
        VoicePackageStore store(directory.filePath(QStringLiteral("voices.sqlite"))); QString error; QVERIFY(store.initialize(&error));
        QVERIFY(!VoicePackageArchive::importPackage(store, archive, &error));
        QCOMPARE(store.packages(true).size(), 0);
    }
};

} // namespace

QTEST_GUILESS_MAIN(VoicePackageArchiveTests)
#include "test_voice_package_archive.moc"
