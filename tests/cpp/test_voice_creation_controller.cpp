#include "app_controller.h"
#include "application_context.h"
#include "project_session.h"
#include "rough_cut_controller.h"
#include "voice_creation_controller.h"
#include "voice_library_controller.h"
#include "voice_package_controller.h"
#include "tts/reference_samples.h"

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

using namespace subcue;

namespace {

QString media()
{
    return QDir(QString::fromUtf8(SUBCUE_TEST_MEDIA_DIR)).filePath(QStringLiteral("audio.wav"));
}

class VoiceCreationControllerTests final : public QObject {
    Q_OBJECT
private slots:
    void unverifiedSaveCreatesUsablePackageStructure()
    {
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        context.settings.insert(QStringLiteral("asrProvider"), QStringLiteral("dashscope"));
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceCreationController creation(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        creation.begin(); creation.prepareSamples({QUrl::fromLocalFile(media())}, false);
        QTRY_VERIFY(!creation.busy()); QCOMPARE(creation.samples().size(), 1);
        creation.analyze(); QTRY_VERIFY(!creation.busy()); QVERIFY(creation.promptIndex() >= 0);
        QVERIFY(creation.statusIsWarning());
        QVERIFY(creation.samples().first().toMap().value(QStringLiteral("transcriptWarning")).toString().contains(QStringLiteral("手工")));
        creation.analyze(); QTRY_VERIFY(!creation.busy());
        QVERIFY(creation.samples().first().toMap().value(QStringLiteral("analysisCacheHit")).toBool());
        creation.savePackage(QStringLiteral("未验证声音"), true); QTRY_VERIFY(!creation.busy());
        const auto id = creation.savedPackageId(); QVERIFY(!id.isEmpty());
        VoicePackageStore store(directory.filePath(QStringLiteral("voices.sqlite")));
        const auto snapshot = store.packageSnapshot(id); QVERIFY(snapshot);
        QCOMPARE(snapshot->value(QStringLiteral("versions")).toArray().size(), 1);
        const auto version = snapshot->value(QStringLiteral("versions")).toArray().first().toObject();
        QCOMPARE(version.value(QStringLiteral("schemes")).toArray().size(), 1);
        const auto assets = version.value(QStringLiteral("schemes")).toArray().first().toObject().value(QStringLiteral("assets")).toArray();
        QCOMPARE(assets.size(), 2);
        QCOMPARE(assets[0].toObject().value(QStringLiteral("kind")).toString(), QStringLiteral("derived"));
        QCOMPARE(assets[1].toObject().value(QStringLiteral("kind")).toString(), QStringLiteral("original"));
        QCOMPARE(assets[0].toObject().value(QStringLiteral("sourceAssetId")).toString(), assets[1].toObject().value(QStringLiteral("id")).toString());
        QVERIFY(QFileInfo(store.resolveAssetPath(assets[1].toObject().value(QStringLiteral("path")).toString())).isFile());
        const auto binding = version.value(QStringLiteral("bindings")).toArray().first().toObject();
        QCOMPARE(binding.value(QStringLiteral("status")).toString(), QStringLiteral("unverified"));
        QVERIFY(creation.previewPath().isEmpty());
        creation.beginVersion(id); creation.prepareSamples({QUrl::fromLocalFile(media())}, false);
        QTRY_VERIFY(!creation.busy()); creation.analyze(); QTRY_VERIFY(!creation.busy());
        creation.savePackage(QStringLiteral("新增版本"), true); QTRY_VERIFY(!creation.busy());
        const auto withNewVersion = store.packageSnapshot(id); QVERIFY(withNewVersion);
        QCOMPARE(withNewVersion->value(QStringLiteral("versions")).toArray().size(), 2);
        QCOMPARE(withNewVersion->value(QStringLiteral("defaultVersionId")).toString(), version.value(QStringLiteral("id")).toString());
        QVERIFY(withNewVersion->value(QStringLiteral("versions")).toArray().last().toObject().value(QStringLiteral("id")).toString() != version.value(QStringLiteral("id")).toString());
        creation.cancelAndWait();
    }

    void perClipConfirmationPersistsInNewVersion()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("voices.sqlite"));
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        context.settings.insert(QStringLiteral("asrProvider"), QStringLiteral("dashscope"));
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceCreationController creation(&context, &session, path);
        creation.begin();
        const auto secondReference = QFileInfo(media()).dir().filePath(QStringLiteral("cfr_av.mp4"));
        creation.prepareSamples({QUrl::fromLocalFile(media()), QUrl::fromLocalFile(secondReference)}, false);
        QTRY_VERIFY(!creation.busy());
        QCOMPARE(creation.samples().size(), 2);
        creation.analyze(); QTRY_VERIFY(!creation.busy());
        creation.savePackage(QStringLiteral("旧声音包"), true); QTRY_VERIFY(!creation.busy());
        VoicePackageStore store(path);
        const auto package = store.packageSnapshot(creation.savedPackageId());
        QVERIFY(package);
        const auto oldVersion = package->value(QStringLiteral("versions")).toArray().first().toObject();
        const auto oldId = oldVersion.value(QStringLiteral("id")).toString();
        QVERIFY(QDir().rmdir(directory.filePath(QStringLiteral("voice-creation"))));
        QVERIFY(creation.beginReferenceReview(oldId));
        QVERIFY(!creation.statusIsWarning());
        QVERIFY(QFileInfo(directory.filePath(QStringLiteral("voice-creation/draft.json"))).isFile());
        QTRY_VERIFY(!creation.busy());
        QVERIFY(!creation.canAudition());
        const auto chinese = QStringLiteral("Chinese");
        const auto japanese = QStringLiteral("Japanese");
        creation.confirmTranscript(0, QStringLiteral("第一段"), chinese);
        QVERIFY(!creation.canAudition());
        creation.confirmTranscript(1, QStringLiteral("第二段"), chinese);
        QVERIFY(creation.canAudition());
        creation.editTranscript(1, QStringLiteral("第二段"), japanese);
        QVERIFY(!creation.canAudition());
        creation.confirmTranscript(1, QStringLiteral("第二段"), chinese);
        QVERIFY(creation.canAudition());
        creation.cancelAndWait();
        creation.resumeDraft();
        QVERIFY(creation.canAudition());
        creation.savePackage(QStringLiteral("补核对"), true); QTRY_VERIFY(!creation.busy());
        const auto id = creation.savedPackageId();
        QVERIFY2(!id.isEmpty(), qPrintable(creation.statusText()));
        const auto updated = store.packageSnapshot(id);
        QVERIFY(updated);
        QCOMPARE(updated->value(QStringLiteral("defaultVersionId")).toString(), oldId);
        const auto versions = updated->value(QStringLiteral("versions")).toArray();
        QCOMPARE(versions.size(), 2);
        for (const auto &versionValue : versions) {
            const auto version = versionValue.toObject();
            const bool expected = version.value(QStringLiteral("id")).toString() != oldId;
            const auto schemes = version.value(QStringLiteral("schemes")).toArray();
            QCOMPARE(schemes.size(), 2);
            for (const auto &schemeValue : schemes) {
                auto scheme = schemeValue.toObject();
                const auto asset = scheme.value(QStringLiteral("assets")).toArray().first().toObject();
                QCOMPARE(scheme.value(QStringLiteral("transcriptConfirmed")).toBool(), expected);
                QCOMPARE(ReferenceSamples::transcriptConfirmed(scheme, asset), expected);
                scheme.insert(QStringLiteral("transcript"), QStringLiteral("改过的转写"));
                QVERIFY(!ReferenceSamples::transcriptConfirmed(scheme, asset));
            }
        }
    }

