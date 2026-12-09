import QtQuick
import QtQuick.Shapes
import Emerick.App

// A lane's curve over the area: a line with a handle per point in the track color. Its x axis starts at scrollTicks and
// runs pixelsPerTick pixels to each unit, which is a tick for an automation lane and a game value for a param lane.
// AutomationLane and ParamLane add the mouse handling.
Item {
    id: lane
    required property string trackId
    required property color trackColor
    // The parameter as the track list describes it: {id, title, minimum, maximum, value, toggle, unit, scale}.
    required property var param
    // Each point is {id, tick, value, curve}, with its x position in tick.
    required property var points
    required property real scrollTicks
    required property real pixelsPerTick
    property bool reads: true

    readonly property real inset: Theme.fadeHandle
    readonly property real span: param.maximum - param.minimum

    function xOf(tick) {
        return (tick - scrollTicks) * pixelsPerTick
    }
    function ticksAt(x) {
        return scrollTicks + x / pixelsPerTick
    }
    // A fader taper spreads gain as the square root of its amplitude, so the few dB around 0 get room to show.
    function faderLevel(db) {
        return Math.pow(10, db / 40)
    }
    function positionOf(value) {
        const clamped = Math.max(param.minimum, Math.min(param.maximum, value))
        if (param.scale === "logarithmic") {
            return Math.log(clamped / param.minimum) / Math.log(param.maximum / param.minimum)
        }
        if (param.scale === "fader") {
            const low = faderLevel(param.minimum)
            return (faderLevel(clamped) - low) / (faderLevel(param.maximum) - low)
        }
        return (clamped - param.minimum) / span
    }
    function valueAtPosition(position) {
        if (param.scale === "logarithmic") {
            return param.minimum * Math.pow(param.maximum / param.minimum, position)
        }
        if (param.scale === "fader") {
            const low = faderLevel(param.minimum)
            return 40 * Math.log10(Math.max(Number.MIN_VALUE, low + position * (faderLevel(param.maximum) - low)))
        }
        return param.minimum + position * span
    }
    function yOf(value) {
        return inset + (1 - positionOf(value)) * (height - 2 * inset)
    }
    function valueAt(y) {
        const position = Math.max(0, Math.min(1, 1 - (y - inset) / (height - 2 * inset)))
        const value = valueAtPosition(position)
        return Math.max(param.minimum, Math.min(param.maximum, param.toggle ? Math.round(value) : value))
    }
    function valueText(value) {
        if (param.toggle) {
            return value >= 0.5 ? "On" : "Off"
        }
        if (param.unit === "dB") {
            return value.toFixed(1) + " dB"
        }
        if (param.unit === "pan") {
            const amount = Math.round(Math.abs(value) * 100)
            return amount === 0 ? "C" : (value < 0 ? "L " : "R ") + amount
        }
        return value.toFixed(2)
    }
    function selected(id) {
        return Nav.selectedPoints.indexOf(id) >= 0
    }
    function pointAt(x, y) {
        for (let index = points.length - 1; index >= 0; --index) {
            const point = points[index]
            if (Math.abs(xOf(point.tick) - x) <= Theme.fadeHandle && Math.abs(yOf(point.value) - y) <= Theme.fadeHandle) {
                return point
            }
        }
        return null
    }

    function linePath() {
        if (points.length === 0) {
            return [Qt.point(0, yOf(param.value)), Qt.point(width, yOf(param.value))]
        }
        const path = [Qt.point(0, yOf(points[0].value))]
        for (let index = 0; index < points.length; ++index) {
            const point = points[index]
            const next = points[index + 1]
            path.push(Qt.point(xOf(point.tick), yOf(point.value)))
            if (next === undefined) {
                break
            }
            if (point.curve === "hold") {
                path.push(Qt.point(xOf(next.tick), yOf(point.value)))
            } else if (point.curve === "smooth" || param.scale !== "linear") {
                const steps = 16
                for (let step = 1; step < steps; ++step) {
                    const t = step / steps
                    const eased = point.curve === "smooth" ? t * t * (3 - 2 * t) : t
                    path.push(Qt.point(xOf(point.tick + (next.tick - point.tick) * t),
                                       yOf(point.value + (next.value - point.value) * eased)))
                }
            }
        }
        path.push(Qt.point(width, yOf(points[points.length - 1].value)))
        return path
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.fadeShade
    }

    // We draw the line with a Shape, because a Canvas paints a frame late and video frames would miss it.
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeWidth: Theme.selectionWidth
            strokeColor: lane.points.length > 0 && lane.reads ? lane.trackColor : Theme.inkDim
            fillColor: "transparent"
            PathPolyline {
                path: lane.linePath()
            }
        }
    }

    Repeater {
        model: lane.points
        delegate: Rectangle {
            required property var modelData
            objectName: "automation.point:" + modelData.id
            readonly property bool picked: lane.selected(modelData.id)
            x: lane.xOf(modelData.tick) - width / 2
            y: lane.yOf(modelData.value) - height / 2
            width: Theme.fadeHandle
            height: Theme.fadeHandle
            radius: width / 2
            visible: x + width >= 0 && x <= lane.width
            color: picked ? Theme.tape : lane.trackColor
            border.width: Theme.hairline
            border.color: picked ? Theme.ink : Theme.graphite
        }
    }
}
