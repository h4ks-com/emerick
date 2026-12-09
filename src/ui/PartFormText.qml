import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

TextField {
    required property string tip

    Layout.fillWidth: true
    placeholderTextColor: Theme.inkDim
    ToolTip.text: tip
    ToolTip.visible: hovered && !activeFocus
    ToolTip.delay: Theme.tooltipDelay
    color: Theme.ink
    font.pixelSize: Theme.textLabel
    background: Rectangle {
        color: Theme.graphite
        radius: Theme.radiusClip
        border.color: Theme.rule
    }
}
