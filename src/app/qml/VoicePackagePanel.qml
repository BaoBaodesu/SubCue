import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import SubCue

ColumnLayout {
    id: panel
    objectName: "voicePackagePanel"
    property var controller: null
    property var library: null
    property var creation: null
    property var preview: null
    property string enginePython: ""
    property string modelDirectory: ""
    property int packageIndex: -1
    property int versionIndex: -1
    property int schemeIndex: -1
    property bool showArchived: false
    property var filteredPackages: []
    property string selectedPackageId: ""
    property string loadedPackageId: ""
    readonly property var currentPackage: packageIndex >= 0 && packageIndex < filteredPackages.length ? filteredPackages[packageIndex] : ({})
    readonly property var versions: library ? library.versions : []
    readonly property var currentVersion: versionIndex >= 0 && versionIndex < versions.length ? versions[versionIndex] : ({})
    readonly property var schemes: currentVersion.schemes || []
    readonly property var currentScheme: schemeIndex >= 0 && schemeIndex < schemes.length ? schemes[schemeIndex] : ({})
    readonly property var languageValues: ["Chinese", "Japanese", "English"]
    signal useVoice(string versionId, string displayName, string schemeId, string bindingId)
    signal createRequested()
    signal createVersionRequested(string packageId)
    signal reviewRequested(string versionId)
    signal openEngineSettings()

    spacing: 10
    function refreshPackages() {
        if (!controller) return
        filteredPackages = (controller.packages || []).filter(function(row) {
            return row.name.toLowerCase().indexOf(packageSearch.text.toLowerCase()) >= 0
        })
        const index = filteredPackages.findIndex(function(row) { return row.id === selectedPackageId })
        packageIndex = selectedPackageId === "" ? (filteredPackages.length ? 0 : -1) : index
        if (packageIndex >= 0) {
            selectedPackageId = filteredPackages[packageIndex].id
            if (library && loadedPackageId !== selectedPackageId) {
                loadedPackageId = selectedPackageId
                library.refresh(selectedPackageId, showArchived)
                versionIndex = -1
                schemeIndex = -1
            }
        }
    }
    function selectPackage(index) {
        if (!library || index < 0 || index >= filteredPackages.length) return
        selectedPackageId = filteredPackages[index].id
        loadedPackageId = selectedPackageId
        library.refresh(filteredPackages[index].id, showArchived)
        versionIndex = -1
        schemeIndex = -1
    }
    function refreshAfterOperation(success) {
        if (!success) return
        if (controller) controller.refresh(showArchived)
        if (library) library.refresh(currentPackage.id || "", showArchived)
    }
    Component.onCompleted: if (controller) controller.refresh(showArchived)
    Connections {
        target: panel.controller
        function onChanged() { panel.refreshPackages() }
        function onFinished(success) { panel.refreshAfterOperation(success) }
    }
    Connections {
        target: panel.library
        function onAuditionResetRequested() {
            if (panel.preview && (panel.preview.loading || panel.preview.playing || panel.preview.paused)) panel.preview.stop()
        }
        function onChanged() {
            if (panel.versionIndex < 0 || panel.versionIndex >= panel.versions.length) {
                const defaultId = panel.currentPackage.defaultVersionId || ""
                const index = panel.versions.findIndex(function(row) { return row.id === defaultId })
                panel.versionIndex = index >= 0 ? index : (panel.versions.length ? 0 : -1)
            }
            if (panel.schemeIndex < 0 || panel.schemeIndex >= panel.schemes.length) {
                const defaultId = panel.currentVersion.defaultSchemeId || ""
                const index = panel.schemes.findIndex(function(row) { return row.id === defaultId })
                panel.schemeIndex = index >= 0 ? index : (panel.schemes.length ? 0 : -1)
            }
        }
    }
    Connections {
        target: panel.creation
        function onAuditionRequested(path, sha256) { if (panel.preview) panel.preview.play(path, sha256) }
        function onPreviewResetRequested() {
            if (panel.preview && (panel.preview.loading || panel.preview.playing || panel.preview.paused)) panel.preview.stop()
        }
        function onPackageSaved(id) {
            panel.selectedPackageId = id
            panel.loadedPackageId = ""
        }
    }
    FileDialog {
        id: importDialog
        title: qsTr("导入 SubCue 声音包")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("SubCue 声音包 (*.scvoice)")]
        onAccepted: if (panel.controller) panel.controller.importPackage(selectedFile)
    }
    FileDialog {
        id: exportDialog
        title: qsTr("导出 SubCue 声音包")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("SubCue 声音包 (*.scvoice)")]
        defaultSuffix: "scvoice"
        onAccepted: if (panel.controller) panel.controller.exportPackage(panel.currentPackage.id, selectedFile)
    }

    Label { text: qsTr("声音包保存参考与版本，不包含共享基础模型。试听无需先保存声音。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
    RowLayout {
        Layout.fillWidth: true
        SubButton { objectName: "createVoicePackageButton"; text: qsTr("创建声音包"); onClicked: panel.createRequested() }
        SubButton { text: qsTr("导入"); enabled: panel.controller && !panel.controller.busy; onClicked: importDialog.open() }
        SubButton { text: qsTr("导出"); enabled: panel.controller && !panel.controller.busy && !!panel.currentPackage.id; onClicked: exportDialog.open() }
    }
    SubTextField { id: packageSearch; objectName: "voicePackageSearch"; Layout.fillWidth: true; placeholderText: qsTr("搜索声音包"); onTextChanged: panel.refreshPackages() }
    SubComboBox {
        id: packageSelector; objectName: "voicePackageSelector"; Layout.fillWidth: true
        model: panel.filteredPackages.map(function(row) { return row.name + (row.archived ? qsTr(" · 已停用") : "") })
        currentIndex: panel.packageIndex
        onActivated: function(index) { panel.selectPackage(index) }
    }
    SubCheckBox { text: qsTr("显示已停用声音包"); checked: panel.showArchived; onToggled: { panel.showArchived = checked; if (panel.controller) panel.controller.refresh(checked) } }
    Label { visible: !panel.currentPackage.id; text: qsTr("还没有声音包。创建或导入后，可在多个工程中复用。"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
    SubButton { id: manageButton; text: qsTr("管理当前声音包"); visible: !!panel.currentPackage.id; checkable: true; Layout.fillWidth: true }
    ColumnLayout {
        visible: manageButton.checked
        Layout.fillWidth: true
        SubTextField { id: packageName; Layout.fillWidth: true; placeholderText: qsTr("声音包名称"); text: panel.currentPackage.name || ""; selectByMouse: true }
        TextArea { id: packageDescription; Layout.fillWidth: true; Layout.preferredHeight: 52; text: panel.currentPackage.description || ""; placeholderText: qsTr("用途、语气或备注"); wrapMode: TextEdit.Wrap; selectByMouse: true }
        SubButton { text: qsTr("保存名称与说明"); enabled: panel.controller && !panel.controller.busy && packageName.text.trim() !== ""; onClicked: panel.controller.renamePackage(panel.currentPackage.id, packageName.text, packageDescription.text) }
        SubButton { text: qsTr("新增参考版本"); enabled: panel.controller && !panel.controller.busy && panel.creation && !panel.creation.busy && !panel.currentPackage.archived; onClicked: panel.createVersionRequested(panel.currentPackage.id) }
        RowLayout {
            SubButton { text: panel.currentPackage.archived ? qsTr("恢复声音包") : qsTr("停用声音包"); enabled: panel.controller && !panel.controller.busy; onClicked: panel.controller.setArchived(panel.currentPackage.id, !panel.currentPackage.archived) }
            SubButton { text: qsTr("设为默认版本"); enabled: panel.controller && !panel.controller.busy && !!panel.currentVersion.id && !panel.currentPackage.archived; onClicked: panel.controller.setDefaultVersion(panel.currentPackage.id, panel.currentVersion.id) }
        }
    }
    Label { text: qsTr("声音版本"); color: Theme.secondaryText }
    SubComboBox {
        id: versionSelector; objectName: "voicePackageVersionSelector"; Layout.fillWidth: true
        enabled: !!panel.currentVersion.id && panel.library && !panel.library.busy
        model: panel.versions.map(function(row) { return qsTr("版本 %1 · %2").arg(row.versionNo).arg((row.metadata.verification && row.metadata.verification.state) || "legacy") })
        currentIndex: panel.versionIndex
        onActivated: function(index) {
            panel.versionIndex = index
            panel.schemeIndex = panel.schemes.findIndex(function(row) { return row.id === panel.currentVersion.defaultSchemeId })
        }
    }
    Label { text: qsTr("参考方案 · 参考语言与输出语言独立"); color: Theme.secondaryText; wrapMode: Text.Wrap; Layout.fillWidth: true }
    SubComboBox {
        id: schemeSelector; objectName: "voicePackageSchemeSelector"; Layout.fillWidth: true
        enabled: !!panel.currentScheme.id
        model: panel.schemes.map(function(row) { return row.name + " · " + row.language })
        currentIndex: panel.schemeIndex
        onActivated: function(index) { panel.schemeIndex = index }
    }
    Label {
        visible: !!panel.currentScheme.id; Layout.fillWidth: true; maximumLineCount: 3; elide: Text.ElideRight; wrapMode: Text.Wrap
        color: (panel.currentScheme.transcript || "").trim() ? Theme.secondaryText : Theme.warning
        text: (panel.currentScheme.transcript || "").trim() ? panel.currentScheme.transcript : qsTr("此参考方案缺少转写，不能用于 Qwen ICL 克隆。")
    }
    RowLayout {
        visible: !!panel.currentScheme.id
        Label {
            color: panel.currentScheme.transcriptConfirmed ? Theme.secondaryText : Theme.warning
            text: panel.currentScheme.transcriptConfirmed ? qsTr("本片段已核对") : qsTr("本片段待核对")
        }
        SubButton {
            objectName: "reviewVoicePackageReferences"
            text: qsTr("补核对…")
            enabled: panel.creation && !panel.creation.busy && !panel.currentPackage.archived
            onClicked: panel.reviewRequested(panel.currentVersion.id)
        }
    }
    Label { text: qsTr("试听文本"); color: Theme.secondaryText }
    TextArea {
        id: freeText; objectName: "freeVoiceText"; Layout.fillWidth: true; Layout.preferredHeight: 104
        text: qsTr("今天的天空很晴朗，我们一起去湖边散步。")
        placeholderText: qsTr("输入要合成的文本，不修改工程文稿")
        wrapMode: TextEdit.Wrap; selectByMouse: true
    }
    SubComboBox {
        id: freeLanguage; objectName: "freeVoiceLanguage"; Layout.fillWidth: true
        model: [qsTr("中文"), qsTr("日语"), qsTr("英语")]
        enabled: panel.creation && !panel.creation.busy
    }
    RowLayout {
        Layout.fillWidth: true
        PrimaryButton {
            id: generateFree; objectName: "generateFreeVoice"
            text: panel.creation && panel.creation.busy ? qsTr("正在生成…") : qsTr("生成真实试听")
            enabled: panel.creation && !panel.creation.busy && !!panel.currentScheme.transcriptConfirmed && freeText.text.trim() !== "" && !panel.currentPackage.archived
            onClicked: panel.creation.generateFromVersion(panel.currentVersion, panel.schemeIndex, freeText.text, panel.languageValues[freeLanguage.currentIndex], panel.enginePython, panel.modelDirectory)
        }
        SubButton { text: qsTr("取消"); visible: panel.creation && panel.creation.busy; onClicked: panel.creation.cancel() }
    }
    RowLayout {
        SubButton { text: qsTr("播放试听"); enabled: panel.preview && panel.creation && panel.creation.previewPath !== "" && !panel.creation.busy; onClicked: panel.preview.play(panel.creation.previewPath, panel.creation.previewSha256) }
        SubButton { text: qsTr("停止"); enabled: panel.preview && (panel.preview.playing || panel.preview.paused); onClicked: panel.preview.stop() }
        SubButton {
            text: qsTr("用于当前工程"); enabled: !!panel.currentVersion.id && !panel.currentPackage.archived
            onClicked: {
                const bindings = panel.currentVersion.bindings || []
                const binding = bindings.find(function(row) { return row.engine === "qwen-local" }) || ({})
                panel.useVoice(panel.currentVersion.id, panel.currentPackage.name, panel.currentScheme.id || "", binding.id || "")
            }
        }
    }
    Label {
        objectName: "voicePackageStatus"; Layout.fillWidth: true; wrapMode: Text.Wrap
        color: panel.creation && panel.creation.statusIsWarning ? Theme.warning : Theme.secondaryText
        text: panel.creation ? panel.creation.statusText : (panel.controller ? panel.controller.statusText : "")
    }
    Label {
        visible: panel.creation && panel.creation.previewDiagnostics.promptCacheSource !== undefined
        Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.secondaryText; font.pixelSize: Theme.fontSizeSmall
        text: panel.creation ? qsTr("参考条件：%1 · 模型进程复用，未重新提取相同特征").arg(panel.creation.previewDiagnostics.promptCacheSource) : ""
    }
    SubButton { text: qsTr("Qwen 环境与模型设置"); onClicked: panel.openEngineSettings() }
}
