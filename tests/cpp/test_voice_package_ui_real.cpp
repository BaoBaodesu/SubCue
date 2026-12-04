#include "app_controller.h"
#include "application_context.h"
#include "project_session.h"
#include "rough_cut_controller.h"
#include "workspace_router.h"
#include "voice_library_controller.h"
#include "voice_package_controller.h"
#include "voice_creation_controller.h"
#include "voice_studio_controller.h"
#include "voice_audio_controller.h"
#include "audio_preview_controller.h"
#include "tts_task_controller.h"
#include "inference/inference_manager.h"
#include "timeline_scene_item.h"
#include "video_preview_item.h"
#include "tts/voice_package_archive.h"
#include "tts/audio_quality.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlContext>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>
#include <QtTest/QSignalSpy>

using namespace subcue;

namespace {

QQuickItem *findItem(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name) return item;
    for (auto *child : item->childItems()) if (auto *found = findItem(child, name)) return found;
    return nullptr;
}

}

class VoicePackageUiRealTests final : public QObject {
    Q_OBJECT
private slots:
    void realUiWhenRequested()
    {
        const auto requested = qEnvironmentVariable("SUBCUE_VOICE_PACKAGE_UI_OUTPUT");
        if (requested.isEmpty()) QSKIP("真实 Voice Package UI 验收须显式设置输出目录。");
        const auto root = QDir(requested).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QVERIFY(QDir().mkpath(root));
        QTemporaryDir directory;
        const auto module = directory.filePath(QStringLiteral("SubCue")); QVERIFY(QDir().mkpath(module));
        QByteArray manifest("module SubCue\n");
        const auto qmlRoot = QDir(QString::fromUtf8(SUBCUE_SOURCE_DIR)).filePath(QStringLiteral("src/app/qml"));
        for (const auto &file : QDir(qmlRoot).entryList({QStringLiteral("*.qml")}, QDir::Files)) {
            QVERIFY(QFile::copy(QDir(qmlRoot).filePath(file), QDir(module).filePath(file)));
            if (file == QLatin1String("Theme.qml")) manifest += "singleton ";
            manifest += QFileInfo(file).baseName().toUtf8() + " 1.0 " + file.toUtf8() + "\n";
        }
        QVERIFY(QDir(module).mkdir(QStringLiteral("icons")));
        for (const auto &file : QDir(QDir(qmlRoot).filePath(QStringLiteral("icons"))).entryList({QStringLiteral("*.svg"), QStringLiteral("*.png")}, QDir::Files))
            QVERIFY(QFile::copy(QDir(qmlRoot).filePath(QStringLiteral("icons/") + file), QDir(module).filePath(QStringLiteral("icons/") + file)));
        QFile qmldir(QDir(module).filePath(QStringLiteral("qmldir"))); QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write(manifest); qmldir.close();
        qmlRegisterType<TimelineSceneItem>("SubCue", 1, 0, "TimelineSceneItem");
        qmlRegisterType<VideoPreviewItem>("SubCue", 1, 0, "VideoPreviewItem");
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
#ifdef Q_OS_WIN
        qputenv("QT_QPA_FONTDIR", QDir(qEnvironmentVariable("WINDIR")).filePath(QStringLiteral("Fonts")).toUtf8());
#endif
        const auto python = QStringLiteral("E:/AIModels/TTS/.venv/Scripts/python.exe");
        const auto model = QStringLiteral("E:/AIModels/TTS/models/Qwen3-TTS/Qwen3-TTS-12Hz-0.6B-Base");
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")), AudioDeviceKind::Virtual);
        context.settings.insert(QStringLiteral("asrProvider"), QStringLiteral("qwen3"));
        context.settings.insert(QStringLiteral("ttsEngines"), QJsonObject{{QStringLiteral("qwen"), QJsonObject{{QStringLiteral("python"), python}, {QStringLiteral("directory"), model}}}});
        AppController editor(&context); RoughCutController rough(&context); ProjectSession session(&context, &editor, &rough);
        WorkspaceRouter router(&editor, &rough); session.newProject();
        VoiceLibraryController voices(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        VoicePackageController packages(&context, directory.filePath(QStringLiteral("voices.sqlite")));
        VoiceCreationController creation(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        VoiceStudioController voice(&context, &session); TtsTaskController tasks(&context, &session); voice.setTasks(&tasks);
        AudioPreviewController player(&context, &session); router.setAudioPreview(&player); router.setProjectSession(&session);
        VoiceAudioController voiceAudio(&context, &session, &voice, &player);
        QQmlApplicationEngine engine; engine.addImportPath(directory.path());
        QQmlComponent nativeTheme(&engine);
        nativeTheme.setData("import QtQuick; import QtQuick.Controls; QtObject { property bool expandedClientArea: false; property int discardButton: Dialog.Discard; function applyDarkTitleBar() {} }", QUrl());
        auto *theme = nativeTheme.create(); QVERIFY(theme); theme->setParent(&engine);
        engine.rootContext()->setContextProperty(QStringLiteral("nativeTheme"), theme);
        engine.rootContext()->setContextProperty(QStringLiteral("editor"), &editor);
        engine.rootContext()->setContextProperty(QStringLiteral("roughCut"), &rough);
        engine.rootContext()->setContextProperty(QStringLiteral("appRouter"), &router);
        engine.rootContext()->setContextProperty(QStringLiteral("projectSession"), &session);
        engine.rootContext()->setContextProperty(QStringLiteral("ttsTasks"), &tasks);
        engine.rootContext()->setContextProperty(QStringLiteral("voiceLibrary"), &voices);
        engine.rootContext()->setContextProperty(QStringLiteral("voicePackages"), &packages);
        engine.rootContext()->setContextProperty(QStringLiteral("voiceCreation"), &creation);
        engine.rootContext()->setContextProperty(QStringLiteral("voiceStudio"), &voice);
        engine.rootContext()->setContextProperty(QStringLiteral("voiceAudio"), &voiceAudio);
        engine.rootContext()->setContextProperty(QStringLiteral("audioPreview"), &player);
        engine.rootContext()->setContextProperty(QStringLiteral("gpuQueue"), &InferenceManager::instance());
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors) warnings.append(error.toString());
        });
        engine.load(QUrl::fromLocalFile(QDir(module).filePath(QStringLiteral("AppRouter.qml"))));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(warnings.join(u'\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()); QVERIFY(window);
        window->setScreen(QGuiApplication::primaryScreen());
        window->setPosition(QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(24, 24));
        window->resize(1366, 768); window->show();
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(router.switchTo(QStringLiteral("voice")));
        QTRY_VERIFY(findItem(window->contentItem(), QStringLiteral("voiceWorkspace")));
        QTest::qWait(150);
        QSignalSpy auditions(&creation, &VoiceCreationController::auditionRequested);
        const auto click = [&](QQuickItem *item) {
            const auto position = item->mapToScene(item->boundingRect().center()).toPoint();
            qInfo() << "native_click" << item->objectName() << position << item->mapRectToScene(item->boundingRect());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, position);
        };
        const auto scrollToBottom = [](QQuickItem *scroll) {
            auto *flickable = scroll->property("contentItem").value<QObject *>();
            if (flickable) {
                flickable->setProperty("contentY",
                    qMax(0., flickable->property("contentHeight").toDouble()
                        - flickable->property("height").toDouble()));
            }
            QTest::qWait(60);
        };
        auto *workspace = findItem(window->contentItem(), QStringLiteral("voiceWorkspace")); QVERIFY(workspace);
        QVERIFY(QMetaObject::invokeMethod(workspace, "openFreeStudio"));
        auto *create = findItem(window->contentItem(), QStringLiteral("createVoicePackageButton")); QTRY_VERIFY(create && create->isVisible());
        QTest::qWait(250);
        click(create);
        auto *dialog = window->findChild<QObject *>(QStringLiteral("voiceCreationDialog")); QVERIFY(dialog);
        QTRY_VERIFY2(creation.creating(), qPrintable(warnings.join(u'\n')));
        QTRY_VERIFY(dialog->property("visible").toBool());
        auto *dialogContent = dialog->property("contentItem").value<QQuickItem *>(); QVERIFY(dialogContent);
        const auto reference = QDir(QString::fromUtf8(SUBCUE_SOURCE_DIR)).filePath(QStringLiteral("tests/测试音频1/女声/日语/sakikoV2 (94).wav"));
        creation.prepareSamples({QUrl::fromLocalFile(reference)}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 180000); QVERIFY(!creation.samples().isEmpty());
        QTRY_VERIFY(creation.promptIndex() >= 0);
        const auto automaticSample = creation.samples().at(creation.promptIndex()).toMap();
        QCOMPARE(automaticSample.value(QStringLiteral("transcriptOrigin")).toString(), QStringLiteral("local-asr"));
        QCOMPARE(automaticSample.value(QStringLiteral("referenceLanguage")).toString(), QStringLiteral("Japanese"));
        auto *transcript = findItem(dialogContent, QStringLiteral("voiceReferenceTranscript")); QTRY_VERIFY(transcript);
        QVERIFY(!transcript->property("text").toString().trimmed().isEmpty());
        const auto referenceText = QStringLiteral("あれがアベムジカの世界だと思われては困ります。私がもっと気にかけるべきでしたわ。いつものむつみなら、演奏を間違えるはずありませんもの。");
        transcript->setProperty("text", referenceText);
        auto *referenceLanguage = findItem(dialogContent, QStringLiteral("voiceReferenceLanguage")); QVERIFY(referenceLanguage);
        referenceLanguage->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(referenceLanguage, "activated", Q_ARG(int, 1)));
        QVERIFY(!creation.canAudition());
        auto *confirm = findItem(dialogContent, QStringLiteral("confirmVoiceReference"));
        QTRY_VERIFY(confirm && confirm->isEnabled());
        click(confirm);
        QTRY_VERIFY(creation.canAudition());
        QCOMPARE(creation.samples().at(creation.promptIndex()).toMap().value(QStringLiteral("referenceLanguage")).toString(), QStringLiteral("Japanese"));
        QCOMPARE(creation.samples().at(creation.promptIndex()).toMap().value(QStringLiteral("transcript")).toString(), referenceText);
        QVERIFY(!player.playing() && !player.loading());
        const int creationAuditions = auditions.count();
        auto *generate = findItem(dialogContent, QStringLiteral("generateVoiceAudition")); QVERIFY(generate); click(generate);
        QVERIFY(creation.busy());
        QVERIFY2(!player.playing() && !player.loading() && !player.paused(), "开始新试听后仍占用旧音频");
        QTRY_COMPARE_WITH_TIMEOUT(auditions.count(), creationAuditions + 1, 180000);
        qInfo().noquote() << "audition_state" << creation.statusText() << creation.previewPath() << creation.verified()
                          << "creating" << creation.creating() << "busy" << creation.busy()
                          << "diagnostics" << QJsonDocument(QJsonObject::fromVariantMap(creation.previewDiagnostics())).toJson(QJsonDocument::Compact);
        QTRY_VERIFY2(creation.verified(), qPrintable(creation.statusText()));
        QTRY_VERIFY(player.playing());
        const auto firstAudio = AudioQuality::inspect(creation.previewPath()); QVERIFY(firstAudio && firstAudio->peak > 0);
        auto *creationScroll = findItem(dialogContent, QStringLiteral("creationSettingsScroll")); QVERIFY(creationScroll);
        scrollToBottom(creationScroll);
        auto *save = findItem(dialogContent, QStringLiteral("saveVoicePackage")); QVERIFY(save);
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(window->grabWindow().save(QDir(root).filePath(QStringLiteral("creation.png"))));
        click(save);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.savedPackageId().isEmpty(), 10000);
        const auto packageId = creation.savedPackageId();
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 10000);
        QTRY_VERIFY(packages.packages().size() >= 1);
        QTRY_COMPARE(voices.versions().size(), 1);
        auto *panel = findItem(window->contentItem(), QStringLiteral("voicePackagePanel")); QVERIFY(panel);
        QTRY_COMPARE(panel->property("selectedPackageId").toString(), packageId);
        const auto archive = QDir(root).filePath(QStringLiteral("voice.scvoice"));
        packages.exportPackage(packageId, QUrl::fromLocalFile(archive)); QTRY_VERIFY_WITH_TIMEOUT(!packages.busy(), 30000);
        QVERIFY2(QFileInfo::exists(archive), qPrintable(packages.statusText()));
        auto *pickerScroll = findItem(window->contentItem(), QStringLiteral("voicePickerScroll")); QVERIFY(pickerScroll);
        scrollToBottom(pickerScroll);
        const int freeAuditions = auditions.count();
        auto *freeGenerate = findItem(window->contentItem(), QStringLiteral("generateFreeVoice")); QVERIFY(freeGenerate); click(freeGenerate);
        QTRY_COMPARE_WITH_TIMEOUT(auditions.count(), freeAuditions + 1, 180000);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 10000);
        QVERIFY2(!creation.previewPath().isEmpty(), qPrintable(creation.statusText()));
        const auto reusedAudio = AudioQuality::inspect(creation.previewPath()); QVERIFY(reusedAudio && reusedAudio->peak > 0);
        QTRY_VERIFY(player.playing());
        QVERIFY(window->grabWindow().save(QDir(root).filePath(QStringLiteral("free-voice.png"))));
        VoicePackageStore imported(directory.filePath(QStringLiteral("imported.sqlite"))); QString error; QVERIFY(imported.initialize(&error));
        QCOMPARE(VoicePackageArchive::importPackage(imported, archive, &error).value_or(QString()), packageId);
        const auto restored = imported.packageSnapshot(packageId); QVERIFY(restored);
        const auto diagnostics = creation.previewDiagnostics();
        QCOMPARE(diagnostics.value(QStringLiteral("referenceLanguage")).toString(), QStringLiteral("Japanese"));
        QCOMPARE(diagnostics.value(QStringLiteral("language")).toString(), QStringLiteral("Chinese"));
        const auto restoredVersion = restored->value(QStringLiteral("versions")).toArray().first().toObject();
        QCOMPARE(restoredVersion.value(QStringLiteral("metadata")).toObject().value(QStringLiteral("referenceLanguage")).toString(), QStringLiteral("Japanese"));
        QFile audit(QDir(root).filePath(QStringLiteral("audit.json"))); QVERIFY(audit.open(QIODevice::WriteOnly));
        const auto record = QJsonObject{{QStringLiteral("packageId"), packageId}, {QStringLiteral("archive"), archive},
            {QStringLiteral("automaticReference"), QJsonObject::fromVariantMap(automaticSample)},
            {QStringLiteral("creationAudio"), firstAudio->toJson()}, {QStringLiteral("reusedAudio"), reusedAudio->toJson()},
            {QStringLiteral("diagnostics"), QJsonObject::fromVariantMap(diagnostics)}, {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)},
            {QStringLiteral("humanAudioAccepted"), false}};
        QVERIFY(audit.write(QJsonDocument(record).toJson()) > 0);
        if (player.paused()) player.resume();
        else if (!player.playing() && !player.loading()) player.play(creation.previewPath(), creation.previewSha256());
        QTRY_VERIFY(player.playing() || player.loading());
        session.newProject();
        QVERIFY2(!player.playing() && !player.loading() && !player.paused(), "工程切换后仍占用试听音频");
        QVERIFY(!creation.creating()); QVERIFY(creation.previewPath().isEmpty());
        player.stop(); creation.cancelAndWait(); packages.cancelAndWait(); voice.cancelAndWait(); session.shutdown(true);
        qInfo().noquote() << QStringLiteral("Voice Package UI acceptance: %1").arg(audit.fileName());
    }
};

QTEST_MAIN(VoicePackageUiRealTests)
#include "test_voice_package_ui_real.moc"
