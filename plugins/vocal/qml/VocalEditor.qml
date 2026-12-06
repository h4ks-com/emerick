import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes
import Emerick.App
import Emerick.Ui

// The vocal tools in the piano roll's toolbar, and over its notes the pitch line each phrase sings, its phonemes, its
// render state and the pitch tool.
Row {
    id: editor
    required property PianoRoll roll
    // We read the phrases again while they render, since a finished render edits nothing in the project.
    property int poll: 0
    readonly property string trackId: roll.hasClip ? roll.clip.trackId : ""
    readonly property var sung: trackId !== "" && Tracks.revision >= 0 && poll >= 0
                                ? Registry.runAction("vocal.phrases", {track: trackId}) : ({})
    readonly property var phrases: sung.phrases ?? []
    readonly property bool pitchTool: Registry.settings["vocal.pitchTool"] === true
    spacing: Theme.space1

    // The y of a fractional MIDI note at the middle of its key row.
    function noteY(note) {
        return (127.5 - note) * roll.keyHeight - roll.scrollY
    }
    function xAt(tick) {
        return roll.xOf(tick - roll.clipStart)
    }

    Timer {
        interval: 300
        repeat: true
        running: editor.sung.rendering ?? false
        onTriggered: editor.poll++
    }

    ChromeButton {
        objectName: "vocal.playPhrase"
        visible: !Registry.readOnly
        implicitWidth: Theme.headerButton
        implicitHeight: Theme.headerButton
        iconName: "play"
        iconColor: Theme.inkDim
        hint: "Play from the start of the phrase under the selected notes or the playhead"
    }
    ChromeButton {
        objectName: "vocal.setLyrics"
        visible: !Registry.readOnly
        implicitWidth: Theme.headerButton
        implicitHeight: Theme.headerButton
        iconName: "text-aa"
        iconColor: Theme.inkDim
        hint: "Type words on the selected notes, or on every note, with hyphens between syllables"
        run: () => lyricsField.open()
    }
    ChromeButton {
        objectName: "vocal.togglePitchTool"
        visible: !Registry.readOnly
        implicitWidth: Theme.headerButton
        implicitHeight: Theme.headerButton
        iconName: "wave-sine"
        iconColor: Theme.inkDim
        active: editor.pitchTool
        activeColor: Theme.ink
        hint: "Drag over the notes to bend the sung pitch; hold Alt to erase the bend"
    }

    Item {
        id: overlay
        parent: editor.roll.gridItem
        anchors.fill: parent

        Repeater {
            model: editor.phrases
            delegate: Shape {
                id: line
                required property var modelData
                readonly property bool ready: modelData.state === "ready"
                objectName: "vocal.pitchLine:" + modelData.start
                anchors.fill: parent
                ShapePath {
                    strokeWidth: Theme.pitchLineWidth
                    strokeColor: line.ready ? Theme.pitchLine : Theme.pitchGuide
                    strokeStyle: line.ready ? ShapePath.SolidLine : ShapePath.DashLine
                    dashPattern: Theme.pitchGuideDash
                    fillColor: Theme.clear
                    PathMultiline {
                        paths: line.modelData.pitch.map(segment => segment.map(point => Qt.point(editor.xAt(point.tick), editor.noteY(point.note))))
                    }
                }
            }
        }

        Repeater {
            model: editor.phrases
            delegate: Repeater {
                id: phonemes
                required property var modelData
                model: modelData.phonemes
                delegate: Text {
                    required property var modelData
                    // The phoneme sits under the note it starts in, else under the note it leads into.
                    readonly property var note: phonemes.modelData.notes.find(note => modelData.tick < note.tick + note.length)
                                                ?? phonemes.modelData.notes[phonemes.modelData.notes.length - 1]
                    x: editor.xAt(modelData.tick)
                    y: editor.roll.yOf(note.pitch) + editor.roll.keyHeight
                    visible: implicitWidth <= modelData.length * editor.roll.pixelsPerTick
                             && font.pixelSize <= editor.roll.keyHeight
                    text: modelData.phoneme
                    color: Theme.inkDim
                    font.pixelSize: Theme.textSmall
                }
            }
        }

        Item {
            objectName: "vocal.phraseBand"
            width: parent.width
            height: Theme.phraseBand
            Repeater {
                model: editor.phrases
                delegate: Rectangle {
                    id: phrase
                    required property var modelData
                    objectName: "vocal.phrase:" + modelData.start
                    x: editor.xAt(modelData.start)
                    width: Math.max(Theme.hairline, editor.xAt(modelData.end) - x)
                    height: parent.height
                    color: ({ready: Theme.phraseReady, rendering: Theme.phraseRendering, failed: Theme.rec})[modelData.state]
                           ?? Theme.phraseGuide
                    SequentialAnimation on opacity {
                        running: phrase.modelData.state === "rendering"
                        loops: Animation.Infinite
                        onStopped: phrase.opacity = 1
                        NumberAnimation { to: Theme.mutedOpacity; duration: Theme.phraseRenderingPulse }
                        NumberAnimation { to: 1; duration: Theme.phraseRenderingPulse }
                    }
                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered && ToolTip.text !== ""
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: phrase.modelData.state === "failed" ? "Edit the phrase, it failed to render: "
                                                                        + (phrase.modelData.error ?? "") : ""
                }
            }
        }

        Shape {
            anchors.fill: parent
            visible: pitchDraw.path.length > 1
            ShapePath {
                strokeWidth: Theme.selectionWidth
                strokeColor: pitchDraw.erasing ? Theme.rec : Theme.ink
                fillColor: Theme.clear
                PathPolyline {
                    path: pitchDraw.path.map(point => Qt.point(editor.roll.xOf(point.tick), editor.noteY(point.note)))
                }
            }
        }

        MouseArea {
            id: pitchDraw
            objectName: "vocal.setPitchOffset"
            anchors.fill: parent
            enabled: editor.pitchTool && editor.roll.hasClip && !Registry.readOnly
            cursorShape: Qt.CrossCursor
            property var path: []
            property bool erasing: false

            function pointAt(mouse) {
                return {tick: editor.roll.ticksAt(mouse.x), note: 127.5 - (mouse.y + editor.roll.scrollY) / editor.roll.keyHeight}
            }
            onPressed: mouse => {
                editor.roll.forceActiveFocus()
                erasing = (mouse.modifiers & Qt.AltModifier) !== 0
                path = [pointAt(mouse)]
            }
            onPositionChanged: mouse => path = path.concat([pointAt(mouse)])
            onReleased: {
                const ticks = path.map(point => Math.max(0, Math.round(point.tick)))
                if (erasing) {
                    Registry.runAction("vocal.clearPitchOffset", {clip: editor.roll.clipId, from: Math.min(...ticks),
                                                                  to: Math.max(...ticks)})
                } else {
                    Registry.runAction("vocal.setPitchOffset", {clip: editor.roll.clipId, path: path})
                }
                path = []
            }
            onCanceled: path = []
        }

        TextField {
            id: lyricsField
            objectName: "vocal.setLyrics:text"
            visible: false
            x: Theme.space2
            y: Theme.phraseBand + Theme.space1
            width: Math.min(Theme.lyricsFieldWidth, parent.width - 2 * Theme.space2)
            color: Theme.ink
            font.pixelSize: Theme.textSmall
            placeholderText: "Type words, hel-lo for two notes, Enter to write them"
            placeholderTextColor: Theme.inkDim
            ToolTip.text: Registry.actionInfo("vocal.setLyrics").title
            ToolTip.visible: hovered
            ToolTip.delay: Theme.tooltipDelay
            background: Rectangle {
                color: Theme.graphite
                radius: Theme.radiusClip / 2
                border.color: Theme.rule
            }

            function open() {
                text = ""
                visible = true
                forceActiveFocus()
            }
            onAccepted: {
                if (text.trim() !== "") {
                    Registry.runAction("vocal.setLyrics", {clip: editor.roll.clipId, text: text})
                }
                visible = false
            }
            onActiveFocusChanged: if (!activeFocus) visible = false
            Keys.onEscapePressed: visible = false
        }
    }
}
