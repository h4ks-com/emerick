import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// A track's param lane as a line over the game parameter's range, with a handle per point in the track color. Click to
// add a point, drag a point to move it, and Alt-click a point to delete it.
LaneCurve {
    id: lane
    // {gameParam, gameName, min, max} of the game parameter on the x axis.
    required property var game

    objectName: "paramLane.lane:" + trackId + ":" + game.gameParam + ":" + param.id

    function gameValueAt(x) {
        return Math.max(game.min, Math.min(game.max, ticksAt(x)))
    }

    MouseArea {
        id: edit
        objectName: "paramLane.addPoint:" + lane.trackId + ":" + lane.game.gameParam + ":" + lane.param.id
        anchors.fill: parent
        acceptedButtons: Registry.readOnly ? Qt.NoButton : Qt.LeftButton
        hoverEnabled: true
        readonly property var hovered: containsMouse ? lane.pointAt(mouseX, mouseY) : null
        ToolTip.visible: containsMouse && (hovered !== null || !Registry.readOnly)
        ToolTip.delay: hovered || pressed ? 0 : Theme.tooltipDelay
        ToolTip.text: hovered ? lane.param.title + "   " + lane.valueText(hovered.value) + "   "
                                + lane.game.gameName + " " + hovered.tick.toFixed(2)
                              : "Click to add a point, drag a point to move it, Alt-click a point to delete it"
        property bool moving: false
        property point pressAt
        property var pressPoint: null

        onPressed: mouse => {
            pressAt = Qt.point(mouse.x, mouse.y)
            pressPoint = lane.pointAt(mouse.x, mouse.y)
            if (pressPoint && (mouse.modifiers & Qt.AltModifier)) {
                Registry.runAction("paramLane.removePoint", {point: pressPoint.id})
                pressPoint = null
            }
            moving = false
        }
        onPositionChanged: mouse => {
            if (!pressed || pressPoint === null) {
                return
            }
            const dx = mouse.x - pressAt.x
            const dy = mouse.y - pressAt.y
            if (!moving && Math.abs(dx) < Theme.dragThreshold && Math.abs(dy) < Theme.dragThreshold) {
                return
            }
            moving = true
            Registry.updateGesture(Registry.actionInfo("paramLane.setPoint").title,
                                   [{id: "paramLane.setPoint",
                                     params: {point: pressPoint.id, at: lane.gameValueAt(lane.xOf(pressPoint.tick) + dx),
                                              value: lane.valueAt(lane.yOf(pressPoint.value) + dy)}}])
        }
        onReleased: mouse => {
            if (moving) {
                Registry.endGesture()
            } else if (pressPoint === null && !(mouse.modifiers & Qt.AltModifier)) {
                Registry.runAction("paramLane.addPoint", {
                    track: lane.trackId,
                    gameParam: lane.game.gameParam,
                    param: lane.param.id,
                    at: lane.gameValueAt(mouse.x),
                    value: lane.valueAt(mouse.y)
                })
            }
            moving = false
            pressPoint = null
        }
        onCanceled: {
            if (moving) {
                Registry.cancelGesture()
                Registry.endGesture()
            }
            moving = false
            pressPoint = null
        }
    }
}
