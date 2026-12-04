import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

MenuButton {
    id: control
    required property var cloud
    required property var tasks
    property var localChoices: []
    property var selectModel: null
    property string activeModel: ""
    property var voiceController: null
    property string voiceEngine: ""
    text: qsTr("模型服务 ▾")
    objectName: "cloudQuickSwitch"
    function activateChoice(taskId, target) {
        if (!tasks.some(task => task.id === taskId)
            || !localChoices.concat(cloud.readyChoices(taskId)).some(model => model.id === target)) return false
        if (selectModel) selectModel(target)
        else if (!cloud.switchTask(taskId, target)) { failure.open(); return false }
        return true
    }
    onClicked: menu.popup(control, 0, height)
    SubMenu {
        id: menu
        Instantiator {
            model: control.tasks
            onObjectAdded: (index, object) => menu.insertMenu(index, object)
            onObjectRemoved: (index, object) => menu.removeMenu(object)
            SubMenu {
                id: taskMenu
                objectName: "cloudTaskMenu_" + modelData.id
                required property var modelData
                readonly property var choices: {
                    control.cloud.models; control.cloud.accounts; control.cloud.tests
                    return control.localChoices.concat(control.cloud.readyChoices(modelData.id))
                }
                readonly property var binding: control.cloud.bindings.find(row => row.taskId === modelData.id) || ({})
                readonly property var groups: {
                    const rows = []
                    for (const choice of choices) {
                        const key = choice.accountId || ""
                        let group = rows.find(value => value.id === key)
                        if (!group) {
                            const account = control.cloud.accounts.find(row => row.id === key)
                            group = {id: key, name: account ? account.name : qsTr("本地模型"), models: []}
                            rows.push(group)
                        }
                        group.models.push(choice)
                    }
                    return rows
                }
                title: modelData.id === "speechRecognition" ? qsTr("语音识别（字幕与粗剪共用）") : modelData.name
                SubMenu.Entry { enabled: false; text: { control.cloud.accounts; control.cloud.models; control.cloud.bindings; control.cloud.tests; return control.cloud.taskStatus(taskMenu.modelData.id) } }
                Instantiator {
                    model: taskMenu.groups
                    onObjectAdded: (index, object) => taskMenu.insertMenu(index + 1, object)
                    onObjectRemoved: (index, object) => taskMenu.removeMenu(object)
                    SubMenu {
                        id: supplierMenu
                        required property var modelData
                        title: modelData.name
                        Instantiator {
                            model: supplierMenu.modelData.models
                            onObjectAdded: (index, object) => supplierMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => supplierMenu.removeItem(object)
                            SubMenu.Entry {
                                required property var modelData
                                objectName: "cloudTaskChoice_" + taskMenu.modelData.id + "_" + modelData.id
                                text: {
                                    const prefix = supplierMenu.title + " / "
                                    return modelData.name.startsWith(prefix) ? modelData.name.substring(prefix.length) : modelData.name
                                }
                                checkable: true
                                checked: (control.selectModel ? control.activeModel : taskMenu.binding.target) === modelData.id
                                onTriggered: control.activateChoice(taskMenu.modelData.id, modelData.id)
                            }
                        }
                    }
                }
            }
        }
        MenuSeparator {}
        SubMenu.Entry {
            visible: !!control.voiceController && (control.voiceEngine === "gpt" || control.voiceEngine === "cloud")
            text: qsTr("默认语速…")
            onTriggered: {
                speedDialog.engine = control.voiceEngine
                speed.value = control.voiceController.defaultSpeed(speedDialog.engine)
                speedDialog.open()
            }
        }
        SubMenu.Entry { text: qsTr("管理模型…"); onTriggered: control.Window.window.openSettings("cloud", "") }
    }
    SubDialog {
        id: speedDialog
        property string engine
        title: qsTr("默认语速")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 320
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: if (control.voiceController) control.voiceController.setDefaultSpeed(engine, speed.value)
        RowLayout {
            Slider {
                id: speed
                from: 0.5; to: 2; value: 1; stepSize: 0.05
                Layout.fillWidth: true
                Accessible.name: qsTr("默认语速")
            }
            Label { text: speed.value.toFixed(2) + "×"; color: Theme.text }
            SubButton { text: qsTr("重置"); onClicked: speed.value = 1 }
        }
    }
    SubDialog {
        id: failure; parent: Overlay.overlay; modal: true; title: qsTr("未切换模型"); standardButtons: Dialog.Ok
        Label { width: Math.min(360, control.Window.window.width - 64); wrapMode: Text.Wrap; color: Theme.text; text: control.cloud.status; textFormat: Text.PlainText }
    }
}
