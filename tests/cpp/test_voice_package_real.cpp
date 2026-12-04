#include "app_controller.h"
#include "application_context.h"
#include "project_session.h"
#include "rough_cut_controller.h"
#include "voice_creation_controller.h"
#include "voice_studio_controller.h"
#include "voice_audio_controller.h"
#include "audio_preview_controller.h"
#include "tts_task_controller.h"
#include "tts/voice_package_archive.h"
#include "tts/voice_document.h"
#include "tts/audio_quality.h"

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QDataStream>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>
#include <QtTest/QSignalSpy>

using namespace subcue;

namespace {

bool pcm24Mono48k(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto header = file.read(44);
    if (header.size() != 44 || !header.startsWith("RIFF") || header.mid(8, 4) != "WAVE" || header.mid(12, 4) != "fmt ") return false;
    QDataStream stream(header); stream.setByteOrder(QDataStream::LittleEndian); stream.skipRawData(20);
    quint16 format = 0, channels = 0, alignment = 0, bits = 0; quint32 rate = 0;
    stream >> format >> channels >> rate;
    stream.skipRawData(4); stream >> alignment >> bits;
    return format == 1 && channels == 1 && rate == 48000 && alignment == 3 && bits == 24;
}

}

class VoicePackageRealTests final : public QObject {
    Q_OBJECT
private slots:
    void quickVoiceEndToEndWhenRequested()
    {
        const auto requested = qEnvironmentVariable("SUBCUE_QUICK_VOICE_REAL_OUTPUT");
        if (requested.isEmpty()) QSKIP("真实快配验收须设置独立输出目录。");
        const QDir output(QDir(requested).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces)));
        QVERIFY(QDir().mkpath(output.path()));
        const auto python = QStringLiteral("E:/AIModels/TTS/.venv/Scripts/python.exe");
        const auto model = QStringLiteral("E:/AIModels/TTS/models/Qwen3-TTS/Qwen3-TTS-12Hz-0.6B-Base");
        const auto reference = QDir(QString::fromUtf8(SUBCUE_SOURCE_DIR)).filePath(QStringLiteral("out/validation/voice-p3-20261013/speaker-2-B.wav"));
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")), AudioDeviceKind::Virtual);
        context.settings.insert(QStringLiteral("asrProvider"), QStringLiteral("dashscope"));
        AppController editor(&context);
        RoughCutController roughCut(&context);
        ProjectSession project(&context, &editor, &roughCut);
        VoiceStudioController manuscript(&context, &project);
        project.newProject();
        ProjectSession draft(&context, nullptr, nullptr);
        VoiceStudioController quick(&context, &draft);
        TtsTaskController tasks(&context, &draft);
        quick.setTasks(&tasks);
        quick.setAutoAdopt(true);
        QVERIFY(draft.openVoiceDraft());
        VoiceCreationController creation(&context, &project, directory.filePath(QStringLiteral("voices.sqlite")));
        creation.begin();
        creation.prepareSamples({QUrl::fromLocalFile(reference)}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000);
        creation.analyze();
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000);
        QVERIFY(creation.promptIndex() >= 0);
        creation.confirmTranscript(creation.promptIndex(), QStringLiteral("感觉耗电耗得更快了"), QStringLiteral("Chinese"));
        creation.generateAudition(QStringLiteral("试听这个音色。"), python, model, QStringLiteral("Chinese"));
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 180000);
        QVERIFY2(creation.verified(), qPrintable(creation.statusText()));
        creation.savePackage(QStringLiteral("本地快配音色"));
        QTRY_VERIFY(!creation.busy());
        VoicePackageStore library(directory.filePath(QStringLiteral("voices.sqlite")));
        const auto package = library.packageSnapshot(creation.savedPackageId());
        QVERIFY(package);
        quick.setDraftText(QStringLiteral("今天我们去海边。下午风有点大。回家的时候，天已经黑了。"));
        QCOMPARE(quick.rowCount(), 3);
        quick.bindVoiceVersion(package->value(QStringLiteral("defaultVersionId")).toString(), QStringLiteral("default"));
        QTRY_VERIFY(!quick.modifying());
        QVERIFY2(!quick.defaultVoiceVersionId().isEmpty(), qPrintable(quick.statusText()));
        QSignalSpy finished(&tasks, &TtsTaskController::finished);
        quick.generateWhenReady(QStringLiteral("qwen"), python, model, QStringLiteral("invalid"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 300000);
        QVERIFY2(finished.first().first().toBool(), qPrintable(tasks.statusText()));
        QCOMPARE(quick.exportSummary().value(QStringLiteral("missing")).toInt(), 0);
        QCOMPARE(quick.exportSummary().value(QStringLiteral("stale")).toInt(), 0);
        AudioPreviewController player(&context, &project);
        VoiceAudioController quickAudio(&context, &draft, &quick, &player);
        quickAudio.setActive(true);
        quickAudio.prepare();
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 30000);
        quickAudio.stop();
        const auto quickWav = output.filePath(QStringLiteral("quick.wav"));
        quickAudio.exportWav(QUrl::fromLocalFile(quickWav));
        QTRY_VERIFY_WITH_TIMEOUT(!quickAudio.busy(), 30000);
        QVERIFY2(pcm24Mono48k(quickWav), qPrintable(quickAudio.statusText()));
        QSignalSpy appended(&manuscript, &VoiceStudioController::quickDraftAppended);
        manuscript.appendQuickDraft(&quick);
        QTRY_COMPARE_WITH_TIMEOUT(appended.count(), 1, 30000);
        QCOMPARE(manuscript.rowCount(), 3);
        QCOMPARE(ProjectStore(project.storagePath()).jobs().size(), 0);
        const auto projectUrl = QUrl::fromLocalFile(output.filePath(QStringLiteral("quick-import.subcue-project")));
        QSignalSpy saved(&project, &ProjectSession::saved);
        QVERIFY(project.saveProject(projectUrl));
        QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 30000);
        QVERIFY2(saved.first().first().toBool(), qPrintable(saved.first().at(2).toString()));
        quick.clearQuickDraft();
        QCOMPARE(quick.rowCount(), 0);
        QSignalSpy opened(&project, &ProjectSession::opened);
        QVERIFY(project.openProject(projectUrl));
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QVERIFY(opened.first().first().toBool());
        QCOMPARE(manuscript.rowCount(), 3);
        QCOMPARE(ProjectStore(project.storagePath()).jobs().size(), 0);
        QSignalSpy audition(&manuscript, &VoiceStudioController::auditionRequested);
        manuscript.select(manuscript.segmentIdAt(0));
        manuscript.auditionSelectedTake();
        QTRY_COMPARE_WITH_TIMEOUT(audition.count(), 1, 30000);
        QVERIFY(QFileInfo::exists(audition.first().first().toString()));
        VoiceAudioController projectAudio(&context, &project, &manuscript, &player);
        const auto projectWav = output.filePath(QStringLiteral("project.wav"));
        projectAudio.exportWav(QUrl::fromLocalFile(projectWav));
        QTRY_VERIFY_WITH_TIMEOUT(!projectAudio.busy(), 30000);
        QVERIFY2(pcm24Mono48k(projectWav), qPrintable(projectAudio.statusText()));
        QCOMPARE(AudioQuality::inspect(quickWav)->sha256, AudioQuality::inspect(projectWav)->sha256);
        draft.shutdown(true);
        qInfo().noquote() << output.path();
    }

    void realWorkflowWhenRequested()
    {
        const auto requested = qEnvironmentVariable("SUBCUE_VOICE_PACKAGE_REAL_OUTPUT");
        if (requested.isEmpty()) QSKIP("真实 Qwen Voice Package 验收须显式设置独立输出目录。");
        const auto root = QDir(requested).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QVERIFY(QDir().mkpath(root));
        const auto python = QStringLiteral("E:/AIModels/TTS/.venv/Scripts/python.exe");
        const auto model = QStringLiteral("E:/AIModels/TTS/models/Qwen3-TTS/Qwen3-TTS-12Hz-0.6B-Base");
        const auto reference = QDir(QString::fromUtf8(SUBCUE_SOURCE_DIR)).filePath(QStringLiteral("tests/测试音频1/女声/日语/sakikoV2 (94).wav"));
        const auto referenceText = QStringLiteral("あれがアベムジカの世界だと思われては困ります。私がもっと気にかけるべきでしたわ。いつものむつみなら、演奏を間違えるはずありませんもの。");
        QString error; const auto sourceQuality = AudioQuality::inspect(reference, &error);
        QVERIFY2(sourceQuality, qPrintable(error));
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")), AudioDeviceKind::Virtual);
        context.settings.insert(QStringLiteral("asrProvider"), QStringLiteral("dashscope"));
        context.settings.insert(QStringLiteral("ttsEngines"), QJsonObject{{QStringLiteral("qwen"), QJsonObject{{QStringLiteral("python"), python}, {QStringLiteral("directory"), model}}}});
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceStudioController voice(&context, &session); TtsTaskController tasks(&context, &session); voice.setTasks(&tasks);
        VoiceCreationController creation(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        creation.begin(); creation.prepareSamples({QUrl::fromLocalFile(reference)}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000); QVERIFY2(!creation.samples().isEmpty(), qPrintable(creation.statusText()));
        creation.analyze(); QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000); QVERIFY(creation.promptIndex() >= 0);
        creation.confirmTranscript(creation.promptIndex(), referenceText, QStringLiteral("Japanese"));
        QElapsedTimer creationTimer; creationTimer.start();
        creation.generateAudition(QStringLiteral("这是声音包的真实试听。"), python, model, QStringLiteral("Chinese"));
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 180000);
        QVERIFY2(creation.verified(), qPrintable(creation.statusText()));
        const auto creationAudio = AudioQuality::inspect(creation.previewPath(), &error); QVERIFY2(creationAudio, qPrintable(error)); QVERIFY(creationAudio->peak > 0);
        AudioPreviewController player(&context, &session);
        player.play(creation.previewPath(), creation.previewSha256()); QTRY_VERIFY(player.playing()); player.stop();
        const auto creationMs = creationTimer.elapsed();
        creation.savePackage(QStringLiteral("日语参考中文声音"), false); QTRY_VERIFY(!creation.busy());
        const auto packageId = creation.savedPackageId(); QVERIFY2(!packageId.isEmpty(), qPrintable(creation.statusText()));
        VoicePackageStore library(directory.filePath(QStringLiteral("voices.sqlite")));
        const auto package = library.packageSnapshot(packageId); QVERIFY(package);
        const auto version = package->value(QStringLiteral("versions")).toArray().first().toObject();
        const auto versionId = version.value(QStringLiteral("id")).toString();
        const auto schemeId = version.value(QStringLiteral("defaultSchemeId")).toString();
        const auto bindings = version.value(QStringLiteral("bindings")).toArray(); QCOMPARE(bindings.size(), 1);
        QCOMPARE(bindings.first().toObject().value(QStringLiteral("status")).toString(), QStringLiteral("verified"));
        const auto bindingId = bindings.first().toObject().value(QStringLiteral("id")).toString();
        const auto archive = QDir(root).filePath(QStringLiteral("voice.scvoice"));
        QVERIFY2(VoicePackageArchive::exportPackage(library, packageId, archive, &error), qPrintable(error));
        VoicePackageStore imported(directory.filePath(QStringLiteral("imported.sqlite"))); QVERIFY(imported.initialize(&error));
        QCOMPARE(VoicePackageArchive::importPackage(imported, archive, &error).value_or(QString()), packageId);
        const auto importedVersion = imported.version(versionId); QVERIFY(importedVersion);
        QVERIFY(QFileInfo(importedVersion->value(QStringLiteral("referencePath")).toString()).isFile());
        VoiceCreationController reopened(&context, &session, directory.filePath(QStringLiteral("imported.sqlite")));
        reopened.generateFromVersion(importedVersion->toVariantMap(), 0, QStringLiteral("重新打开后仍然可以生成。"), QStringLiteral("Chinese"), python, model);
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.busy(), 180000);
        QVERIFY2(!reopened.previewPath().isEmpty(), qPrintable(reopened.statusText()));
        const auto reopenedAudio = AudioQuality::inspect(reopened.previewPath(), &error); QVERIFY2(reopenedAudio, qPrintable(error)); QVERIFY(reopenedAudio->peak > 0);
        const auto reopenedDiagnostics = reopened.previewDiagnostics();

        QSignalSpy saved(&session, &ProjectSession::saved), generated(&tasks, &TtsTaskController::finished), committed(&tasks, &TtsTaskController::candidateCommitted);
        const auto pathA = QDir(root).filePath(QStringLiteral("project-a.subcue-project"));
        QVERIFY(session.saveProject(QUrl::fromLocalFile(pathA))); QTRY_COMPARE(saved.count(), 1);
        voice.previewText(QStringLiteral("第一句中文配音。\n第二句中文配音。")); voice.applyPreview(); QCOMPARE(voice.rowCount(), 2);
        voice.bindVoiceVersion(versionId, QStringLiteral("default"), QStringLiteral("日语参考中文声音"), schemeId, bindingId);
        QTRY_VERIFY(!voice.busy()); QVERIFY(!voice.selected().value(QStringLiteral("referenceSchemeId")).toString().isEmpty());
        voice.checkQwen(python, model); QTRY_VERIFY_WITH_TIMEOUT(!voice.busy(), 180000); QVERIFY2(!voice.qwenStatus().isEmpty(), qPrintable(voice.statusText()));
        voice.generateQwen(python, model, QStringLiteral("all"));
        QTRY_COMPARE_WITH_TIMEOUT(generated.count(), 1, 300000); QVERIFY2(generated.last().first().toBool(), qPrintable(generated.last().last().toString()));
        QTRY_COMPARE(committed.count(), 2); voice.applySafeCandidates(); QTRY_VERIFY(!voice.busy());
        const auto firstSegment = voice.selectedId(); const auto firstTake = voice.selected().value(QStringLiteral("selectedTake")).toMap().value(QStringLiteral("id")).toString();
        QVERIFY(!firstTake.isEmpty());
        const auto firstTakeAudio = ProjectStore(pathA).segmentTakes(firstSegment).first().toObject().value(QStringLiteral("audioPath")).toString();
        voice.generateQwen(python, model, QStringLiteral("selected"));
        QTRY_COMPARE_WITH_TIMEOUT(generated.count(), 2, 300000); QVERIFY2(generated.last().first().toBool(), qPrintable(generated.last().last().toString()));
        QCOMPARE(voice.selected().value(QStringLiteral("selectedTake")).toMap().value(QStringLiteral("id")).toString(), firstTake);
        QVERIFY(QFileInfo(ProjectStore(pathA).resolveAudioPath(firstTakeAudio)).isFile());
        QCOMPARE(ProjectStore(pathA).segmentTakes(firstSegment).size(), 2);
        QVERIFY(session.saveCurrentProject()); QTRY_COMPARE(saved.count(), 2);
        const auto frozen = voice.snapshot();
        const auto pathAWav = QDir(root).filePath(QStringLiteral("project-a.wav"));
        {
            VoiceAudioController audio(&context, &session, &voice, &player);
            audio.exportWav(QUrl::fromLocalFile(pathAWav)); QTRY_VERIFY_WITH_TIMEOUT(!audio.busy(), 30000);
            const auto quality = AudioQuality::inspect(pathAWav, &error); QVERIFY2(quality, qPrintable(error));
            QCOMPARE(quality->sampleRate, 48000); QCOMPARE(quality->channels, 1); QVERIFY(pcm24Mono48k(pathAWav));
        }

        const auto pathB = QDir(root).filePath(QStringLiteral("project-b.subcue-project"));
        session.newProject(); voice.previewText(QStringLiteral("另一个工程复用同一个声音包。")); voice.applyPreview();
        QVERIFY(session.saveProject(QUrl::fromLocalFile(pathB))); QTRY_COMPARE(saved.count(), 3);
        voice.bindVoiceVersion(versionId, QStringLiteral("default"), QStringLiteral("日语参考中文声音"), schemeId, bindingId); QTRY_VERIFY(!voice.busy());
        voice.checkQwen(python, model); QTRY_VERIFY_WITH_TIMEOUT(!voice.busy(), 180000);
        voice.generateQwen(python, model, QStringLiteral("selected"));
        QTRY_COMPARE_WITH_TIMEOUT(generated.count(), 3, 300000); QVERIFY2(generated.last().first().toBool(), qPrintable(generated.last().last().toString()));
        voice.applySafeCandidates(); QTRY_VERIFY(!voice.busy()); QVERIFY(session.saveCurrentProject()); QTRY_COMPARE(saved.count(), 4);
        const auto projectVoiceA = ProjectStore(pathA).voiceVersion(versionId); const auto projectVoiceB = ProjectStore(pathB).voiceVersion(versionId);
        QVERIFY(projectVoiceA && projectVoiceB);
        const auto assetA = projectVoiceA->value(QStringLiteral("metadata")).toObject().value(QStringLiteral("voicePackage")).toObject().value(QStringLiteral("schemes")).toArray().first().toObject().value(QStringLiteral("asset")).toObject();
        const auto assetB = projectVoiceB->value(QStringLiteral("metadata")).toObject().value(QStringLiteral("voicePackage")).toObject().value(QStringLiteral("schemes")).toArray().first().toObject().value(QStringLiteral("asset")).toObject();
        QVERIFY(assetA.value(QStringLiteral("projectAssetId")).toString() != assetB.value(QStringLiteral("projectAssetId")).toString());
        QCOMPARE(assetA.value(QStringLiteral("sha256")).toString(), assetB.value(QStringLiteral("sha256")).toString());
        QVERIFY(QFileInfo(assetA.value(QStringLiteral("referencePath")).toString()).isFile());
        QVERIFY(QFileInfo(assetB.value(QStringLiteral("referencePath")).toString()).isFile());

        QSignalSpy opened(&session, &ProjectSession::opened);
        QVERIFY(session.openProject(QUrl::fromLocalFile(pathA))); QTRY_COMPARE(opened.count(), 1); QVERIFY(opened.last().first().toBool());
        QCOMPARE(voice.snapshot(), frozen);
        {
            const auto afterWav = QDir(root).filePath(QStringLiteral("project-a-reopened.wav"));
            VoiceAudioController audio(&context, &session, &voice, &player);
            audio.exportWav(QUrl::fromLocalFile(afterWav)); QTRY_VERIFY_WITH_TIMEOUT(!audio.busy(), 30000);
            QCOMPARE(AudioQuality::inspect(afterWav)->sha256, AudioQuality::inspect(pathAWav)->sha256);
        }
        QVERIFY(session.openProject(QUrl::fromLocalFile(pathB))); QTRY_COMPARE(opened.count(), 2); QVERIFY(opened.last().first().toBool());
        const auto pathPerformance = QDir(root).filePath(QStringLiteral("performance.subcue-project"));
        session.newProject(); QStringList lines;
        for (int index = 0; index < 20; ++index) lines.append(QStringLiteral("连续生成的第 %1 句。").arg(index + 1));
        voice.previewText(lines.join(QLatin1Char('\n'))); voice.applyPreview(); QCOMPARE(voice.rowCount(), 20);
        QVERIFY(session.saveProject(QUrl::fromLocalFile(pathPerformance))); QTRY_COMPARE(saved.count(), 5);
        voice.bindVoiceVersion(versionId, QStringLiteral("default"), QStringLiteral("日语参考中文声音"), schemeId, bindingId); QTRY_VERIFY(!voice.busy());
        voice.checkQwen(python, model); QTRY_VERIFY_WITH_TIMEOUT(!voice.busy(), 180000);
        QElapsedTimer batchTimer; batchTimer.start();
        voice.generateQwen(python, model, QStringLiteral("all"));
        QTRY_COMPARE_WITH_TIMEOUT(generated.count(), 4, 600000); QVERIFY2(generated.last().first().toBool(), qPrintable(generated.last().last().toString()));
        QTRY_COMPARE(committed.count(), 24);
        const auto batchMs = batchTimer.elapsed();
        QCOMPARE(ProjectStore(pathPerformance).jobs().size(), 20);
        QCOMPARE(ProjectStore(pathPerformance).history().size(), 20);
        QVERIFY(session.saveCurrentProject()); QTRY_COMPARE(saved.count(), 6);
        const auto report = QJsonObject{{QStringLiteral("packageId"), packageId}, {QStringLiteral("versionId"), versionId},
            {QStringLiteral("schemeId"), schemeId}, {QStringLiteral("bindingId"), bindingId}, {QStringLiteral("archive"), archive},
            {QStringLiteral("creationMs"), creationMs}, {QStringLiteral("creationAudio"), creationAudio->toJson()},
            {QStringLiteral("reopenedAudio"), reopenedAudio->toJson()}, {QStringLiteral("reopenedDiagnostics"), QJsonObject::fromVariantMap(reopenedDiagnostics)},
            {QStringLiteral("batch20Ms"), batchMs}, {QStringLiteral("projectA"), pathA}, {QStringLiteral("projectB"), pathB},
            {QStringLiteral("jobsA"), ProjectStore(pathA).jobs()}, {QStringLiteral("jobsPerformance"), ProjectStore(pathPerformance).jobs()},
            {QStringLiteral("humanAudioAccepted"), false}};
        QFile output(QDir(root).filePath(QStringLiteral("audit.json"))); QVERIFY(output.open(QIODevice::WriteOnly));
        QVERIFY(output.write(QJsonDocument(report).toJson()) > 0);
        qInfo().noquote() << QStringLiteral("Voice Package real acceptance: %1").arg(output.fileName());
        reopened.cancelAndWait();
        creation.cancelAndWait();
    }
};

QTEST_MAIN(VoicePackageRealTests)
#include "test_voice_package_real.moc"
