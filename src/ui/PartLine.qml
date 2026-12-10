import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

RowLayout {
    id: line
    required property string summary
    required property string removeAction
    required property string removeName
    required property var removeParams

    Layout.fillWidth: true
    spacing: Theme.space1

    Label {
        text: line.summary
        color: Theme.ink
        font.pixelSize: Theme.textSmall
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        Layout.fillWidth: true
        HoverHandler {
            id: summaryHover
        }
        ToolTip.text: line.summary
        ToolTip.visible: summaryHover.hovered
        ToolTip.delay: Theme.tooltipDelay
    }
    ChromeButton {
        objectName: line.removeName
        visible: !Registry.readOnly
        actionId: line.removeAction
        iconName: "x"
        implicitHeight: Theme.headerButton
        implicitWidth: Theme.headerButton
        params: line.removeParams
    }
}
