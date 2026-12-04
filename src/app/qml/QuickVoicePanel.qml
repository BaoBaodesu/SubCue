import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import SubCue

Item {
    id: panel
    readonly property bool available: typeof quickVoiceStudio !== "undefined"
    readonly property var controller: available ? quickVoiceStudio : null
    readonly property var audio: available ? quickVoiceAudio : null
    readonly property var tasks: available ? quickVoiceTasks : null
    readonly property var session: available ? quickVoiceSession : null
    readonly property var packages: typeof voicePackages === "undefined" ? null : voicePackages
    readonly property var player: typeof audioPreview === "undefined" ? null : audioPreview
    readonly property string engineKey: controller ? (controller.sessionState.quickEngine || "qwen") : "qwen"
    readonly property bool modalEditing: importVoice.visible || saveWav.visible || gaps.visible || clearDraft.visible || versions.visible || cloudConfirmation.visible
    property bool externalModalEditing: false
    readonly property bool textEditing: manuscript.activeFocus
    readonly property bool generating: !!tasks && tasks.busy
    readonly property bool busy: generating || (controller && controller.modifying && !controller.checkingLocal)
    readonly property var summary: {
        if (!controller) return ({total: 0, missing: 0, stale: 0, problems: []})
        controller.statusText; controller.selected
        return controller.exportSummary()
    }
    readonly property bool ready: summary.total > 0 && summary.missing + summary.stale === 0
    property var paths: ({})
    property string pendingPackage: ""
    property string pendingVersion: ""
    property string pendingVoiceName: ""
    property bool completedOnly: false
    readonly property var commandActions: []
    function captureSession() {
        if (controller && session && session.active && !manuscript.inputMethodComposing && manuscript.text !== controller.draftText())
            controller.setDraftText(manuscript.text)
    }
    function saveDraft() {
        captureSession()
        if (session && session.active) session.saveVoiceDraft()
    }
    function cycleFocus(direction) {
        const targets = [manuscript, panel.engineKey === "cloud" ? quickCloudVoicesButton : voicePicker,
                         generateButton.enabled ? generateButton : compareButton]
                        .filter(item => item.visible && item.enabled)
        if (!targets.length) return
        const current = targets.findIndex(item => item.activeFocus)
        const next = current < 0 ? 0 : (current + direction + targets.length) % targets.length
        targets[next].forceActiveFocus()
    }
    function openMediaDialog() { importVoice.open() }
    function openScriptDialog() { manuscript.forceActiveFocus() }
    function requestExport() {
        if (busy || !audio || audio.busy || summary.total === 0) return
        if (!ready) gaps.open()
        else { completedOnly = false; saveWav.open() }
    }
    function shortcutSuppressed() { return textEditing || modalEditing }
    signal createVoice()
    signal openCloudVoices()
    signal managePackages()
    signal editProject()

    function reload() {
        if (!controller || !session.active) return
        const previous = paths
        if (engineKey === "cloud") return
        paths = controller.localPaths(engineKey)
        if (paths.python && paths.directory && (previous.python !== paths.python || previous.directory !== paths.directory))
            controller.checkLocal(engineKey, paths.python, paths.directory)
        if (packages) packages.refresh()
    }
    function usePackage(id) {
        pendingPackage = id
        if (packages) packages.refresh()
    }
    function selectVoice(version, name) {
        if (controller.modifying) { pendingVersion = version; pendingVoiceName = name; return }
        controller.bindVoiceVersion(version, "default", name)
    }
    function generate(scope) {
        if (manuscript.inputMethodComposing) return
        captureSession()
        if (!controller || !session.active) return
        if (engineKey === "cloud") {
            cloudConfirmation.repeatPaid = false
            cloudConfirmation.scope = scope
            controller.prepareFlash(scope, Number(quickBudget.text), false)
        } else controller.generateWhenReady(engineKey, paths.python || "", paths.directory || "", scope)
    }
    Timer { id: manuscriptDelay; interval: 300; onTriggered: panel.captureSession() }
    Shortcut { sequence: "Ctrl+Return"; enabled: panel.visible && !panel.modalEditing && !panel.busy; onActivated: panel.generate("invalid") }
    Shortcut { sequence: "Space"; enabled: panel.visible && !panel.shortcutSuppressed() && panel.ready; onActivated: { panel.audio.setActive(true); panel.audio.prepare(false) } }
    onVisibleChanged: if (visible) reload(); else captureSession()
    onEngineKeyChanged: if (visible) { paths = ({}); reload() }
    Component.onCompleted: {
        if (visible) reload()
        if (controller) manuscript.text = controller.draftText()
    }
    Connections { target: typeof editor === "undefined" ? null : editor; function onSettingsChanged() { panel.reload() } }
    Connections {
        target: panel.packages
        function onChanged() {
            if (panel.packages.busy || !panel.pendingPackage) return
            const row = panel.packages.packages.find(item => item.id === panel.pendingPackage)
            if (!row || !row.defaultVersionId) return
            panel.pendingPackage = ""
            panel.selectVoice(row.defaultVersionId, row.name)
        }
    }
    SubDialog {
        id: cloudConfirmation
        property string scope: "invalid"
        property bool repeatPaid: false
        anchors.centerIn: parent
        modal: true
        title: qsTr("确认云端生成")
        width: Math.min(530, panel.width - 32)
        onRejected: panel.controller.discardFlash()
        contentItem: ColumnLayout {
            Label {
                readonly property var estimate: panel.controller ? panel.controller.flashPreview : ({})
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: qsTr("业务空间 %1 · 发送 %2 句 · 复用 %3 句").arg(estimate.workspace || "").arg(estimate.sendCount || 0).arg(estimate.reused || 0)
            }
            SubTextField {
                id: quickBudget
                text: "1.00"
                Accessible.name: qsTr("本次费用软预算，元")
                validator: DoubleValidator { bottom: 0.01; decimals: 2; locale: "C" }
            }
            SubCheckBox {
                text: qsTr("本次忽略已有版本，再次付费生成")
                checked: cloudConfirmation.repeatPaid
                enabled: !panel.busy && quickBudget.acceptableInput
                onClicked: {
                    cloudConfirmation.repeatPaid = checked
                    panel.controller.prepareFlash(cloudConfirmation.scope, Number(quickBudget.text), checked)
                }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: panel.controller ? panel.controller.statusText : ""; color: Theme.secondaryText }
        }
        footer: SubDialog.Footer {
            PrimaryButton {
                text: qsTr("确认生成")
                enabled: panel.controller && !panel.busy && quickBudget.acceptableInput && panel.controller.flashPreview.rows !== undefined
                onClicked: {
                    panel.controller.confirmFlash(Number(quickBudget.text))
                    if (panel.controller.flashPreview.rows === undefined) cloudConfirmation.close()
                }
            }
            SubButton { text: qsTr("取消"); onClicked: cloudConfirmation.reject() }
        }
    }
    Connections {
        target: panel.controller
        function onBeforeQuickBatchMerge() {
            if (manuscript.activeFocus && manuscript.inputMethodComposing) Qt.inputMethod.commit()
            manuscriptDelay.stop()
            panel.captureSession()
        }
        function onAuditionRequested(path, sha256) { if (panel.player) panel.player.play(path, sha256) }
        function onChanged() {
            if (panel.visible && panel.engineKey === "cloud" && panel.controller.flashPreview.rows !== undefined && !cloudConfirmation.visible)
                cloudConfirmation.open()
            if (!panel.controller.modifying && panel.pendingVersion) {
                const version = panel.pendingVersion
                panel.pendingVersion = ""
                panel.selectVoice(version, panel.pendingVoiceName)
            }
            if (!manuscript.activeFocus && manuscript.text !== panel.controller.draftText())
                manuscript.text = panel.controller.draftText()
        }
    }
    Connections {
        target: typeof voiceStudio === "undefined" ? null : voiceStudio
        function onQuickDraftAppended() { panel.editProject() }
    }
    FileDialog {
        id: importVoice
        title: qsTr("导入声音包")
        nameFilters: [qsTr("SubCue 声音包 (*.scvoice)")]
        onAccepted: panel.packages.importPackage(selectedFile)
    }
    FileDialog {
        id: saveWav
        title: qsTr("保存配音 WAV")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "wav"
        nameFilters: [qsTr("WAV 音频 (*.wav)")]
        onAccepted: panel.audio.exportWav(selectedFile, false, false, false, panel.completedOnly)
    }
    SubDialog {
        id: versions
        anchors.centerIn: parent
        modal: true
        title: qsTr("比较配音版本")
        width: Math.min(620, panel.width - 32)
        height: Math.min(440, panel.height - 32)
        standardButtons: Dialog.Close
        onOpened: panel.controller.loadCandidates()
        contentItem: ColumnLayout {
            SubComboBox {
                Layout.fillWidth: true
                Accessible.name: qsTr("选择要比较的句子")
                model: panel.controller
                textRole: "body"
                valueRole: "segmentId"
                currentIndex: panel.controller ? indexOfValue(panel.controller.selectedId) : -1
                onActivated: function(index) { panel.controller.select(panel.controller.segmentIdAt(index)) }
            }
            Label {
                Layout.fillWidth: true
                visible: panel.controller && panel.controller.candidates.length === 0
                text: qsTr("当前句没有候选版本。生成配音后可在这里试听并比较。")
                color: Theme.secondaryText
                wrapMode: Text.Wrap
            }
            SubButton { text: qsTr("试听已采用版本"); enabled: panel.controller && !!(panel.controller.selected.selectedTake || {}).id; onClicked: panel.controller.auditionSelectedTake() }
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                model: panel.controller ? panel.controller.candidates : []
                delegate: RowLayout {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    Label { text: qsTr("版本 %1").arg(index + 1); Layout.fillWidth: true; color: Theme.text }
                    SubButton { text: qsTr("试听"); onClicked: panel.player.play(modelData.path, modelData.sha256) }
                    SubButton {
                        text: qsTr("采用此版本")
                        enabled: panel.controller && panel.controller.candidateIsCurrent(modelData.id)
                        onClicked: panel.controller.applyCandidate(modelData.id)
                    }
                }
            }
        }
    }
    SubDialog {
        id: clearDraft
        anchors.centerIn: parent
        modal: true
        title: qsTr("清空当前快配草稿？")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: panel.controller.clearQuickDraft()
    }
    SubDialog {
        id: gaps
        anchors.centerIn: parent
        modal: true
        title: qsTr("还有句子需要补齐")
        width: Math.min(560, panel.width - 32)
        height: Math.min(340, panel.height - 32)
        contentItem: ColumnLayout {
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                model: panel.summary.problems
                delegate: Label {
                    required property var modelData
                    width: ListView.view.width
                    wrapMode: Text.Wrap; textFormat: Text.PlainText
                    text: modelData.text + " · " + modelData.reason
                }
            }
            RowLayout {
                PrimaryButton { text: qsTr("生成缺失句"); onClicked: { gaps.close(); panel.generate("invalid") } }
                SubButton { text: qsTr("采用有效结果"); onClicked: { gaps.close(); panel.controller.applySafeCandidates(false) } }
                SubButton {
                    text: qsTr("仅导出已完成部分")
                    enabled: panel.summary.total > panel.summary.missing + panel.summary.stale
                    onClicked: { gaps.close(); panel.completedOnly = true; saveWav.open() }
                }
            }
        }
    }
    ColumnLayout {
        enabled: !panel.modalEditing && !panel.externalModalEditing
        anchors.fill: parent
        anchors.margins: 20
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("文稿"); color: Theme.text; font.bold: true; Layout.fillWidth: true }
            SubButton { text: qsTr("清空草稿…"); enabled: panel.session && panel.session.active && !panel.busy && manuscript.length > 0; onClicked: clearDraft.open() }
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            SubTextField.MultiLine {
                id: manuscript
                textFormat: TextEdit.PlainText
                objectName: "quickVoiceManuscript"
                Accessible.name: qsTr("快配文稿")
                placeholderText: qsTr("输入或粘贴要配音的文字")
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                readOnly: !panel.session || !panel.session.active || (panel.controller.modifying && !panel.controller.checkingLocal)
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: panel.engineKey === "cloud" ? quickCloudVoicesButton : voicePicker
                onTextChanged: if (activeFocus && !readOnly && !inputMethodComposing) manuscriptDelay.restart()
                onInputMethodComposingChanged: if (!inputMethodComposing && activeFocus && !readOnly) manuscriptDelay.restart()
                onActiveFocusChanged: if (!activeFocus) panel.captureSession()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            SubComboBox {
                id: voicePicker
                Accessible.name: qsTr("快配音色")
                KeyNavigation.backtab: manuscript
                Layout.fillWidth: true
                textRole: "name"
                visible: panel.engineKey !== "cloud"
                model: panel.packages ? panel.packages.packages.filter(row => !!row.defaultVersionId) : []
                currentIndex: panel.controller ? model.findIndex(row => row.defaultVersionId === panel.controller.defaultVoiceVersionId) : -1
                enabled: panel.session && panel.session.active && !panel.busy
                onActivated: function(index) {
                    const row = model[index]
                    panel.selectVoice(row.defaultVersionId, row.name)
                }
            }
            SubButton { text: qsTr("用自己的录音创建"); visible: panel.engineKey !== "cloud"; enabled: panel.session && panel.session.active && !panel.busy; onClicked: panel.createVoice() }
            SubButton { text: qsTr("导入声音包…"); visible: panel.engineKey !== "cloud"; enabled: panel.packages && !panel.packages.busy && !panel.busy; onClicked: importVoice.open() }
            SubButton {
                text: qsTr("管理声音包…")
                visible: panel.engineKey !== "cloud" && panel.packages && panel.packages.packages.length > 0
                enabled: !panel.busy
                onClicked: panel.managePackages()
            }
            SubButton {
                id: quickCloudVoicesButton
                text: qsTr("选择云端音色…")
                visible: panel.engineKey === "cloud"
                enabled: !panel.busy
                KeyNavigation.backtab: manuscript
                onClicked: panel.openCloudVoices()
            }
            CloudTaskMenu {
                visible: typeof editor !== "undefined"
                cloud: editor.cloudSettings
                tasks: [{id: "speechSynthesis", name: qsTr("配音模型")}]
                localChoices: [{id: "qwen", name: "Qwen3-TTS"}, {id: "index", name: "IndexTTS 2.5"}, {id: "gpt", name: "GPT-SoVITS"}]
                activeModel: panel.engineKey === "cloud" ? (panel.controller ? panel.controller.cloudModelId : "") : panel.engineKey
                voiceController: panel.controller
                voiceEngine: panel.engineKey
                enabled: panel.session && panel.session.active && !panel.busy
                selectModel: function(id) {
                    panel.captureSession()
                    if (id === "qwen" || id === "index" || id === "gpt") panel.controller.chooseQuickEngine(id)
                    else panel.controller.chooseCloudModel(id)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: !panel.session ? "" : !panel.session.active ? panel.session.statusText
                  : panel.generating ? panel.tasks.statusText
                  : panel.summary.total === 0 ? qsTr("输入文稿后即可开始。")
                  : !panel.controller.defaultVoiceVersionId ? (panel.engineKey === "cloud"
                      ? qsTr("请先选择云端音色。") : qsTr("请先选择音色，或创建、导入声音包。"))
                  : panel.controller.statusText
        }
        RowLayout {
            Layout.fillWidth: true
            PrimaryButton {
                id: generateButton
                objectName: "quickVoiceGenerate"
                text: panel.generating ? qsTr("生成中…") : qsTr("生成配音")
                enabled: panel.session && panel.session.active && !panel.busy && panel.summary.total > 0 && !!panel.controller.defaultVoiceVersionId
                onClicked: panel.generate("invalid")
            }
            SubButton { text: qsTr("取消"); visible: panel.busy || (panel.controller && panel.controller.checkingLocal); onClicked: if (panel.generating) panel.tasks.cancel(); else panel.controller.cancel() }
            SubButton { id: compareButton; text: qsTr("比较版本…"); enabled: !panel.busy && panel.summary.total > 0; onClicked: versions.open() }
            SubButton { text: qsTr("试听整段"); enabled: panel.ready && !panel.busy && !panel.audio.busy; onClicked: { panel.audio.setActive(true); panel.audio.prepare(false) } }
            SubButton {
                text: qsTr("导出 WAV…")
                enabled: panel.summary.total > 0 && !panel.busy && !panel.audio.busy
                onClicked: panel.requestExport()
            }
            Item { Layout.fillWidth: true }
            SubButton {
                text: typeof projectSession !== "undefined" && projectSession.path
                      ? qsTr("添加到「%1」末尾").arg(projectSession.path.replace(/\\/g, "/").split("/").pop())
                      : qsTr("添加到工程末尾")
                enabled: panel.summary.total > 0 && !panel.busy && typeof voiceStudio !== "undefined" && !voiceStudio.modifying
                onClicked: voiceStudio.appendQuickDraft(panel.controller)
            }
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: panel.generating
            from: 0; to: panel.tasks ? Math.max(1, panel.tasks.total) : 1
            value: panel.tasks ? panel.tasks.completed : 0
            Accessible.name: qsTr("已完成句数")
        }
        Label {
            visible: panel.audio && !!panel.audio.statusText
            text: panel.audio ? panel.audio.statusText : ""
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.secondaryText
        }
        VoicePreviewTransport {
            player: panel.player
            sourceTitle: qsTr("快配试听")
            preparing: !!panel.audio && panel.audio.preparing
            onStopRequested: if (panel.audio) panel.audio.stop()
        }
    }
}
