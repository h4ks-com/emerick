import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// A channel strip per track, left to right in track order, then a strip per bus, then the master's inserts, fader and
// meter.
DockPanel {
    id: panel
    objectName: "mixer"

    component Strips: Repeater {
        id: strips
        property bool buses
        model: Tracks
        delegate: MixerStrip {
            required colorIndex
            required mute
            required solo
            required armed
            required monitor
            required trimDb
            required pan
            required midiRoutes
            required busRoutes
            required playsAudio
            required audioOut
            required midiOut
            required sends
            required outputBusName
            required instrument
            visible: busRoutes === strips.buses
            height: row.stripHeight
            listsHeight: row.listsHeight
        }
    }

    function scrollBy(dx, dy) {
        flick.contentX = Wheel.scrolled(flick.contentX, dx, flick.contentWidth, flick.width)
        flick.contentY = Wheel.scrolled(flick.contentY, dy, flick.contentHeight, flick.height)
    }

    // We use a MouseArea because a WheelHandler accepts one orientation and drops a tilt wheel's horizontal events.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        onWheel: event => {
            const delta = Wheel.scroll(event.pixelDelta, event.angleDelta, (event.modifiers & Qt.ShiftModifier) !== 0,
                                       event.phase === Qt.NoScrollPhase)
            panel.scrollBy(delta.x, delta.y)
        }
    }

    Flickable {
        id: flick
        objectName: "mixer.strips"
        anchors.fill: parent
        anchors.topMargin: Theme.hairline
        anchors.rightMargin: analyzeAll.visible ? analyzeAll.width + 2 * Theme.space1 : 0
        contentWidth: row.width
        contentHeight: row.height
        interactive: false
        clip: true
        ScrollBar.horizontal: ScrollBar {
            objectName: "mixer.scroll"
            policy: flick.contentWidth > flick.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }
        ScrollBar.vertical: ScrollBar {}

        Row {
            id: row
            readonly property real listsHeight: Math.max(0, ...children.map(child => child.listsImplicitHeight ?? 0))
            readonly property real stripHeight: Math.max(flick.height, ...children.map(child => child.minimumHeight ?? 0))
            Strips {
                id: trackStrips
                buses: false
            }
            Strips { buses: true }

            MixerStrip {
                objectName: "mixer.master"
                trackId: "master"
                name: "Master"
                gainDb: Project.masterGainDb
                inserts: Project.masterInserts
                playsAudio: true
                height: row.stripHeight
                listsHeight: row.listsHeight
            }
        }
    }

    ChromeButton {
        id: analyzeAll
        objectName: "tracks.analyze"
        visible: !Registry.readOnly
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.space1
        iconName: "chart-bar"
        iconColor: Theme.inkDim
        active: Analysis.busyTrack !== ""
        activeColor: Theme.inkDim
        hint: active ? "Wait while the tracks render" : "Render every track as its stem and show its active RMS on its strip"
        run: () => Analysis.analyzeAll()
    }

    ToggleSweep {
        objectName: "mixer.toggleSweep"
        anchors.fill: flick
        target: flick
    }

    Label {
        objectName: "mixer.empty"
        anchors.centerIn: parent
        // Each Strips repeater holds a delegate per row of Tracks, buses included, so one count covers the project.
        visible: trackStrips.count === 0
        text: "Add a track to mix it"
        color: Theme.inkDim
        font.pixelSize: Theme.textTitle
    }
}
