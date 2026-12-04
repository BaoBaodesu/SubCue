import QtQuick
import QtQuick.Controls

// 普通深色按钮：精确对应 Theme 按钮色 Normal/Hover/Pressed/Disabled。
Button {
    id: control

    implicitHeight: 30
    leftPadding: 16
    rightPadding: 16
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSize
    hoverEnabled: true
    property string shortcutHint: action ? (action.keySequence || String(action.shortcut || "")) : ""
    ToolTip.visible: hovered && shortcutHint !== ""
    ToolTip.delay: 600
    ToolTip.text: shortcutHint !== "" ? (text + "  " + shortcutHint) : text

    contentItem: Text {
        text: control.text
        font: control.font
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: control.enabled ? (control.highlighted ? Theme.accentText : Theme.text) : Theme.disabledText
    }

    background: Rectangle {
        radius: Theme.radiusButton
        border.width: 1
        border.color: control.visualFocus ? (control.highlighted ? Theme.text : Theme.focusBorder)
                    : !control.enabled ? Theme.border
                    : control.highlighted ? Theme.accent
                    : control.down ? Theme.buttonPressed : control.hovered ? Theme.buttonHoverBorder : Theme.buttonBorder
        color: !control.enabled ? Theme.buttonDisabled
             : control.highlighted ? (control.down ? Theme.accentPressed : control.hovered ? Theme.accentHover : Theme.accent)
             : control.down ? Theme.buttonPressed
             : control.hovered ? Theme.buttonHover
             : Theme.button
        Behavior on color { enabled: Theme.animationsEnabled; ColorAnimation { duration: 110 } }
    }
}
