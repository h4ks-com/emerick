import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// The right edge of a pane whose width is a registry setting. Dragging it sets the setting live, and the setting
// keeps the width within its limits. A pane that keeps its own width sets currentWidth and handles dragged instead.
MouseArea {
    id: edge
    property string settingId
    property int currentWidth: settingId === "" ? 0 : Registry.settings[settingId]
    property real pressX
    property int pressWidth

    signal dragged(int width)

    objectName: settingId
    width: Theme.splitterGrip
    z: 1
    hoverEnabled: true
    cursorShape: Qt.SizeHorCursor
    preventStealing: true
    onPressed: mouse => {
        pressX = mapToItem(null, mouse.x, 0).x
        pressWidth = currentWidth
    }
    onPositionChanged: mouse => {
        if (!pressed) {
            return
        }
        const width = pressWidth + mapToItem(null, mouse.x, 0).x - pressX
        if (settingId !== "") {
            Registry.setSettingValue(settingId, width)
        } else {
            dragged(width)
        }
    }

    ToolTip.text: "Drag to resize"
    ToolTip.visible: containsMouse && !pressed
    ToolTip.delay: Theme.tooltipDelay
}
