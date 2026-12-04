import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import SubCue

ApplicationWindow {
    id: appWindow
    objectName: "mainWindow"
    width: 1440
    height: 900
    minimumWidth: Math.min(860, Screen.desktopAvailableWidth)
    minimumHeight: Math.min(560, Screen.desktopAvailableHeight - 64)
    visible: true
    property bool deferInitialWorkspace: false
    property bool initialWorkspaceLoaded: false
    title: projectCaption === "" ? "SubCue" : "SubCue · " + projectCaption
    readonly property string projectCaption: {
        if (!sharedProject || !sharedProject.active) return ""
        const name = sharedProject.path === "" ? qsTr("未命名工程") : sharedProject.path.replace(/\\/g, "/").split("/").pop()
        return name + (sharedProject.unified ? "" : qsTr("（旧格式）")) + (sharedProject.modified ? " *" : "")
    }
    flags: Qt.Window | (nativeTheme.expandedClientArea ? (Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint) : 0)
    color: nativeTheme.expandedClientArea ? Theme.titleBar : Theme.background
    topPadding: SafeArea.margins.top
    leftPadding: SafeArea.margins.left
    rightPadding: SafeArea.margins.right
    bottomPadding: SafeArea.margins.bottom
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    palette {
        window: Theme.background; windowText: Theme.text; base: Theme.input
        alternateBase: Theme.panelSecondary; text: Theme.text; button: Theme.button
        buttonText: Theme.text; highlight: Theme.selection; highlightedText: Theme.text
        placeholderText: Theme.placeholder; mid: Theme.divider; midlight: Theme.panelRaised
        dark: Theme.border; light: Theme.panelSecondary; shadow: Theme.divider
        toolTipBase: Theme.panelRaised; toolTipText: Theme.text
    }

    Component.onCompleted: {
        nativeTheme.applyDarkTitleBar(appWindow, Theme.titleBar, Theme.text, Theme.border)
        if (sharedProject) sharedProject.scanStartupRecovery()
    }
    Connections {
        target: appWindow.sharedProject
        function onStartupRecoveryReady(projects) {
            if (appWindow.allowClose || appWindow.modalEditing || appWindow.storageBusy || projects.length === 0) return
            recoveryDialog.projects = projects
            recoveryDialog.open()
        }
    }
    onVisibilityChanged: if (visible) nativeTheme.applyDarkTitleBar(appWindow, Theme.titleBar, Theme.text, Theme.border)
    onClosing: function(close) {
        projectMenu.close()
        gpuQueueMenu.close()
        // 保存/打开进行中先等它完成再关闭：取消进行中的保存会让用户“刚保存过”却又看到未保存提示和失败弹窗。
        if (storageBusy) { close.accepted = false; closeAfterStorage = true; return }
        if (allowClose) {
            if (sharedProject) sharedProject.shutdown(true)
            roughCut.shutdown()
            editor.shutdown()
            return
        }
        if (quickPanel) quickPanel.captureSession()
        if (!commitAllDrafts()) { close.accepted = false; return }
        if (editor.modified || roughCut.modified || (voiceController && voiceController.modified)) {
            close.accepted = false
            requestLeaveAll(function() {
                allowClose = true
                appWindow.close()
            })
            return
        }
        allowClose = true
        if (sharedProject) sharedProject.shutdown(true)
        roughCut.shutdown()
        editor.shutdown()
    }

    property alias newAction: newAction
    property alias saveAsAction: saveAsAction
    property alias exportAction: exportAction
    property alias importAction: importAction
    property alias scriptAction: scriptAction
    property alias openAction: openAction
    property alias saveAction: saveAction
    property int popupDepth: 0
    property bool allowClose: false
    readonly property var sharedProject: typeof projectSession === "undefined" ? null : projectSession
    readonly property var inferenceQueue: typeof gpuQueue === "undefined" ? null : gpuQueue
    readonly property var ttsController: typeof ttsTasks === "undefined" ? null : ttsTasks
    readonly property var voicesController: typeof voiceLibrary === "undefined" ? null : voiceLibrary
    readonly property var voiceController: typeof voiceStudio === "undefined" ? null : voiceStudio
    readonly property var subtitleWorkspace: subtitleLoader.item
    readonly property var roughWorkspace: roughLoader.item
    readonly property var voiceWorkspace: voiceLoader.item ? voiceLoader.item.projectView : null
    readonly property var quickPanel: voiceLoader.item ? voiceLoader.item.quickView : null
    readonly property bool storageBusy: sharedProject ? sharedProject.busy : false
    property bool closeAfterStorage: false
    property url restoreSource: ""
    property var pendingLeave: null
    function collectRecoveryDrafts() {
        if (!sharedProject || !sharedProject.unified) return
        const voice = voiceWorkspace ? voiceWorkspace.recoveryFields() : null
        const subtitle = subtitleWorkspace ? subtitleWorkspace.recoveryFields() : null
        const drafts = sharedProject.recoveryDrafts || {}
        const next = ({})
        if (voice === null ? drafts.voice : voice.id) next.voice = voice === null ? drafts.voice : voice
        if (subtitle === null ? drafts.subtitle : subtitle.id) next.subtitle = subtitle === null ? drafts.subtitle : subtitle
        sharedProject.setRecoveryDrafts(next)
    }
    readonly property bool recoveryEditing: (!!voiceWorkspace && voiceWorkspace.draftDirty && !!voiceWorkspace.draftId)
        || (!!subtitleWorkspace && ((subtitleWorkspace.draftChanged && subtitleWorkspace.draftActive) || Object.keys(subtitleWorkspace.styleDraft).length > 0))
    onRecoveryEditingChanged: if (!allowClose) Qt.callLater(collectRecoveryDrafts)
    Timer { interval: 250; repeat: true; running: !appWindow.allowClose && appWindow.recoveryEditing; onTriggered: appWindow.collectRecoveryDrafts() }
    property string fileWorkspace: "subtitle"
    property bool savingCopy: false
    readonly property bool modalEditing: popupDepth > 0 || projectMenu.visible || gpuQueueMenu.visible || modalDialogOpen
    readonly property bool modalDialogOpen: unsavedDialog.visible || saveProjectDialog.visible || openProjectDialog.visible
        || recoveryDialog.visible || discardRecoveryDialog.visible
        || resultDialog.visible || shortcutsDialog.visible || backupDialog.visible || backupFileDialog.visible
        || restoreSourceDialog.visible || ttsTasksDialog.visible
        || (!!voiceLoader.item && voiceLoader.item.dialogOpen)
        || restoreTargetDialog.visible || overwriteProjectDialog.visible
        || (settingsWindow && settingsWindow.visible)
    property var settingsWindow: null
    function openSettings(categoryId, fieldId) {
        if (!settingsWindow) {
            const component = Qt.createComponent(Qt.resolvedUrl("SettingsWindow.qml"), Component.PreferSynchronous)
            settingsWindow = component.createObject(appWindow, { controller: editor })
            if (!settingsWindow) {
                showResult(false, "", component.errorString(), null)
                return
            }
        }
        settingsWindow.route(categoryId || "cloud", fieldId || "")
        settingsWindow.show()
        settingsWindow.requestActivate()
    }
    TtsTasksDialog { id: ttsTasksDialog; objectName: "ttsTasksDialog"; anchors.centerIn: parent; controller: appWindow.ttsController }
    Connections {
        target: typeof voiceCreation === "undefined" ? null : voiceCreation
        function onPackageSaved(id) {
            if (typeof voicePackages !== "undefined") voicePackages.refresh(false)
            if (typeof voiceLibrary !== "undefined") voiceLibrary.refresh(id)
        }
    }
    function controllerFor(workspace) { return workspace === "voice" ? voiceController : workspace === "roughcut" ? roughCut : editor }
    function commitAllDrafts() {
        return (!subtitleWorkspace || subtitleWorkspace.commitPendingCue()) && (!voiceWorkspace || voiceWorkspace.commitPending())
    }
    function captureWorkspaceSessions() {
        if (subtitleWorkspace) subtitleWorkspace.captureSession()
        if (roughWorkspace) roughWorkspace.captureSession()
        if (voiceWorkspace) voiceWorkspace.captureSession()
    }
    function cancelLeave() { pendingLeave = null }
    function beginLeave(workspaces, action, combined = false) {
        if (pendingLeave || !commitAllDrafts()) return
        pendingLeave = { workspaces: workspaces, step: 0, action: action, waiting: false, combined: combined }
        advanceLeave()
    }
    function advanceLeave() {
        if (!pendingLeave) return
        while (pendingLeave.step < pendingLeave.workspaces.length) {
            const workspace = pendingLeave.workspaces[pendingLeave.step]
            if (controllerFor(workspace).modified) {
                unsavedDialog.workspace = workspace
                unsavedDialog.combined = pendingLeave.combined
                unsavedDialog.dirtyNames = pendingLeave.workspaces.filter(item => controllerFor(item).modified)
                    .map(item => item === "voice" ? qsTr("AI 配音") : item === "roughcut" ? qsTr("自动粗剪") : qsTr("字幕编辑")).join("、")
                unsavedDialog.open()
                return
            }
            ++pendingLeave.step
        }
        const action = pendingLeave.action
        pendingLeave = null
        if (action) action()
    }
    function requestDestructiveAction(action) { beginLeave(["roughcut"], action) }
    function requestSubtitleDestructiveAction(action) { beginLeave(["subtitle"], action) }
    function requestLeaveAll(action) {
        const workspaces = appRouter.workspace === "roughcut" ? ["roughcut", "subtitle"] : ["subtitle", "roughcut"]
        if (voiceController) workspaces.push("voice")
        beginLeave(workspaces, action, !!sharedProject && sharedProject.unified)
    }
    function requestSave(workspace, saveAs) { requestSaveWithFormat(workspace, saveAs, false) }
    function requestSaveWithFormat(workspace, saveAs, convert) {
        const controller = controllerFor(workspace)
        savingCopy = saveAs || convert
        if (sharedProject && sharedProject.active) {
            if (!commitAllDrafts()) { cancelLeave(); return }
            captureWorkspaceSessions()
            appWindow.collectRecoveryDrafts()
            fileWorkspace = workspace
            convert = convert || sharedProject.needsUnifiedSave
            savingCopy = savingCopy || convert
            if (!savingCopy && sharedProject.path !== "") {
                if (!sharedProject.saveCurrentProject()) cancelLeave()
            } else {
                saveProjectDialog.nameFilters = sharedProject.unified || convert ? [qsTr("SubCue 统一工程 (*.subcue-project)")]
                    : (sharedProject.legacyModule === "roughcut" ? [qsTr("SubCue 粗剪工程 (*.subcue-roughcut)")] : [qsTr("SubCue 字幕工程 (*.subcue)")])
                saveProjectDialog.defaultSuffix = sharedProject.unified || convert ? "subcue-project"
                    : (sharedProject.legacyModule === "roughcut" ? "subcue-roughcut" : "subcue")
                saveProjectDialog.open()
            }
            return
        }
        if (workspace === "subtitle" && !subtitleWorkspace.commitPendingCue()) { cancelLeave(); return }
        (workspace === "subtitle" ? subtitleWorkspace : roughWorkspace).captureSession()
        if (!controller.canSave) { cancelLeave(); return }
        fileWorkspace = workspace
        if (!saveAs && controller.projectPath !== "") {
            if (!controller.saveCurrentProject()) cancelLeave()
        } else {
            saveProjectDialog.nameFilters = workspace === "roughcut"
                ? [qsTr("SubCue 粗剪工程 (*.subcue-roughcut)")] : [qsTr("SubCue 字幕工程 (*.subcue)")]
            saveProjectDialog.defaultSuffix = workspace === "roughcut" ? "subcue-roughcut" : "subcue"
            saveProjectDialog.open()
        }
    }
    function requestOpen(workspace) {
        fileWorkspace = workspace
        openProjectDialog.nameFilters = [qsTr("所有 SubCue 工程 (*.subcue-project *.subcue *.subcue-roughcut)")]
        openProjectDialog.open()
    }
    function finishSave(workspace, success, path, message) {
        const retryCopy = savingCopy
        const retryConversion = retryCopy && sharedProject && !sharedProject.unified && /\.subcue-project$/i.test(String(path))
        const retry = function() { appWindow.requestSaveWithFormat(workspace, retryCopy, retryConversion) }
        if (!success || !sharedProject || !sharedProject.active)
            showResult(success, path, message, retry)
        if (!pendingLeave || !pendingLeave.waiting
            || pendingLeave.workspaces[pendingLeave.step] !== workspace) return
        if (!success || (pendingLeave.combined ? sharedProject.modified : controllerFor(workspace).modified)) {
            cancelLeave()
            showResult(false, path, message || qsTr("保存期间产生了新编辑，请重新保存。"), retry)
            return
        }
        pendingLeave.waiting = false
        pendingLeave.step = pendingLeave.combined ? pendingLeave.workspaces.length : pendingLeave.step + 1
        advanceLeave()
    }
    function showResult(success, path, message, retry) {
        resultDialog.title = success ? qsTr("操作完成") : qsTr("操作失败")
        resultDialog.path = path
        resultDialog.message = message
        resultDialog.retryAction = success ? null : (retry || null)
        // 关闭续接不插入额外的确认弹窗。
        if (!pendingLeave) resultDialog.open()
    }
    Connections {
        target: roughCut
        function onProjectSaveFinished(success, path, message) { if (!sharedProject || !sharedProject.active) appWindow.finishSave("roughcut", success, path, message) }
        function onProjectOpenFinished(success, path, message) { if ((!sharedProject || !sharedProject.active) && !path.toLowerCase().endsWith(".subcue-project")) appWindow.showResult(success, path, message, function() { appWindow.requestOpen("roughcut") }) }
        function onExportFinished(success, path, message) { appWindow.showResult(success, path, message, function() { roughWorkspace.retryExport() }) }
    }
    Connections {
        target: editor
        function onProjectSaveFinished(success, path, message) { if (!sharedProject || !sharedProject.active) appWindow.finishSave("subtitle", success, path, message) }
        function onProjectOpenFinished(success, path, message) { if ((!sharedProject || !sharedProject.active) && !path.toLowerCase().endsWith(".subcue-project")) appWindow.showResult(success, path, message, function() { appWindow.requestOpen("subtitle") }) }
        function onExportFinished(success, message, paths) { appWindow.showResult(success, paths.length ? paths[0] : "", message, function() { subtitleWorkspace.requestExport() }) }
    }
    Connections {
        target: typeof voiceAudio === "undefined" ? null : voiceAudio
        function onExportFinished(success, path, message) {
            appWindow.showResult(success, success ? path : "", message, function() { voiceWorkspace.requestExport() })
        }
    }
    Connections {
        target: quickPanel ? quickPanel.audio : null
        function onExportFinished(success, path, message) {
            appWindow.showResult(success, success ? path : "", message, function() { quickPanel.requestExport() })
        }
    }
    Connections {
        target: sharedProject
        function onRecoveryRestored() {
            const drafts = sharedProject.recoveryDrafts
            if (voiceWorkspace) voiceWorkspace.restoreRecoveryFields(drafts.voice)
            else if (drafts.voice) voiceLoader.active = true
            if (subtitleWorkspace) subtitleWorkspace.restoreRecoveryFields(drafts.subtitle)
            else if (drafts.subtitle) subtitleLoader.active = true
        }
        function onPreparingSave() {
            if (!appWindow.commitAllDrafts()) { sharedProject.cancel(); return }
            appWindow.captureWorkspaceSessions()
            appWindow.collectRecoveryDrafts()
        }
        function onSaved(success, path, message) { if (!appWindow.allowClose) appWindow.finishSave(fileWorkspace, success, path, message) }
        function onOpened(success, path, message) {
            if (!appWindow.allowClose && (!success || /离线|中断|缺失/.test(message)))
                appWindow.showResult(success, path, message)
        }
        function onBackedUp(success, path, message) { if (!appWindow.allowClose) appWindow.showResult(success, path, message) }
        function onBusyChanged() {
            if (!sharedProject.busy && closeAfterStorage) {
                closeAfterStorage = false
                appWindow.close()
            }
        }
    }
    SubDialog {
        id: recoveryDialog; objectName: "recoveryDialog"; title: qsTr("恢复未保存的工作")
        property var projects: []
        property string failure
        onOpened: failure = ""
        anchors.centerIn: parent; width: Math.min(640, appWindow.width - 48); height: Math.min(420, appWindow.height - 64)
        modal: true; standardButtons: Dialog.Close
        contentItem: ListView {
            clip: true; model: recoveryDialog.projects; ScrollBar.vertical: SubScrollBar {}
            header: Label {
                width: ListView.view.width
                visible: text !== ""
                text: recoveryDialog.failure || (recoveryDialog.projects.length === 0 ? qsTr("当前没有可恢复的未保存草稿。") : "")
                wrapMode: Text.Wrap
                color: recoveryDialog.failure ? Theme.warning : Theme.text
            }
            delegate: ItemDelegate {
                required property var modelData; width: ListView.view.width
                contentItem: ColumnLayout {
                    Label { Layout.fillWidth: true; text: modelData.path || qsTr("未命名工程"); wrapMode: Text.Wrap; color: Theme.text; textFormat: Text.PlainText }
                    Label { text: qsTr("恢复时间：%1").arg(new Date(modelData.time).toLocaleString(Qt.locale(), "yyyy-MM-dd HH:mm:ss")); color: Theme.secondaryText }
                    RowLayout {
                        SubButton { text: qsTr("恢复草稿"); onClicked: { const id = modelData.id; recoveryDialog.close(); appWindow.requestLeaveAll(function() { sharedProject.recoverProject(id) }) } }
                        SubButton { text: qsTr("放弃此恢复记录"); onClicked: { discardRecoveryDialog.recordId = modelData.id; discardRecoveryDialog.open() } }
                    }
                }
            }
        }
    }
    SubDialog {
        id: discardRecoveryDialog
        property string recordId
        anchors.centerIn: parent
        modal: true
        width: Math.min(420, appWindow.width - 32)
        title: qsTr("永久放弃这份恢复草稿？")
        standardButtons: Dialog.Discard | Dialog.Cancel
        onDiscarded: {
            recoveryDialog.failure = sharedProject.discardRecovery(recordId) ? "" : qsTr("无法放弃该草稿。它可能仍在使用中。")
            recoveryDialog.projects = sharedProject.recoverableProjects()
        }
    }
    SubDialog {
        id: unsavedDialog
        objectName: "roughCutUnsavedDialog"
        property string workspace: "roughcut"
        property bool combined: false
        property string dirtyNames
        anchors.centerIn: parent
        modal: true
        width: Math.min(440, appWindow.width - 32)
        title: qsTr("未保存的更改")
        standardButtons: Dialog.Save | Dialog.Discard | Dialog.Cancel
        Label { text: qsTr("未保存的工作区：%1").arg(unsavedDialog.dirtyNames); color: Theme.text; wrapMode: Text.Wrap }
        onAccepted: {
            if (!pendingLeave) return
            pendingLeave.waiting = true
            appWindow.requestSave(workspace, false)
        }
        onDiscarded: {
            if (!pendingLeave) return
            pendingLeave.step = combined ? pendingLeave.workspaces.length : pendingLeave.step + 1
            // Qt 在 discarded 回调返回后才关闭旧弹窗，下一次确认必须延后。
            Qt.callLater(appWindow.advanceLeave)
        }
        onRejected: cancelLeave()
    }
    FileDialog {
        id: saveProjectDialog
        objectName: "saveProjectDialog"
        title: qsTr("保存工程")
        fileMode: FileDialog.SaveFile
        options: defaultSuffix === "subcue-project" ? FileDialog.DontConfirmOverwrite : 0
        parentWindow: appWindow
        onAccepted: {
            if (sharedProject && sharedProject.active && /\.subcue-project$/i.test(String(selectedFile))) {
                const version = sharedProject.overwriteVersion(selectedFile)
                if (version !== "") {
                    overwriteProjectDialog.destination = selectedFile
                    overwriteProjectDialog.version = version
                    overwriteProjectDialog.open()
                    return
                }
            }
            const success = sharedProject && sharedProject.active
                ? sharedProject.saveProject(selectedFile) : appWindow.controllerFor(fileWorkspace).saveProject(selectedFile)
            if (!success) appWindow.cancelLeave()
        }
        onRejected: appWindow.cancelLeave()
    }
    SubDialog {
        id: overwriteProjectDialog
        property url destination
        property string version
        anchors.centerIn: parent
        modal: true
        width: Math.min(540, appWindow.width - 32)
        title: qsTr("覆盖已有工程？")
        standardButtons: Dialog.Yes | Dialog.Cancel
        Label { text: editor.localPath(overwriteProjectDialog.destination); color: Theme.text; textFormat: Text.PlainText; wrapMode: Text.Wrap; width: Math.min(500, appWindow.width - 64) }
        onAccepted: if (!sharedProject.saveConfirmedCopy(destination, version)) appWindow.cancelLeave()
        onRejected: appWindow.cancelLeave()
    }
    FileDialog {
        id: openProjectDialog
        title: qsTr("打开工程")
        parentWindow: appWindow
        onAccepted: {
            const file = selectedFile
            const workspace = fileWorkspace
            if (sharedProject)
                appWindow.requestLeaveAll(function() { sharedProject.openProject(file, workspace) })
            else appWindow.beginLeave([workspace], function() { appWindow.controllerFor(workspace).openProject(file) })
        }
    }
    SubDialog {
        id: backupDialog
        anchors.centerIn: parent; modal: true; title: qsTr("备份工程")
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: ColumnLayout {
            Label { text: qsTr("备份包含已保存文稿、声音参考和生成历史。未保存的编辑不会包含在内。"); color: Theme.text; wrapMode: Text.Wrap; Layout.maximumWidth: 460 }
            SubCheckBox { id: portableBackup; text: qsTr("完整便携备份：同时复制外部媒体"); checked: false }
            Label { text: qsTr("引用模式保留外部媒体原路径；迁移电脑请选择完整备份。已有工程自带的资产始终包含。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.maximumWidth: 460 }
        }
        onAccepted: backupFileDialog.open()
    }
    FileDialog {
        id: backupFileDialog; title: qsTr("保存备份到新文件"); fileMode: FileDialog.SaveFile
        defaultSuffix: "subcue-project"; nameFilters: [qsTr("SubCue 统一工程 (*.subcue-project)")]; parentWindow: appWindow
        onAccepted: sharedProject.backupProject(selectedFile, portableBackup.checked)
    }
    FileDialog {
        id: restoreSourceDialog; title: qsTr("选择待恢复的工程备份")
        nameFilters: [qsTr("SubCue 统一工程 (*.subcue-project *.sqlite)")]; parentWindow: appWindow
        onAccepted: { restoreSource = selectedFile; restoreTargetDialog.open() }
    }
    FileDialog {
        id: restoreTargetDialog; title: qsTr("恢复到新工程文件"); fileMode: FileDialog.SaveFile
        defaultSuffix: "subcue-project"; nameFilters: [qsTr("SubCue 统一工程 (*.subcue-project)")]; parentWindow: appWindow
        onAccepted: { const target = selectedFile; appWindow.requestLeaveAll(function() { sharedProject.restoreProject(restoreSource, target) }) }
    }
    SubDialog {
        id: resultDialog
        objectName: "operationResultDialog"
        property string path: ""
        property string message: ""
        property var retryAction: null
        anchors.centerIn: parent
        modal: true
        width: Math.min(620, appWindow.width - 32)
        standardButtons: Dialog.Ok
        contentItem: ColumnLayout {
            Label { text: resultDialog.message; color: Theme.text; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            Label { text: resultDialog.path; visible: text !== ""; color: Theme.secondaryText; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
            SubButton { text: qsTr("重试"); visible: resultDialog.retryAction !== null; onClicked: {
                const action = resultDialog.retryAction
                resultDialog.close()
                if (action) action()
            } }
            SubButton { text: qsTr("打开文件夹"); visible: resultDialog.path !== ""; onClicked: {
                const path = resultDialog.path.replace(/\\/g, "/")
                Qt.openUrlExternally("file:///" + path.substring(0, path.lastIndexOf("/")).split("/").map(encodeURIComponent).join("/").replace(/^([A-Za-z])%3A/, "$1:"))
            } }
        }
    }
    SubDialog {
        id: shortcutsDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("快捷键")
        width: Math.min(600, appWindow.width - 32)
        standardButtons: Dialog.Ok
        contentItem: ScrollView {
            implicitHeight: Math.min(520, appWindow.height - 160)
            Column {
                width: shortcutsDialog.availableWidth
                spacing: 8
                Repeater {
                    model: appWindow.fileActions.concat(currentWorkspace ? currentWorkspace.commandActions : [])
                    delegate: RowLayout {
                        required property var modelData
                        width: parent.width
                        Label { text: modelData.text; color: Theme.text; Layout.fillWidth: true }
                        Label { text: modelData.keySequence; color: Theme.secondaryText; font.family: "Consolas" }
                    }
                }
                Label {
                    text: quickActive ? qsTr("Ctrl+Enter 生成 · 文稿框外按空格试听")
                        : appRouter.workspace === "voice" ? qsTr("Enter 应用 · Shift+Enter 换行 · Esc 撤回草稿") : ""
                    visible: text !== ""
                    color: Theme.secondaryText
                    wrapMode: Text.Wrap
                    width: parent.width
                }
            }
        }
    }

    readonly property var currentWorkspace: appRouter.workspace === "voice" ? (voiceLoader.item ? voiceLoader.item.currentView : null)
        : appRouter.workspace === "roughcut" ? roughWorkspace : subtitleWorkspace
    readonly property bool quickActive: !!quickPanel && currentWorkspace === quickPanel
    readonly property bool workspaceCommandsEnabled: !!currentWorkspace && !modalEditing && !currentWorkspace.modalEditing
    readonly property bool fileCommandsEnabled: !editor.busy && !roughCut.busy && workspaceCommandsEnabled
    function switchWorkspace(workspace) {
        if (!commitAllDrafts()) return false
        if (workspace === appRouter.workspace) return appRouter.switchTo(workspace)
        if (currentWorkspace) currentWorkspace.captureSession()
        return appRouter.switchTo(workspace)
    }
    readonly property var fileActions: [newAction, openAction, importAction, scriptAction, saveAction, saveAsAction, exportAction, subtitleAction, roughAction, voiceAction, settingsAction, helpAction, nextFocusAction, previousFocusAction]
    Action { id: importAction; text: qsTr("导入素材…"); property string keySequence: "Ctrl+I"; enabled: !!currentWorkspace && !editor.busy && !roughCut.busy; onTriggered: currentWorkspace.openMediaDialog() }
    Shortcut { sequence: importAction.keySequence; enabled: importAction.enabled && fileCommandsEnabled; onActivated: importAction.trigger() }
    Action { id: newAction; text: qsTr("新建工程"); property string keySequence: "Ctrl+N"; enabled: !editor.busy && !roughCut.busy && !storageBusy; onTriggered: {
        if (sharedProject) appWindow.requestLeaveAll(function() { sharedProject.newProject() })
        else appWindow.beginLeave([appRouter.workspace], function() { appWindow.controllerFor(appRouter.workspace).newProject() })
    } }
    Shortcut { sequence: newAction.keySequence; enabled: newAction.enabled && fileCommandsEnabled; onActivated: newAction.trigger() }
    Action { id: openAction; text: qsTr("打开工程…"); property string keySequence: "Ctrl+O"; enabled: !editor.busy && !roughCut.busy && !storageBusy; onTriggered: appWindow.requestOpen(appRouter.workspace) }
    Shortcut { sequence: openAction.keySequence; enabled: openAction.enabled && fileCommandsEnabled; onActivated: openAction.trigger() }
    Action {
        id: saveAction
        text: quickActive ? qsTr("保存快配草稿") : qsTr("保存工程")
        property string keySequence: "Ctrl+S"
        enabled: !storageBusy && (quickActive
            || (sharedProject && sharedProject.active && sharedProject.path !== "" && !sharedProject.savePending)
            || (!editor.busy && !roughCut.busy))
        onTriggered: {
            if (quickActive) quickPanel.saveDraft()
            else appWindow.requestSave(appRouter.workspace, false)
        }
    }
    Shortcut { sequence: saveAction.keySequence; enabled: saveAction.enabled && workspaceCommandsEnabled; onActivated: saveAction.trigger() }
    Action { id: saveAsAction; text: qsTr("另存为…"); property string keySequence: "Ctrl+Shift+S"; enabled: !editor.busy && !roughCut.busy && !storageBusy; onTriggered: appWindow.requestSave(appRouter.workspace, true) }
    Shortcut { sequence: saveAsAction.keySequence; enabled: saveAsAction.enabled && fileCommandsEnabled; onActivated: saveAsAction.trigger() }
    Action { id: scriptAction; text: qsTr("导入文稿…"); property string keySequence: "Ctrl+Shift+I"; enabled: !!currentWorkspace && !editor.busy && !roughCut.busy; onTriggered: currentWorkspace.openScriptDialog() }
    Shortcut { sequence: scriptAction.keySequence; enabled: scriptAction.enabled && fileCommandsEnabled && !currentWorkspace.textEditing; onActivated: scriptAction.trigger() }
    Action { id: exportAction; text: qsTr("导出…"); property string keySequence: "Ctrl+E"; enabled: !!currentWorkspace && !editor.busy && !roughCut.busy; onTriggered: currentWorkspace.requestExport() }
    Shortcut { sequence: exportAction.keySequence; enabled: exportAction.enabled && fileCommandsEnabled && !currentWorkspace.textEditing; onActivated: exportAction.trigger() }
    Action { id: subtitleAction; text: qsTr("切换字幕工作区"); property string keySequence: "Ctrl+1"; enabled: appRouter.canSwitch; onTriggered: appWindow.switchWorkspace("subtitle") }
    Shortcut { sequence: subtitleAction.keySequence; enabled: subtitleAction.enabled && (appRouter.canSwitch && workspaceCommandsEnabled); onActivated: subtitleAction.trigger() }
    Action { id: roughAction; text: qsTr("切换粗剪工作区"); property string keySequence: "Ctrl+2"; enabled: appRouter.canSwitch; onTriggered: appWindow.switchWorkspace("roughcut") }
    Shortcut { sequence: roughAction.keySequence; enabled: roughAction.enabled && (appRouter.canSwitch && workspaceCommandsEnabled); onActivated: roughAction.trigger() }
    Action { id: voiceAction; text: qsTr("切换配音工作区"); property string keySequence: "Ctrl+3"; enabled: voiceController && appRouter.canSwitch; onTriggered: appWindow.switchWorkspace("voice") }
    Shortcut { sequence: voiceAction.keySequence; enabled: voiceAction.enabled && workspaceCommandsEnabled; onActivated: voiceAction.trigger() }
    Action { id: settingsAction; text: qsTr("设置…"); property string keySequence: "Ctrl+,"; onTriggered: appWindow.openSettings() }
    Shortcut { sequence: settingsAction.keySequence; enabled: workspaceCommandsEnabled; onActivated: settingsAction.trigger() }
    Action { id: helpAction; text: qsTr("快捷键帮助"); property string keySequence: "F1"; enabled: true; onTriggered: shortcutsDialog.open() }
    Shortcut { sequence: helpAction.keySequence; enabled: helpAction.enabled && workspaceCommandsEnabled; onActivated: helpAction.trigger() }
    Action { id: nextFocusAction; text: qsTr("下一编辑区域"); property string keySequence: "F6"; enabled: !!currentWorkspace; onTriggered: currentWorkspace.cycleFocus(1) }
    Shortcut { sequence: nextFocusAction.keySequence; enabled: nextFocusAction.enabled && workspaceCommandsEnabled; onActivated: nextFocusAction.trigger() }
    Action { id: previousFocusAction; text: qsTr("上一编辑区域"); property string keySequence: "Shift+F6"; enabled: !!currentWorkspace; onTriggered: currentWorkspace.cycleFocus(-1) }
    Shortcut { sequence: previousFocusAction.keySequence; enabled: previousFocusAction.enabled && workspaceCommandsEnabled; onActivated: previousFocusAction.trigger() }

    Rectangle {
        id: workspaceBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 40
        color: Theme.menuBar
        z: 20
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.divider }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 4
            Label { text: qsTr("SubCue"); color: Theme.text; font.bold: true; Layout.rightMargin: 12 }
            MenuButton {
                text: qsTr("工程"); visible: sharedProject !== null
                onClicked: projectMenu.popup(this, 0, height)
                SubMenu {
                    id: projectMenu
                    SubMenu.Entry { text: qsTr("配音任务记录…"); enabled: ttsController && sharedProject && sharedProject.unified && !storageBusy; onTriggered: ttsTasksDialog.open() }
                    SubMenu.Entry { text: qsTr("管理声音包…"); enabled: !!currentWorkspace && voicesController !== null; onTriggered: { if (appWindow.switchWorkspace("voice")) voiceLoader.item.openPackages() } }
                    SubMenu.Entry { text: qsTr("备份已保存的统一工程…"); enabled: sharedProject && sharedProject.unified && sharedProject.path !== "" && !storageBusy; onTriggered: backupDialog.open() }
                    SubMenu.Entry { text: qsTr("恢复工程备份…"); enabled: !storageBusy; onTriggered: restoreSourceDialog.open() }
                    SubMenu.Entry { text: qsTr("恢复未保存的草稿…"); enabled: !storageBusy; onTriggered: { recoveryDialog.projects = sharedProject.recoverableProjects(); recoveryDialog.open() } }
                    SubMenu.Entry {
                        text: qsTr("转换当前旧工程为统一副本…")
                        enabled: sharedProject && sharedProject.active && !sharedProject.unified && !storageBusy
                        onTriggered: {
                            appWindow.requestSaveWithFormat(appRouter.workspace, true, true)
                        }
                    }
                }
            }
            Label { text: appWindow.projectCaption; visible: text !== ""; color: Theme.secondaryText }
            Label { text: sharedProject ? sharedProject.statusText : ""; visible: text !== ""; color: Theme.secondaryText; elide: Text.ElideRight; Layout.fillWidth: true; Layout.maximumWidth: 380; Layout.minimumWidth: 0 }
            SubButton { text: qsTr("取消"); visible: storageBusy; onClicked: sharedProject.cancel() }
            SubButton { text: qsTr("取消等待保存"); visible: sharedProject && sharedProject.savePending; onClicked: sharedProject.cancelPendingSave() }
            MenuButton {
                objectName: "gpuQueueButton"
                text: inferenceQueue ? qsTr("GPU 任务 %1").arg(inferenceQueue.tasks.length) : ""
                visible: inferenceQueue !== null && inferenceQueue.tasks.length > 0
                onClicked: gpuQueueMenu.popup(this, 0, height)
                SubMenu {
                    id: gpuQueueMenu
                    objectName: "gpuQueueMenu"
                    Repeater {
                        model: inferenceQueue ? inferenceQueue.tasks : []
                        delegate: SubMenu.Entry {
                            required property var modelData
                            text: modelData.title + (modelData.state === "running" ? qsTr(" · 执行中") : qsTr(" · 排队 %1").arg(modelData.position))
                            enabled: false
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Repeater {
                model: voiceController ? [{ key: "subtitle", label: qsTr("字幕编辑") }, { key: "roughcut", label: qsTr("自动粗剪") }, { key: "voice", label: qsTr("AI 配音") }] : [{ key: "subtitle", label: qsTr("字幕编辑") }, { key: "roughcut", label: qsTr("自动粗剪") }]
                delegate: MenuButton {
                    required property var modelData
                    text: modelData.label
                    enabled: appRouter.canSwitch
                    font.bold: appRouter.workspace === modelData.key
                    onClicked: appWindow.switchWorkspace(modelData.key)
                    background: Rectangle {
                        color: parent.hovered ? Theme.menuButtonHover : "transparent"
                        Rectangle {
                            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                            height: 2; color: Theme.accent; visible: appRouter.workspace === modelData.key
                        }
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: enabled ? modelData.label + " · Ctrl+" + (modelData.key === "voice" ? "3" : modelData.key === "roughcut" ? "2" : "1") : qsTr("任务进行中，暂时不能切换工作区")
                }
            }
            MenuButton { objectName: "globalSettingsButton"; text: qsTr("设置"); onClicked: appWindow.openSettings(); ToolTip.visible: hovered; ToolTip.text: qsTr("设置 · Ctrl+,") }
            SubBusyIndicator {
                running: Theme.animationsEnabled && (editor.busy || roughCut.busy || storageBusy || (ttsController && ttsController.busy) || (!!quickPanel && quickPanel.generating))
                accent: true
            }
        }
    }

    component WorkspaceLoader: Loader {
        asynchronous: appWindow.deferInitialWorkspace && !appWindow.initialWorkspaceLoaded
        visible: status === Loader.Ready
        onStatusChanged: if (status === Loader.Error && !appWindow.initialWorkspaceLoaded) Qt.exit(1)
    }

    StackLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: workspaceBar.bottom
        anchors.bottom: parent.bottom
        currentIndex: appRouter.workspace === "voice" ? 2 : appRouter.workspace === "roughcut" ? 1 : 0
        WorkspaceLoader {
            id: subtitleLoader
            active: appRouter.workspace === "subtitle"
            source: Qt.resolvedUrl("SubtitleWorkspace.qml")
            onLoaded: {
                active = true
                item.externalModalEditing = Qt.binding(() => appWindow.modalEditing)
                appWindow.initialWorkspaceLoaded = true
                if (sharedProject) item.restoreRecoveryFields(sharedProject.recoveryDrafts.subtitle)
            }
        }
        WorkspaceLoader {
            id: roughLoader
            active: appRouter.workspace === "roughcut"
            source: Qt.resolvedUrl("RoughCutWorkspace.qml")
            onLoaded: {
                active = true
                item.externalModalEditing = Qt.binding(() => appWindow.modalEditing)
                appWindow.initialWorkspaceLoaded = true
            }
        }
        WorkspaceLoader {
            id: voiceLoader
            active: appRouter.workspace === "voice"
            onLoaded: {
                active = true
                appWindow.initialWorkspaceLoaded = true
                if (sharedProject) item.projectView.restoreRecoveryFields(sharedProject.recoveryDrafts.voice)
            }
            source: Qt.resolvedUrl("VoiceWorkspaces.qml")
        }
    }
}
