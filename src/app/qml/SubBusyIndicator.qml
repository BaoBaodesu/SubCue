import QtQuick
import QtQuick.Controls

Item {
    id: indicator
    property bool running: false
    property bool accent: false
    implicitWidth: 24
    implicitHeight: 24
    visible: running
    Loader {
        anchors.fill: parent
        // Basic 的透明度动画在过早隐藏后可能继续驱动场景。空闲时直接销毁指示器。
        active: indicator.running
        sourceComponent: BusyIndicator {
            running: true
            palette.dark: indicator.accent ? Theme.accent : indicator.palette.dark
        }
    }
}
