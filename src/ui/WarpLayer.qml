import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// An audio clip's warp view: a faint line on each onset, which a click turns into a warp marker, and a solid line on
// each marker, which a drag moves while the audio on both sides stretches, or with Alt slides the audio under it.
Item {
    id: root

    required property ClipItem clipItem
    readonly property var markers: clipItem.clip.warp ?? []
    readonly property var onsets: {
        Project.onsetsRevision;
        return Project.clipOnsets(clipItem.clipId, markers);
    }
    property string dragText: ""

    function xOf(tick) {
        return (tick - clipItem.start) * clipItem.pixelsPerTick
    }

    function copied() {
        return markers.map(marker => ({srcSec: marker.srcSec, tick: marker.tick}))
    }

    function setMarkers(next) {
        Registry.runAction("clip.setWarpMarkers", {clip: clipItem.clipId, markers: next})
    }

    function shiftText(title, ms) {
        return title + "   " + (ms >= 0 ? "+" : "") + ms.toFixed(1) + " ms"
    }

    ToolTip.visible: dragText !== ""
    ToolTip.text: dragText

    Repeater {
        model: root.onsets
        delegate: MouseArea {
            required property var modelData
            objectName: "clip.setWarpMarkers:" + root.clipItem.clipId + ":" + modelData.id
            x: root.xOf(modelData.tick) - width / 2
            width: Theme.warpGrip
            height: root.height
            enabled: !Registry.readOnly
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true
            ToolTip.visible: containsMouse
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: "Add warp marker"
            onClicked: root.setMarkers(root.copied().concat([{srcSec: modelData.srcSec, tick: modelData.tick}])
                                                      .sort((a, b) => a.srcSec - b.srcSec))

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Theme.hairline
                height: parent.height
                color: Theme.warpOnset
            }
        }
    }

    // The repeater counts the markers, so a drag that moves one keeps the delegate it grabbed.
    Repeater {
        model: root.markers.length
        delegate: MouseArea {
            id: grip
            required property int index
            readonly property var marker: root.markers[index] ?? {srcSec: 0, tick: 0}
            property real pressX
            property real pressTick
            property real pressSrc
            property bool slide: false
            objectName: "clip.setWarpMarkers:" + root.clipItem.clipId + ":marker:" + index
            x: root.xOf(marker.tick) - width / 2
            width: Theme.warpGrip
            height: root.height
            enabled: !Registry.readOnly
            cursorShape: Qt.SizeHorCursor
            hoverEnabled: true
            ToolTip.visible: containsMouse && !pressed
            ToolTip.delay: Theme.tooltipDelay
            ToolTip.text: "Drag to stretch, Alt-drag to slide the audio, double-click to remove"

            onPressed: mouse => {
                pressX = root.clipItem.sceneX(grip, mouse)
                pressTick = marker.tick
                pressSrc = marker.srcSec
                slide = (mouse.modifiers & Qt.AltModifier) !== 0
            }
            onPositionChanged: mouse => {
                if (!pressed) {
                    return
                }
                const ticks = Math.round((root.clipItem.sceneX(grip, mouse) - pressX) / root.clipItem.pixelsPerTick)
                const before = root.markers[index - 1]
                const after = root.markers[index + 1]
                const next = root.copied()
                if (slide) {
                    const ms = Project.msBetween(pressTick, pressTick + ticks)
                    const lowest = before ? before.srcSec + Theme.warpMinGapSeconds : 0
                    const highest = after ? after.srcSec - Theme.warpMinGapSeconds : Number.MAX_VALUE
                    next[index].srcSec = Math.max(lowest, Math.min(pressSrc - ms / 1000, highest))
                    root.dragText = root.shiftText("Slide audio", (pressSrc - next[index].srcSec) * 1000)
                } else {
                    const lowest = before ? before.tick + 1 : -Number.MAX_VALUE
                    const highest = after ? after.tick - 1 : Number.MAX_VALUE
                    next[index].tick = Math.max(lowest, Math.min(root.clipItem.place(pressTick + ticks, mouse.modifiers), highest))
                    root.dragText = root.shiftText("Move warp marker", Project.msBetween(pressTick, next[index].tick))
                }
                root.clipItem.drag("clip.setWarpMarkers", {markers: next})
            }
            onReleased: {
                root.dragText = ""
                Registry.endGesture()
            }
            onCanceled: {
                root.dragText = ""
                root.clipItem.cancelDrag()
            }
            onDoubleClicked: {
                const next = root.copied()
                next.splice(index, 1)
                root.setMarkers(next)
            }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Theme.selectionWidth
                height: parent.height
                color: Theme.warpMarker
            }
        }
    }
}
