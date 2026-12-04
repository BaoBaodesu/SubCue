import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: workspaces
    readonly property var appWindow: workspaces.Window.window
    readonly property var voicesController: typeof voiceLibrary === "undefined" ? null : voiceLibrary
    readonly property var voiceController: typeof voiceStudio === "undefined" ? null : voiceStudio

    readonly property bool dialogOpen: voiceCreationDialog.visible || voiceLibraryDialog.visible
    VoiceLibraryDialog {
        id: voiceLibraryDialog
        objectName: "voiceLibraryDialog"
        parent: appWindow ? appWindow.contentItem : null
        anchors.centerIn: parent
        cloudOnly: true
        property bool forQuick: false
        controller: voicesController
        preview: typeof audioPreview === "undefined" ? null : audioPreview
        onUseVoice: function(versionId, displayName) {
            if (forQuick) quickPanel.selectVoice(versionId, displayName)
            else if (voiceController && voiceWorkspace.commitPending())
                voiceWorkspace.assignVoice(versionId, voiceController.defaultVoiceVersionId === "" ? "default" : "selected", displayName)
        }
    }
    VoiceCreationPanel {
        id: voiceCreationDialog
        parent: appWindow ? appWindow.contentItem : null
        anchors.centerIn: parent
        controller: typeof voiceCreation === "undefined" ? null : voiceCreation
        preview: typeof audioPreview === "undefined" ? null : audioPreview
        readonly property var workspace: forQuick ? quickPanel : voiceWorkspace
        engineKey: workspace ? workspace.engineKey : ""
        enginePython: workspace ? (forQuick ? (workspace.paths.python || "") : workspace.enginePython) : ""
        modelDirectory: workspace ? (forQuick ? (workspace.paths.directory || "") : workspace.modelDirectory) : ""
        onUseSavedPackage: function(id) {
            if (forQuick) quickPanel.usePackage(id)
            else voiceWorkspace.useNewPackage(id)
        }
    }
    readonly property alias quickView: quickPanel
    readonly property alias projectView: voiceWorkspace
    readonly property var currentView: voiceTabs.currentIndex === 0 && quickPanel.available ? quickPanel : voiceWorkspace
    function openPackages() {
        voiceTabs.currentIndex = 1
        voiceWorkspace.openFreeStudio()
    }
    spacing: 0
    TabBar {
        id: voiceTabs
        visible: quickPanel.available
        Layout.fillWidth: true
        TabButton { text: qsTr("快配") }
        TabButton { text: qsTr("工程配音") }
        onCurrentIndexChanged: {
            if (currentIndex === 1 && quickPanel.audio) quickPanel.audio.stop()
            else if (currentIndex === 0 && typeof voiceAudio !== "undefined") voiceAudio.stop()
        }
    }
    StackLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        currentIndex: quickPanel.available ? voiceTabs.currentIndex : 1
        QuickVoicePanel {
            id: quickPanel
            externalModalEditing: !!appWindow && appWindow.modalDialogOpen
            onCreateVoice: { voiceCreationDialog.forQuick = true; voiceCreationDialog.openCreate() }
            onOpenCloudVoices: {
                if (voicesController) voicesController.setSynthesisModelId(quickPanel.controller.cloudModelId)
                voiceLibraryDialog.forQuick = true
                voiceLibraryDialog.openCloud()
            }
            onManagePackages: { voiceTabs.currentIndex = 1; voiceWorkspace.openFreeStudio() }
            onEditProject: voiceTabs.currentIndex = 1
        }
        VoiceWorkspace {
            id: voiceWorkspace
            externalModalEditing: !!appWindow && appWindow.modalEditing
            externalBlockingDialog: !!appWindow && appWindow.modalDialogOpen
            onRequestVoiceLibrary: voiceWorkspace.openFreeStudio()
            onRequestCloudLibrary: {
                if (voicesController) voicesController.setSynthesisModelId(voiceController.cloudModelId)
                voiceLibraryDialog.forQuick = false
                voiceLibraryDialog.openCloud()
            }
            onRequestVoiceCreation: { voiceCreationDialog.forQuick = false; voiceCreationDialog.openCreate() }
            onRequestReferenceReview: function(versionId, previous) { voiceCreationDialog.forQuick = false; voiceCreationDialog.openReview(versionId, previous) }
            onRequestVoiceVersion: function(packageId) { voiceCreationDialog.forQuick = false; voiceCreationDialog.openVersion(packageId) }
        }
    }
}
