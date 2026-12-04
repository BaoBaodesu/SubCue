import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: notice
    property string message
    property string actionText
    property bool error: false
    signal actionRequested()
    visible: message !== ""
    implicitHeight: visible ? contents.implicitHeight + 12 : 0
    height: implicitHeight
    color: Theme.panelSecondary
    border.color: error ? Theme.error : Theme.warning
    RowLayout {
        id: contents
        anchors.fill: parent
        anchors.margins: 6
        Label {
            Layout.fillWidth: true
            text: notice.message
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Theme.text
        }
        SubButton { visible: notice.actionText !== ""; text: notice.actionText; onClicked: notice.actionRequested() }
    }
}
