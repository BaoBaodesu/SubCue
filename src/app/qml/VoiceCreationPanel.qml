import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import SubCue

Dialog {
    id: dialog
    objectName: "voiceCreationDialog"
    property var controller: null
    property var preview: null
    property string enginePython: ""
    property string modelDirectory: ""
    property bool auditionStarted: false
    readonly property var languageValues: ["Chinese", "Japanese", "English"]
    title: qsTr("创建声音包")
    modal: true
    width: Math.min(1080, parent ? parent.width - 32 : 1080)
    height: Math.min(760, parent ? parent.height - 32 : 760)
    closePolicy: Popup.CloseOnEscape
    padding: 16

    function openCreate() {
        title = qsTr("创建声音包")
        auditionStarted = false
        if (preview) preview.stop()
        controller.begin()
        open()
    }
    function openVersion(packageId) {
        title = qsTr("新增参考版本")
        auditionStarted = false
        if (preview) preview.stop()
        controller.beginVersion(packageId)
        open()
    }
    onClosed: {
        if (controller && controller.busy) controller.cancel()
        if (preview) preview.stop()
    }
    Connections {
        target: dialog.controller
        function onFinished(success) {
            if (!dialog.visible || !dialog.controller || dialog.controller.busy) return
            if (dialog.controller.creating && dialog.controller.samples.length > 0 && dialog.controller.promptIndex < 0) {
                dialog.controller.analyze()
            } else if (dialog.controller.canAudition && !dialog.auditionStarted) {
                dialog.auditionStarted = true
                dialog.controller.generateAudition(auditionText.text, dialog.enginePython, dialog.modelDirectory, dialog.languageValues[auditionLanguage.currentIndex])
            }
        }
        function onAuditionRequested(path, sha256) { if (dialog.visible && dialog.preview) dialog.preview.play(path, sha256) }
        function onPreviewResetRequested() {
            if (dialog.preview && (dialog.preview.loading || dialog.preview.playing || dialog.preview.paused)) dialog.preview.stop()
        }
        function onPackageSaved(id) { dialog.close() }
    }
    FileDialog {
        id: referenceFiles
        title: qsTr("选择同一说话人的参考音频")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("音频 (*.wav *.flac *.mp3 *.m4a *.ogg)"), qsTr("所有文件 (*)")]
        onAccepted: {
            dialog.auditionStarted = false
            dialog.controller.prepareSamples(selectedFiles, true)
        }
    }

    contentItem: ColumnLayout {
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("导入参考，自动生成试听，再保存"); color: Theme.text; font.bold: true; font.pixelSize: 16; Layout.fillWidth: true }
            SubButton { text: qsTr("关闭"); onClicked: dialog.close() }
        }
        Label { text: qsTr("默认参考用于 Qwen 即时克隆，不是训练模型。原始音频与裁切版本都会保留。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
        SplitView {
            Layout.fillWidth: true; Layout.fillHeight: true
            Rectangle {
                SplitView.preferredWidth: Math.max(310, dialog.width * 0.44)
                SplitView.minimumWidth: 280
                color: Theme.panelSecondary
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 12; spacing: 10
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: qsTr("参考素材"); color: Theme.text; font.bold: true; Layout.fillWidth: true }
                        SubButton {
                            objectName: "importVoiceReferences"; text: qsTr("导入音频"); enabled: dialog.controller && !dialog.controller.busy
                            onClicked: referenceFiles.open()
                        }
                    }
                    Label { text: qsTr("可一次选择多段。正常素材自动处理，默认参考可更改。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    ListView {
                        id: referenceList; objectName: "voiceReferenceList"; Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                        model: dialog.controller ? dialog.controller.samples : []
                        spacing: 12
                        ScrollBar.vertical: SubScrollBar {}
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: referenceList.width; implicitHeight: sampleColumn.implicitHeight + 20
                            color: dialog.controller && dialog.controller.promptIndex === index ? Theme.selection : Theme.panel
                            border.color: dialog.controller && dialog.controller.promptIndex === index ? Theme.accent : Theme.divider
                            ColumnLayout {
                                id: sampleColumn; anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 10; spacing: 7
                                Label {
                                    Layout.fillWidth: true; elide: Text.ElideRight; color: Theme.text
                                    text: qsTr("%1. %2").arg(index + 1).arg((modelData.sourcePath || modelData.referencePath || "").split("/").pop())
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: Theme.fontSizeSmall
                                    color: modelData.error || modelData.transcriptWarning ? Theme.warning : Theme.secondaryText
                                    text: modelData.error || modelData.transcriptWarning || (modelData.analysisCacheHit ? qsTr("分析缓存已复用") : qsTr("音频已准备"))
                                }
                                RowLayout {
                                    SubButton { text: qsTr("参考原音"); enabled: dialog.preview && !modelData.error; onClicked: dialog.preview.play(modelData.referencePath, modelData.referenceSha256) }
                                    SubButton {
                                        objectName: "selectVoiceReference"
                                        text: dialog.controller && dialog.controller.promptIndex === index ? qsTr("默认参考") : qsTr("设为默认")
                                        enabled: dialog.controller && !dialog.controller.busy && !modelData.error
                                        onClicked: dialog.controller.setPrompt(index)
                                    }
                                }
                                SubComboBox {
                                    id: referenceLanguage; objectName: "voiceReferenceLanguage"; Layout.fillWidth: true
                                    enabled: !modelData.error && dialog.controller && !dialog.controller.busy
                                    model: [qsTr("中文"), qsTr("日语"), qsTr("英语")]
                                    currentIndex: Math.max(0, dialog.languageValues.indexOf(modelData.referenceLanguage || "Chinese"))
                                    onActivated: function(languageIndex) { dialog.controller.editTranscript(index, transcript.text, dialog.languageValues[languageIndex]) }
                                }
                                TextArea {
                                    id: transcript; objectName: "voiceReferenceTranscript"; Layout.fillWidth: true; Layout.preferredHeight: 62
                                    text: modelData.transcript || ""; placeholderText: qsTr("与参考音频一致的转写")
                                    wrapMode: TextEdit.Wrap; selectByMouse: true; readOnly: !!modelData.error
                                }
                                SubButton {
                                    objectName: "updateVoiceTranscript"; text: qsTr("更新转写")
                                    enabled: !modelData.error && dialog.controller && !dialog.controller.busy
                                    onClicked: dialog.controller.editTranscript(index, transcript.text, dialog.languageValues[referenceLanguage.currentIndex])
                                }
                            }
                        }
                        Label { anchors.centerIn: parent; visible: referenceList.count === 0; width: parent.width - 24; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter; text: qsTr("导入一段或多段同一说话人的音频"); color: Theme.secondaryText }
                    }
                    SubButton {
                        objectName: "analyzeVoiceReferences"; text: qsTr("重新分析素材")
                        enabled: dialog.controller && !dialog.controller.busy && dialog.controller.samples.length > 0
                        onClicked: { dialog.auditionStarted = false; dialog.controller.analyze() }
                    }
                }
            }
            Rectangle {
                SplitView.fillWidth: true; SplitView.minimumWidth: 320; color: Theme.panel
                ScrollView {
                    id: creationSettingsScroll; objectName: "creationSettingsScroll"
                    anchors.fill: parent; anchors.margins: 14; contentWidth: availableWidth; clip: true
                    ColumnLayout {
                        width: creationSettingsScroll.availableWidth; spacing: 10
                        Label { text: qsTr("真实试听与保存"); color: Theme.text; font.bold: true }
                        Label { text: qsTr("声音包名称"); color: Theme.secondaryText }
                        SubTextField { id: packageName; objectName: "voicePackageName"; Layout.fillWidth: true; text: qsTr("新声音包"); selectByMouse: true }
                        Label { text: qsTr("输出语言"); color: Theme.secondaryText }
                        SubComboBox { id: auditionLanguage; objectName: "creationAuditionLanguage"; Layout.fillWidth: true; model: [qsTr("中文"), qsTr("日语"), qsTr("英语")] }
                        Label { text: qsTr("试听文本"); color: Theme.secondaryText }
                        TextArea {
                            id: auditionText; objectName: "creationAuditionText"; Layout.fillWidth: true; Layout.preferredHeight: 118
                            text: qsTr("这是新建声音包的真实试听。")
                            wrapMode: TextEdit.Wrap; selectByMouse: true
                        }
                        PrimaryButton {
                            objectName: "generateVoiceAudition"; text: qsTr("生成真实试听")
                            enabled: dialog.controller && dialog.controller.canAudition
                            onClicked: {
                                dialog.auditionStarted = true
                                dialog.controller.generateAudition(auditionText.text, dialog.enginePython, dialog.modelDirectory, dialog.languageValues[auditionLanguage.currentIndex])
                            }
                        }
                        RowLayout {
                            SubButton { text: qsTr("播放试听"); enabled: dialog.preview && dialog.controller && dialog.controller.previewPath !== "" && !dialog.controller.busy; onClicked: dialog.preview.play(dialog.controller.previewPath, dialog.controller.previewSha256) }
                            SubButton { text: qsTr("停止"); enabled: dialog.preview && (dialog.preview.playing || dialog.preview.paused); onClicked: dialog.preview.stop() }
                            SubButton { text: qsTr("取消任务"); visible: dialog.controller && dialog.controller.busy; onClicked: dialog.controller.cancel() }
                        }
                        Label {
                            objectName: "voiceCreationStatus"; Layout.fillWidth: true; wrapMode: Text.Wrap
                            color: dialog.controller && dialog.controller.statusIsWarning ? Theme.warning : Theme.secondaryText
                            text: dialog.controller ? dialog.controller.statusText : ""
                        }
                        Label {
                            visible: dialog.controller && dialog.controller.previewDiagnostics.promptCacheSource !== undefined
                            Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.secondaryText; font.pixelSize: Theme.fontSizeSmall
                            text: dialog.controller ? qsTr("真实模型已返回音频 · 参考条件 %1 · 生成后可播放检查").arg(dialog.controller.previewDiagnostics.promptCacheSource) : ""
                        }
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.divider }
                        PrimaryButton {
                            objectName: "saveVoicePackage"; text: qsTr("保存已验证声音包")
                            enabled: dialog.controller && dialog.controller.creating && dialog.controller.verified && !dialog.controller.busy && packageName.text.trim() !== ""
                            onClicked: dialog.controller.savePackage(packageName.text, false)
                        }
                        SubButton {
                            objectName: "saveVoiceDraft"; text: qsTr("保存为未验证草稿")
                            enabled: dialog.controller && dialog.controller.creating && dialog.controller.promptIndex >= 0 && !dialog.controller.busy && packageName.text.trim() !== ""
                            onClicked: dialog.controller.savePackage(packageName.text, true)
                        }
                        Label { text: qsTr("未验证草稿保留参考素材，可稍后生成试听；不会伪称模型训练完成。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
                        SubButton { text: qsTr("配置 Qwen 环境与模型"); onClicked: if (dialog.Window.window) dialog.Window.window.openSettings("voice", "settingsVoicePython") }
                    }
                }
            }
        }
    }
}
