import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

// A track's param lane in its own row below the track: a header that names the parameter and the game parameter and
// removes the lane, and the lane, whose x axis runs over the game parameter's range.
LaneRowFrame {
    id: paramRow
    required property string trackId
    // {gameParam, gameName, min, max, param, points} as the track list describes the lane.
    required property var game
    required property var param
    required property bool reads

    header: [
        Label {
            text: paramRow.param.title + " by " + paramRow.game.gameName
            color: Theme.ink
            font.pixelSize: Theme.textLabel
            elide: Text.ElideRight
            Layout.fillWidth: true
        },
        ChromeButton {
            objectName: "paramLane.remove:" + paramRow.trackId + ":" + paramRow.game.gameParam + ":" + paramRow.param.id
            actionId: "paramLane.remove"
            params: ({track: paramRow.trackId, gameParam: paramRow.game.gameParam, param: paramRow.param.id})
            iconName: "x"
            iconColor: Theme.inkDim
            implicitWidth: Theme.headerButton
            implicitHeight: Theme.headerButton
            Layout.preferredWidth: Theme.headerButton
        }
    ]

    ParamLane {
        anchors.fill: parent
        trackId: paramRow.trackId
        trackColor: paramRow.trackColor
        param: paramRow.param
        points: paramRow.game.points
        reads: paramRow.reads
        game: paramRow.game
        scrollTicks: paramRow.game.min
        pixelsPerTick: width / (paramRow.game.max - paramRow.game.min)

        Label {
            objectName: "paramLane.axis:" + paramRow.trackId + ":" + paramRow.game.gameParam + ":" + paramRow.param.id
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.space1
            text: paramRow.game.gameName + " " + paramRow.game.min + " to " + paramRow.game.max
            color: Theme.inkDim
            font.pixelSize: Theme.textLabel
        }
    }
}
