#include "inference/inference_manager.h"
#include "tts/local_tts_runtime.h"
#include "tts/local_tts_provider.h"
#include "tts/audio_quality.h"
#include "tts/model_registry.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSemaphore>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>
#include <QtCore/QUuid>
#include <QtTest/QTest>

#include <atomic>
#include <thread>

using namespace subcue;

namespace {

QString python()
{
    return QString::fromUtf8(SUBCUE_PROJECT_INFERENCE_PYTHON);
}

QByteArray batch(const QString &root, bool delay = false, bool crash = false)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("action"), QStringLiteral("batch")},
        {QStringLiteral("provider"), QStringLiteral("qwen-local")}, {QStringLiteral("modelDirectory"), root},
        {QStringLiteral("outputDirectory"), root},
        {QStringLiteral("jobs"), QJsonArray{QJsonObject{{QStringLiteral("jobId"), QStringLiteral("job")},
            {QStringLiteral("delay"), delay}, {QStringLiteral("crash"), crash}}}}}).toJson(QJsonDocument::Compact) + '\n';
}

void writeFakeWorker(const QString &path)
{
    QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray code = R"PY(
import json, os, sys, time, uuid
session = ''
opens = 0
for line in sys.stdin:
    request = json.loads(line)
    action = request.get('action')
    if action == 'open':
        opens += 1
        session = uuid.uuid4().hex
        print(json.dumps({'type': 'open', 'modelVersion': 'fixture'}), flush=True)
    elif action == 'batch':
        for job in request.get('jobs', []):
            print(json.dumps({'type': 'job_started', 'jobId': job.get('jobId')}), flush=True)
            if job.get('crash'):
                os._exit(18)
            if job.get('delay'):
                time.sleep(30)
        print(json.dumps({'type': 'batch_finished', 'mock': False, 'openCount': opens, 'sessionId': session}), flush=True)
    elif action == 'unload':
        print(json.dumps({'type': 'unloaded'}), flush=True)
    elif action == 'shutdown':
        break
)PY";
    QVERIFY(file.write(code) == code.size());
}

class TtsRuntimeTests final : public QObject {
    Q_OBJECT
private slots:
    void modelRegistryIsStableAndPathSensitive()
    {
        QJsonObject settings{{QStringLiteral("ttsEngines"), QJsonObject{{QStringLiteral("qwen"),
            QJsonObject{{QStringLiteral("python"), QStringLiteral("python.exe")}, {QStringLiteral("directory"), QDir::currentPath()}}}}}};
        const auto first = TtsModelRegistry::qwenBase(settings);
        QCOMPARE(first, TtsModelRegistry::qwenBase(settings));
        QVERIFY(!first.id.isEmpty()); QVERIFY(!QUuid(first.id).isNull());
        settings[QStringLiteral("ttsEngines")] = QJsonObject{{QStringLiteral("qwen"), QJsonObject{{QStringLiteral("directory"), QDir::currentPath() + QStringLiteral("/other")}}}};
        QVERIFY(TtsModelRegistry::qwenBase(settings).id != first.id);
    }

    void queuePrioritizesInteractiveWork()
    {
        auto first = InferenceManager::instance().acquire(nullptr, 2000, QStringLiteral("占用")); QVERIFY(first);
        QSemaphore lowDone, highDone;
        QStringList order;
        std::thread low([&] { auto lease = InferenceManager::instance().acquire(nullptr, 2000, QStringLiteral("后台"), {}, 3);
            if (lease) order.append(QStringLiteral("low")); lowDone.release(); });
        QThread::msleep(100);
        std::thread high([&] { auto lease = InferenceManager::instance().acquire(nullptr, 2000, QStringLiteral("当前句"), {}, 0);
            if (lease) order.append(QStringLiteral("high")); highDone.release(); });
        QThread::msleep(100); first.reset();
        QVERIFY(highDone.tryAcquire(1, 2000)); QVERIFY(lowDone.tryAcquire(1, 2000));
        low.join(); high.join(); QCOMPARE(order, QStringList({QStringLiteral("high"), QStringLiteral("low")}));
    }

