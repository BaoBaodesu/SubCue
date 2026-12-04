import QtQuick
import QtQuick.Controls

Dialog {
    footer: Footer {}

    component Footer: DialogButtonBox {
        alignment: Qt.AlignRight
        spacing: 8
        visible: count > 0
        delegate: SubButton {
            highlighted: DialogButtonBox.buttonRole === DialogButtonBox.AcceptRole
                         || DialogButtonBox.buttonRole === DialogButtonBox.YesRole
        }
        background: Rectangle { color: Theme.panel }
    }
}