    void refreshReadsCommittedPackages()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("voices.sqlite"));
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        VoicePackageController controller(&context, path);
        controller.refresh(false);
        QTRY_VERIFY(!controller.busy()); QCOMPARE(controller.packages().size(), 0);
        VoicePackageStore store(path);
        QString error;
        const auto id = store.createPackage({{QStringLiteral("name"), QStringLiteral("读取测试")}},
            {QJsonObject{{QStringLiteral("metadata"), QJsonObject{{QStringLiteral("provider"), QStringLiteral("qwen-local")}}}}}, &error);
        QVERIFY2(id, qPrintable(error));
        QCOMPARE(store.packages(false).size(), 1);
        controller.refresh(false);
        QTRY_VERIFY2(controller.packages().size() == 1, qPrintable(controller.statusText()));
    }

    void emptyNameDoesNotCommitDraft()
    {
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceCreationController creation(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        creation.begin(); creation.savePackage(QString(), true);
        QVERIFY(creation.creating()); QVERIFY(creation.statusIsWarning()); QVERIFY(creation.savedPackageId().isEmpty());
        creation.cancelAndWait();
    }

    // 回归：保存/取消释放样本临时目录前必须先通知停播；文件仍被占用时删除会失败，目录将残留在系统临时区。
    void releasingSampleDirectoryStopsAuditionFirst()
    {
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceCreationController creation(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        // 模拟 QML 停播 handler：收到 reset 信号即释放对样本文件的占用（等价于停止播放）。
        QFile *held = nullptr;
        QObject::connect(&creation, &VoiceCreationController::previewResetRequested, [&held] { delete held; held = nullptr; });
        creation.begin(); creation.prepareSamples({QUrl::fromLocalFile(media())}, false);
        QTRY_VERIFY(!creation.busy()); QCOMPARE(creation.samples().size(), 1);
        creation.analyze(); QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000); QVERIFY(creation.promptIndex() >= 0);
        const auto samplePath = creation.samples().first().toMap().value(QStringLiteral("referencePath")).toString();
        QVERIFY(!samplePath.isEmpty()); QVERIFY(QFileInfo(samplePath).isFile());

        held = new QFile(samplePath);
        QVERIFY(held->open(QIODevice::ReadOnly));
        creation.savePackage(QStringLiteral("占用释放测试"), true);
        QTRY_VERIFY_WITH_TIMEOUT(!creation.busy(), 30000);
        QVERIFY2(!creation.savedPackageId().isEmpty(), qPrintable(creation.statusText()));
        QVERIFY2(!held, "保存释放目录前未发出停播信号；被占用文件的删除会失败。");
        delete held;

        // 样本目录必须被真正删除，而不是等到进程退出才回收。
        QVERIFY2(!QFileInfo::exists(samplePath), "样本临时目录在保存后残留；停播通知未在释放目录前发出。");
        creation.cancelAndWait();
    }

    // 回归：声音库控制器切换工程（aboutToChange → cancelAndWait）也要先停播再释放临时目录。
    void projectSwitchReleasesLibraryDirectoriesAfterStop()
    {
        QTemporaryDir directory;
        ApplicationContext context(directory.filePath(QStringLiteral("settings.json")), directory.filePath(QStringLiteral("credentials.dat")));
        AppController editor(&context); RoughCutController rough(&context);
        ProjectSession session(&context, &editor, &rough); session.newProject();
        VoiceLibraryController voices(&context, &session, directory.filePath(QStringLiteral("voices.sqlite")));
        QFile *held = nullptr;
        QObject::connect(&voices, &VoiceLibraryController::auditionResetRequested, [&held] { delete held; held = nullptr; });
        voices.beginCreation();
        voices.prepareSamples({QUrl::fromLocalFile(media())}, false);
        QTRY_VERIFY(!voices.busy()); QCOMPARE(voices.samples().size(), 1);
        const auto samplePath = voices.samples().first().toMap().value(QStringLiteral("referencePath")).toString();
        QVERIFY(!samplePath.isEmpty()); QVERIFY(QFileInfo(samplePath).isFile());

        held = new QFile(samplePath);
        QVERIFY(held->open(QIODevice::ReadOnly));
        voices.cancelAndWait(); // 工程切换路径
        QVERIFY2(!held, "释放目录前未发出停播信号；被占用文件的删除会失败。");
        delete held;
        QVERIFY2(!QFileInfo::exists(samplePath), "样本临时目录在工程切换后残留；停播通知未在释放目录前发出。");
    }
};

} // namespace

QTEST_MAIN(VoiceCreationControllerTests)
#include "test_voice_creation_controller.moc"
