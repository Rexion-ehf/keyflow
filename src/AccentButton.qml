import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

Button {
    id: control
    font.pixelSize: 13
    leftPadding: 12
    rightPadding: 12
    Material.roundedScale: theme.radius
    focusPolicy: Qt.NoFocus
    // A highlighted Material button ignores Material.foreground for its caption.
    contentItem: Label {
        text: control.text
        font: control.font
        color: control.highlighted ? theme.accentForeground : theme.foreground
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
