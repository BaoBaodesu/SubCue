#include "voice_package_controller.h"

#include "application_context.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>

namespace subcue {

VoicePackageController::VoicePackageController(ApplicationContext *context, QString path, QObject *parent)
    : QObject(parent), context_(context),
      store_(path.isEmpty() ? QFileInfo(context->settingsManager.path()).absoluteDir().filePath(QStringLiteral("voices.sqlite")) : std::move(path))
{
    if (!store_.initialize(&status_)) status_ = QStringLiteral("声音库初始化失败：%1").arg(status_);
}

VoicePackageController::~VoicePackageController() { cancelAndWait(); }
void VoicePackageController::cancel() { cancel_ = true; }
void VoicePackageController::cancelAndWait() { cancel_ = true; refreshQueued_ = false; task_.waitForFinished(); ++epoch_; busy_ = false; }

void VoicePackageController::run(const std::function<bool(QString &)> &operation, const QString &successText, bool notify,
    std::function<void()> onCompleted)
{
    if (busy_) { status_ = QStringLiteral("正在处理声音包，请等待或取消当前操作。"); emit changed(); return; }
    busy_ = true; cancel_ = false; status_ = QStringLiteral("正在处理声音包…"); emit changed();
    const auto epoch = ++epoch_; const QPointer<VoicePackageController> self(this); auto *cancel = &cancel_;
    task_ = context_->submitProjectStorage([self, epoch, operation, successText, cancel, notify, onCompleted = std::move(onCompleted)] {
        QString error; bool ok = false;
        try { ok = operation(error) && !cancel->load(); } catch (...) { error = QStringLiteral("声音包操作失败。"); }
        if (cancel->load() && error.isEmpty()) error = QStringLiteral("操作已取消。");
        if (self) QMetaObject::invokeMethod(self.data(), [self, epoch, ok, error, successText, notify, cancel, onCompleted] {
            if (!self || self->epoch_ != epoch) return;
            if (onCompleted) onCompleted();
            self->busy_ = false; self->status_ = ok && error.isEmpty() ? successText : error;
            emit self->changed();
            if (notify) emit self->finished(ok && error.isEmpty());
            if (self->refreshQueued_ && !cancel->load()) self->refresh(self->includeArchived_);
        }, Qt::QueuedConnection);
    });
}

void VoicePackageController::refresh(bool includeArchived)
{
    includeArchived_ = includeArchived;
    if (busy_) { refreshQueued_ = true; return; }
    refreshQueued_ = false;
    const auto refreshed = std::make_shared<QVariantList>();
    const QPointer<VoicePackageController> self(this);
    run([this, includeArchived, refreshed](QString &error) {
        *refreshed = store_.packages(includeArchived, 0, 200, &error).toVariantList();
        return error.isEmpty();
    }, QStringLiteral("声音库已更新。"), false, [self, refreshed] {
        if (self) self->packages_ = *refreshed;
    });
}

void VoicePackageController::renamePackage(const QString &id, const QString &name, const QString &description)
{
    run([this, id, name, description](QString &error) { return store_.renamePackage(id, name, description, &error); }, QStringLiteral("声音包信息已保存。"));
}

void VoicePackageController::setArchived(const QString &id, bool archived)
{
    run([this, id, archived](QString &error) { return store_.setPackageArchived(id, archived, &error); }, archived ? QStringLiteral("声音包已停用，工程副本保留。") : QStringLiteral("声音包已恢复。"));
}

void VoicePackageController::setDefaultVersion(const QString &packageId, const QString &versionId)
{
    run([this, packageId, versionId](QString &error) { return store_.setDefaultVersion(packageId, versionId, &error); }, QStringLiteral("默认声音版本已更新。"));
}

void VoicePackageController::exportPackage(const QString &id, const QUrl &destination)
{
    if (!destination.isLocalFile()) { status_ = QStringLiteral("请选择本地导出路径。"); emit changed(); return; }
    run([this, id, destination, cancel = &cancel_](QString &error) { return VoicePackageArchive::exportPackage(store_, id, destination.toLocalFile(), &error, cancel); }, QStringLiteral("声音包已导出。"));
}

void VoicePackageController::importPackage(const QUrl &source)
{
    if (!source.isLocalFile()) { status_ = QStringLiteral("请选择本地 .scvoice 文件。"); emit changed(); return; }
    run([this, source, cancel = &cancel_](QString &error) { return VoicePackageArchive::importPackage(store_, source.toLocalFile(), &error, cancel).has_value(); }, QStringLiteral("声音包已导入。"));
}

} // namespace subcue
