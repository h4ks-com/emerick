import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

// One track's channel strip: its output, inserts, sends, trim and pan knobs, gain fader with level meter, mute, solo
// and arm, and its name. The master strip keeps the room of the controls it lacks, so its fader lines up too.
Rectangle {
    id: strip
    required property string trackId
    required property string name
    required property real gainDb
    required property var inserts
    property int colorIndex: 0
    property bool mute: false
    property bool solo: false
    property bool armed: false
    property bool monitor: false
    property real trimDb: 0
    property real pan: 0
    property bool midiRoutes: false
    property bool busRoutes: false
    property bool playsAudio: false
    property var audioOut: ({device: "", channels: []})
    property var midiOut: ({})
    property var sends: []
    property string outputBusName: ""
    // The track's instrument as {name, format, sound}, empty on a track without one.
    property var instrument: ({})
    readonly property bool master: trackId === "master"
    readonly property bool selected: Nav.selectedTrack === trackId
    readonly property string outputText: {
        if (outputBusName !== "") {
            return outputBusName
        }
        if (playsAudio) {
            const device = Project.routeDevices.audioOut.find(entry => entry.id === audioOut.device)
            const deviceName = device !== undefined ? device.name : audioOut.device
            return audioOut.channels.length > 0 ? deviceName + " " + audioOut.channels.join("-") : deviceName
        }
        if (midiRoutes) {
            const port = Project.routeDevices.midiOut.find(entry => entry.id === midiOut.port)
            const portName = port !== undefined ? port.name : midiOut.port
            return midiOut.channel > 0 ? portName + " ch " + midiOut.channel : portName
        }
        return ""
    }

    // The mixer gives every strip the tallest strip's insert and send room, so the faders line up.
    property real listsHeight: listColumn.implicitHeight
    readonly property real listsImplicitHeight: listColumn.implicitHeight
    readonly property real minimumHeight: implicitHeight - listsHeight

    objectName: "track.select:" + trackId + ":strip"
    implicitWidth: Nav.stripWidths[trackId] ?? Registry.settings["view.stripWidth"]
    implicitHeight: column.implicitHeight + 2 * Theme.space1
    border.width: Theme.hairline
    border.color: selected ? Theme.inkDim : Theme.rule
    gradient: Gradient {
        GradientStop { position: 0; color: strip.selected ? Theme.rule : Theme.lift }
        GradientStop { position: 1; color: Theme.slate }
    }

    TapHandler {
        enabled: !strip.master
        onTapped: Registry.runAction("track.select", {track: strip.trackId})
    }

    PaneEdge {
        visible: !Registry.readOnly
        objectName: "track.setStripWidth:" + strip.trackId
        currentWidth: strip.width
        onDragged: width => Nav.setStripWidth(strip.trackId, width)
        anchors.right: parent.right
        height: parent.height
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: Theme.space1
        spacing: Theme.space1

        Label {
            objectName: "mixer.output:" + strip.trackId
            opacity: strip.outputText !== "" ? 1 : 0
            text: strip.outputText
            color: Theme.inkDim
            font.pixelSize: Theme.textSmall
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            padding: Theme.space1
            Layout.fillWidth: true
            ToolTip.text: text
            ToolTip.visible: outputHover.hovered && truncated
            ToolTip.delay: Theme.tooltipDelay
            HoverHandler {
                id: outputHover
            }
            background: Rectangle {
                radius: Theme.radiusClip
                color: Theme.graphite
            }
        }

        Flickable {
            id: lists
            clip: true
            interactive: false
            contentWidth: width
            contentHeight: listColumn.implicitHeight
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: strip.listsHeight
            Layout.maximumHeight: strip.listsHeight
            ScrollBar.vertical: ScrollBar {}

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                acceptedModifiers: Qt.NoModifier
                onWheel: event => lists.contentY = Wheel.scrolled(lists.contentY, Wheel.scroll(event.pixelDelta, event.angleDelta, false, false).y,
                                                                lists.contentHeight, lists.height)
            }

            // The instrument and the hidden lists of a strip without audio count in the room every strip keeps, so the
            // pan knobs and faders line up.
            ColumnLayout {
                id: listColumn
                width: lists.width
                spacing: Theme.space1

                Label {
                    objectName: "mixer.instrument:" + strip.trackId
                    visible: strip.instrument.name !== undefined
                    text: strip.instrument.sound ? strip.instrument.sound : strip.instrument.name ?? ""
                    color: Theme.ink
                    font.pixelSize: Theme.textSmall
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    padding: Theme.space1
                    Layout.fillWidth: true
                    ToolTip.text: (strip.instrument.name ?? "") + " (" + (strip.instrument.format ?? "") + ")"
                                  + (strip.instrument.sound ? "\n" + strip.instrument.sound : "")
                    ToolTip.visible: instrumentHover.hovered
                    ToolTip.delay: Theme.tooltipDelay
                    HoverHandler {
                        id: instrumentHover
                    }
                    background: Rectangle {
                        radius: Theme.radiusClip
                        color: Theme.lift
                    }
                }
                InsertList {
                    opacity: strip.playsAudio ? 1 : 0
                    enabled: strip.playsAudio
                    trackId: strip.trackId
                    inserts: strip.inserts
                    plugins: !strip.master
                    Layout.fillWidth: true
                }
                SendList {
                    opacity: strip.playsAudio ? 1 : 0
                    enabled: strip.playsAudio
                    visible: !strip.master
                    trackId: strip.trackId
                    sends: strip.sends
                    compact: true
                    Layout.fillWidth: true
                }
            }
        }

        RowLayout {
            spacing: Theme.space2
            opacity: strip.master ? 0 : 1
            enabled: !strip.master
            Layout.alignment: Qt.AlignHCenter
            TrimKnob {
                opacity: strip.playsAudio ? 1 : 0
                enabled: strip.playsAudio && !Registry.readOnly
                trackId: strip.trackId
                trimDb: strip.trimDb
            }
            PanKnob {
                enabled: !Registry.readOnly
                trackId: strip.trackId
                pan: strip.pan
            }
        }

        RowLayout {
            spacing: Theme.space1
            Layout.fillHeight: true
            Layout.preferredHeight: Theme.faderMinHeight
            Layout.minimumHeight: Theme.faderMinHeight
            Layout.alignment: Qt.AlignHCenter
            GainSlider {
                enabled: !Registry.readOnly
                orientation: Qt.Vertical
                trackId: strip.trackId
                gainDb: strip.gainDb
                master: strip.master
                Layout.fillHeight: true
                Layout.preferredWidth: Theme.faderCapWidth
            }
            LevelMeter {
                trackId: strip.trackId
                input: strip.armed || strip.monitor
                Layout.fillHeight: true
                Layout.topMargin: Theme.faderCapHeight / 2
                Layout.bottomMargin: Theme.faderCapHeight / 2
            }
        }

        GainReadout {
            enabled: !Registry.readOnly
            trackId: strip.trackId
            gainDb: strip.gainDb
            Layout.fillWidth: true
        }

        AnalysisReading {
            readonly property var result: Analysis.results[strip.trackId]
            objectName: "tracks.analyze:" + strip.trackId
            visible: Object.keys(Analysis.results).length > 0
            enabled: result !== undefined
            opacity: result === undefined ? 0 : Analysis.busyTrack === strip.trackId ? Theme.mutedOpacity : 1
            value: result?.activeRmsDb ?? null
            unit: "RMS"
            tip: "Active RMS in dB: the median level of the parts that play. Integrated "
                 + level(result?.integratedLufs ?? null) + " LUFS, true peak " + level(result?.truePeakDbtp ?? null)
                 + " dBTP"
            Layout.alignment: Qt.AlignHCenter
        }

        RowLayout {
            spacing: Theme.space1
            opacity: strip.master ? 0 : 1
            enabled: !strip.master
            Layout.alignment: Qt.AlignHCenter
            FlagButton {
                enabled: !Registry.readOnly
                trackId: strip.trackId
                flag: "track.setMute"
                value: strip.mute
                text: "M"
                activeColor: Theme.mute
            }
            FlagButton {
                enabled: !Registry.readOnly
                trackId: strip.trackId
                flag: "track.setSolo"
                value: strip.solo
                text: "S"
            }
            FlagButton {
                opacity: strip.busRoutes || Registry.readOnly ? 0 : 1
                enabled: !strip.busRoutes && !Registry.readOnly
                trackId: strip.trackId
                flag: "track.setArm"
                value: strip.armed
                text: "R"
                activeColor: Theme.rec
            }
        }

        Rectangle {
            opacity: strip.master ? 0 : 1
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.colorStripe
            radius: height / 2
            color: Theme.trackColors[strip.colorIndex % Project.trackColorCount]
        }
        Label {
            text: strip.name
            color: Theme.ink
            font.pixelSize: Theme.textLabel
            font.weight: Font.Medium
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
        }
    }
}
