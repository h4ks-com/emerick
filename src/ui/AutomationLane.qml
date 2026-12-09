import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// A track's automation lane over its clips, as a line with a handle per point in the track color. Click to add a point,
// drag points or a segment to move them, drag empty space to select, and Alt-click a point to delete it.
LaneCurve {
    id: lane
    // A further lane in its own row below the track names its param in its object names.
    property bool primary: true
    readonly property string laneKey: trackId + (primary ? "" : ":" + param.id)

    objectName: "automation.lane:" + laneKey

    // The two points around x when the line between them passes near y.
    function segmentAt(x, y) {
        const tick = ticksAt(x)
        for (let index = 0; index + 1 < points.length; ++index) {
            const from = points[index]
            const to = points[index + 1]
            if (tick < from.tick || tick > to.tick || to.tick === from.tick) {
                continue
            }
            const t = (tick - from.tick) / (to.tick - from.tick)
            const value = from.curve === "hold" ? from.value
                        : from.value + (to.value - from.value) * (from.curve === "smooth" ? t * t * (3 - 2 * t) : t)
            return Math.abs(yOf(value) - y) <= Theme.dragThreshold ? [from, to] : null
        }
        return null
    }

    Rectangle {
        id: band
        visible: false
        color: Theme.bandFill
        border.width: Theme.hairline
        border.color: Theme.tape
    }

    MouseArea {
        id: edit
        objectName: "automation.addPoint:" + lane.laneKey
        anchors.fill: parent
        acceptedButtons: Registry.readOnly ? Qt.NoButton : Qt.LeftButton
        hoverEnabled: true
        readonly property var hovered: containsMouse ? lane.pointAt(mouseX, mouseY) : null
        ToolTip.visible: containsMouse && (hovered !== null || !Registry.readOnly)
        ToolTip.delay: hovered || pressed ? 0 : Theme.tooltipDelay
        ToolTip.text: hovered ? lane.param.title + "   " + lane.valueText(hovered.value) + "   "
                                + Project.ticksText(hovered.tick, false)
                              : "Click to add a point, drag to select, Alt-click a point to delete it"
        property string mode: ""
        property point pressAt
        property var pressPoint: null
        property var dragged: []
        property var pressSelection: []

        function select(point, modifiers) {
            if (modifiers & Qt.ShiftModifier) {
                const ids = Array.from(Nav.selectedPoints)
                const at = ids.indexOf(point.id)
                if (at >= 0) {
                    ids.splice(at, 1)
                } else {
                    ids.push(point.id)
                }
                Registry.runAction("automation.selectPoints", {points: ids})
            } else if (!lane.selected(point.id)) {
                Registry.runAction("automation.selectPoints", {points: [point.id]})
            }
        }

        onPressed: mouse => {
            pressAt = Qt.point(mouse.x, mouse.y)
            pressPoint = lane.pointAt(mouse.x, mouse.y)
            if (pressPoint && (mouse.modifiers & Qt.AltModifier)) {
                Registry.runAction("automation.deletePoints", {points: [pressPoint.id]})
                mode = ""
                return
            }
            if (pressPoint) {
                select(pressPoint, mouse.modifiers)
                dragged = Array.from(Nav.selectedPoints)
                mode = "move"
                return
            }
            const segment = lane.segmentAt(mouse.x, mouse.y)
            if (segment) {
                pressPoint = segment[0]
                dragged = segment.map(point => point.id)
                mode = "segment"
                return
            }
            pressSelection = mouse.modifiers & Qt.ShiftModifier ? Array.from(Nav.selectedPoints) : []
            mode = "click"
        }
        onPositionChanged: mouse => {
            if (!pressed || mode === "") {
                return
            }
            const dx = mouse.x - pressAt.x
            const dy = mouse.y - pressAt.y
            if (Math.abs(dx) < Theme.dragThreshold && Math.abs(dy) < Theme.dragThreshold && mode !== "band") {
                return
            }
            if (mode === "click" || mode === "band") {
                mode = "band"
                band.x = Math.min(pressAt.x, mouse.x)
                band.y = Math.min(pressAt.y, mouse.y)
                band.width = Math.abs(dx)
                band.height = Math.abs(dy)
                band.visible = true
                return
            }
            const by = mode === "move"
                ? Project.placed(Math.round(pressPoint.tick + dx / lane.pixelsPerTick), mouse.modifiers) - pressPoint.tick
                : 0
            const delta = lane.valueAt(lane.yOf(pressPoint.value) + dy) - pressPoint.value
            Registry.updateGesture(Registry.actionInfo("automation.movePoints").title,
                                   [{id: "automation.movePoints", params: {points: dragged, by: by, delta: delta}}])
        }
        onReleased: mouse => {
            if (mode === "click") {
                Registry.runAction("automation.addPoint", {
                    track: lane.trackId,
                    param: lane.param.id,
                    tick: Project.placed(Math.max(0, Math.round(lane.ticksAt(mouse.x))), mouse.modifiers),
                    value: lane.valueAt(mouse.y)
                })
            } else if (mode === "band") {
                const from = lane.ticksAt(band.x)
                const to = lane.ticksAt(band.x + band.width)
                const inside = lane.points.filter(point => point.tick >= from && point.tick <= to
                                                  && lane.yOf(point.value) >= band.y
                                                  && lane.yOf(point.value) <= band.y + band.height)
                const ids = pressSelection.concat(inside.map(point => point.id).filter(id => pressSelection.indexOf(id) < 0))
                Registry.runAction("automation.selectPoints", {points: ids})
                band.visible = false
            } else if (mode !== "") {
                Registry.endGesture()
            }
            mode = ""
        }
        onCanceled: {
            band.visible = false
            if (mode === "move" || mode === "segment") {
                Registry.cancelGesture()
                Registry.endGesture()
            }
            mode = ""
        }
    }
}