    void runtimeReusesAndEvictsSession()
    {
        QTemporaryDir directory; const auto worker = directory.filePath(QStringLiteral("worker.py")); writeFakeWorker(worker);
        auto runtime = std::make_shared<LocalTtsRuntime>(directory.filePath(QStringLiteral("cache")));
        QStringList sessions;
        for (int index = 0; index < 2; ++index) {
            const auto result = runtime->run(python(), worker, batch(directory.path()));
            qInfo().noquote() << QStringLiteral("runtime result started=%1 exit=%2 stderr=%3 stdout=%4")
                .arg(result.started).arg(result.exitCode).arg(QString::fromUtf8(result.standardError), QString::fromUtf8(result.standardOutput));
            QVERIFY2(result.started && result.exitCode == 0, result.standardError.constData());
            const auto events = result.standardOutput.split('\n');
            for (const auto &line : events) {
                const auto event = QJsonDocument::fromJson(line).object();
                if (event.value(QStringLiteral("type")).toString() == QStringLiteral("batch_finished")) {
                    QCOMPARE(event.value(QStringLiteral("openCount")).toInt(), 1);
                    sessions.append(event.value(QStringLiteral("sessionId")).toString());
                }
            }
        }
        QCOMPARE(sessions.size(), 2); QVERIFY(!sessions[0].isEmpty()); QCOMPARE(sessions[0], sessions[1]);
        auto lease = InferenceManager::instance().acquire(nullptr, 5000, QStringLiteral("其它 GPU 任务"));
        QVERIFY(lease); lease.reset();
        const auto reopened = runtime->run(python(), worker, batch(directory.path()));
        QVERIFY(reopened.started && reopened.exitCode == 0);
        QVERIFY(reopened.standardOutput.contains(QStringLiteral("batch_finished").toUtf8()));
        QVERIFY(runtime->unload());
    }

    void crashRestartsRuntime()
    {
        QTemporaryDir directory; const auto worker = directory.filePath(QStringLiteral("worker.py")); writeFakeWorker(worker);
        auto runtime = std::make_shared<LocalTtsRuntime>(directory.filePath(QStringLiteral("cache")));
        const auto crashed = runtime->run(python(), worker, batch(directory.path(), false, true));
        QVERIFY(crashed.started); QVERIFY(crashed.exitCode != 0);
        const auto recovered = runtime->run(python(), worker, batch(directory.path()));
        QVERIFY2(recovered.started && recovered.exitCode == 0, recovered.standardError.constData());
        QVERIFY(recovered.standardOutput.contains(QStringLiteral("batch_finished").toUtf8()));
        QVERIFY(runtime->unload());
    }

    void cancellationStopsActiveWorker()
    {
        QTemporaryDir directory; const auto worker = directory.filePath(QStringLiteral("worker.py")); writeFakeWorker(worker);
        auto runtime = std::make_shared<LocalTtsRuntime>(directory.filePath(QStringLiteral("cache")));
        std::atomic<bool> cancel = false, started = false;
        InferenceProcessResult result;
        std::thread task([&] {
            result = runtime->run(python(), worker, batch(directory.path(), true), &cancel, [&](const QByteArray &line) {
                if (QJsonDocument::fromJson(line).object().value(QStringLiteral("type")).toString() == QStringLiteral("job_started")) started = true;
            });
        });
        QElapsedTimer wait; wait.start();
        while (!started.load() && wait.elapsed() < 5000) QThread::msleep(10);
        QVERIFY(started.load()); cancel = true; task.join();
        QVERIFY(result.cancelled); QVERIFY(InferenceManager::instance().tasks().isEmpty());
        QVERIFY(runtime->unload());
    }

