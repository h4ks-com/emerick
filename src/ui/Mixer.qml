import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

// A channel strip per track, left to right in track order, then a strip per bus, then the master's fader and meter.
DockPanel {
    id: panel
    objectName: "mixer"

    component Strips: Repeater {
        id: strips
        property bool buses
        model: Tracks
        delegate: MixerStrip {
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
            const delta = Wheel.scroll(event.pixelDelta, event.angleDelta, (event.modifiers & Qt.ShiftModifier) !== 0)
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

            Rectangle {
                objectName: "mixer.master"
                width: Registry.settings["view.stripWidth"]
                height: row.stripHeight
                border.width: Theme.hairline
                border.color: Theme.rule
                gradient: Gradient {
                    GradientStop { position: 0; color: Theme.lift }
                    GradientStop { position: 1; color: Theme.slate }
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.space1
                    spacing: Theme.space1

                    RowLayout {
                        spacing: Theme.space1
                        Layout.fillHeight: true
                        Layout.alignment: Qt.AlignHCenter
                        GainSlider {
                            enabled: !Registry.readOnly
                            orientation: Qt.Vertical
                            trackId: "master"
                            gainDb: Project.masterGainDb
                            ToolTip.text: "Set master gain   " + value.toFixed(1) + " dB"
                            Layout.fillHeight: true
                            Layout.preferredWidth: Theme.faderCapWidth
                        }
                        LevelMeter {
                            trackId: "master"
                            Layout.fillHeight: true
                            Layout.topMargin: Theme.faderCapHeight / 2
                            Layout.bottomMargin: Theme.faderCapHeight / 2
                        }
                    }
                    GainReadout {
                        enabled: !Registry.readOnly
                        trackId: "master"
                        gainDb: Project.masterGainDb
                        Layout.fillWidth: true
                    }
                    Label {
                        text: "Master"
                        color: Theme.ink
                        font.pixelSize: Theme.textLabel
                        font.weight: Font.Medium
                        horizontalAlignment: Text.AlignHCenter
                        Layout.fillWidth: true
                    }
                }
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
