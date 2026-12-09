import QtQuick
import QtQuick.Layouts
import Emerick.App

// A track's further automation lane in its own row below the track: a header that picks or hides the lane, and the lane.
LaneRowFrame {
    id: automationRow
    required property string trackId
    required property var param
    // Every parameter the track can automate, as the track list describes them.
    required property var params
    required property var points
    required property bool reads
    required property real scrollTicks
    required property real pixelsPerTick

    header: [
        AutomationPicker {
            objectName: "automation.showLane:" + automationRow.trackId + ":" + automationRow.param.id
            actionId: "automation.showLane"
            trackId: automationRow.trackId
            current: automationRow.param.title
            choices: automationRow.params.map(param => ({id: param.id, title: param.title,
                                                         params: {param: param.id, replace: automationRow.param.id}}))
            Layout.fillWidth: true
        },
        ChromeButton {
            objectName: "automation.hideLane:" + automationRow.trackId + ":" + automationRow.param.id
            actionId: "automation.hideLane"
            params: ({track: automationRow.trackId, param: automationRow.param.id})
            iconName: "x"
            iconColor: Theme.inkDim
            implicitWidth: Theme.headerButton
            implicitHeight: Theme.headerButton
            Layout.preferredWidth: Theme.headerButton
        }
    ]

    AutomationLane {
        anchors.fill: parent
        primary: false
        trackId: automationRow.trackId
        trackColor: automationRow.trackColor
        param: automationRow.param
        points: automationRow.points
        reads: automationRow.reads
        scrollTicks: automationRow.scrollTicks
        pixelsPerTick: automationRow.pixelsPerTick
    }
}