    void qwenDiskCacheWhenRequested()
    {
        const auto requested = qEnvironmentVariable("SUBCUE_P3_QWEN_CACHE_OUTPUT");
        if (requested.isEmpty()) QSKIP("真实 Qwen 缓存验收须显式设置输出目录。");
        const auto root = QDir(requested).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QVERIFY(QDir().mkpath(root));
        const auto python = QStringLiteral("E:/AIModels/TTS/.venv/Scripts/python.exe");
        const auto model = QStringLiteral("E:/AIModels/TTS/models/Qwen3-TTS/Qwen3-TTS-12Hz-0.6B-Base");
        const auto worker = QDir(QString::fromUtf8(SUBCUE_PROJECT_ROOT)).filePath(QStringLiteral("tools/tts_python_worker.py"));
        const auto reference = qEnvironmentVariable("SUBCUE_CORE_QWEN_APPROVED_REFERENCE",
            QDir(QString::fromUtf8(SUBCUE_PROJECT_ROOT)).filePath(QStringLiteral("out/validation/voice-p3-20261013/speaker-2-B.wav")));
        const auto text = qEnvironmentVariable("SUBCUE_CORE_QWEN_REFERENCE_TEXT", QStringLiteral("感觉耗电耗得更快了"));
        const auto language = qEnvironmentVariable("SUBCUE_CORE_QWEN_REFERENCE_LANGUAGE", QStringLiteral("Chinese"));
        QString error; const auto referenceQuality = AudioQuality::inspect(reference, &error);
        QVERIFY2(referenceQuality, qPrintable(error));
        QJsonArray evidence;
        for (int cycle = 0; cycle < 2; ++cycle) {
            auto runtime = std::make_shared<LocalTtsRuntime>(QDir(root).filePath(QStringLiteral("runtime-cache")));
            LocalTtsProvider provider(LocalTtsProvider::Kind::QwenBase, python, worker, model, runtime);
            const auto checked = provider.check(&error);
            QVERIFY2(!checked.isEmpty(), qPrintable(error));
            TtsJob job; job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            job.input.projectId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.projectGeneration = 1;
            job.input.segmentId = QUuid::createUuid().toString(QUuid::WithoutBraces); job.input.inputVersion = 1;
            job.input.spokenText = QStringLiteral("缓存恢复后，这一句仍然由真实模型生成。");
            job.input.language = QStringLiteral("Chinese"); job.input.provider = QStringLiteral("qwen-local");
            job.input.model = QStringLiteral("Qwen3-TTS-12Hz-0.6B-Base");
            job.input.modelVersion = checked.value(QStringLiteral("modelVersion")).toString();
            job.input.voiceVersionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            job.input.referenceAssetId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            job.input.referenceSha256 = referenceQuality->sha256; job.input.referenceText = text; job.input.referenceLanguage = language;
            job.input.effectiveParameters = QJsonObject{{QStringLiteral("seed"), 12345}}; job.referencePath = reference;
            const auto output = QDir(root).filePath(QStringLiteral("batch-%1").arg(cycle)); QVERIFY(QDir().mkpath(output));
            QElapsedTimer timer; timer.start();
            const auto report = provider.generate({job}, output);
            QVERIFY2(report.success(), qPrintable(report.error.isEmpty() ? QString::fromUtf8(QJsonDocument(report.failures).toJson(QJsonDocument::Compact)) : report.error));
            QCOMPARE(report.results.size(), 1);
            const auto result = report.results.first();
            const auto audio = AudioQuality::inspect(result.audioPath, &error); QVERIFY2(audio, qPrintable(error)); QVERIFY(audio->peak > 0);
            const auto diagnostics = result.diagnostics;
            QCOMPARE(diagnostics.value(QStringLiteral("promptCacheSource")).toString(), cycle == 0 ? QStringLiteral("computed") : QStringLiteral("disk"));
            QCOMPARE(diagnostics.value(QStringLiteral("runtimeLoadCount")).toInt(), 1);
            evidence.append(QJsonObject{{QStringLiteral("cycle"), cycle}, {QStringLiteral("batchMs"), timer.elapsed()},
                {QStringLiteral("generationMs"), result.elapsedMs}, {QStringLiteral("diagnostics"), diagnostics},
                {QStringLiteral("audioPath"), result.audioPath}, {QStringLiteral("audioQuality"), audio->toJson()}});
            QVERIFY(runtime->unload());
        }
        QCOMPARE(QDir(QDir(root).filePath(QStringLiteral("runtime-cache/prompt-cache-v1"))).entryList({QStringLiteral("*.safetensors")}, QDir::Files).size(), 1);
        QFile report(QDir(root).filePath(QStringLiteral("audit.json"))); QVERIFY(report.open(QIODevice::WriteOnly));
        QVERIFY(report.write(QJsonDocument(QJsonObject{{QStringLiteral("cycles"), evidence}, {QStringLiteral("humanAudioAccepted"), false}}).toJson()) > 0);
        qInfo().noquote() << QStringLiteral("Qwen disk cache evidence: %1").arg(report.fileName());
    }
};

} // namespace subcue

QTEST_GUILESS_MAIN(TtsRuntimeTests)
#include "test_tts_runtime.moc"
