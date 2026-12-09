import QtQuick
import QtQuick.Layouts
import Emerick.App

// The frame of a lane row below a track: the header with the track's color stripe and the controls the row puts in
// header, and the lane the row puts in its content.
Item {
    id: frame
    required property real headerWidth
    required property color trackColor
    property alias header: headerRow.data
    default property alias content: laneSlot.data

    Rectangle {
        width: frame.headerWidth
        height: parent.height
        color: Theme.slate

        Rectangle {
            width: Theme.colorStripe
            height: parent.height
            color: frame.trackColor
        }

        RowLayout {
            id: headerRow
            anchors.fill: parent
            anchors.leftMargin: Theme.colorStripe + Theme.space2 + Theme.iconSize + Theme.space2
            anchors.rightMargin: Theme.space2
            spacing: Theme.space1
        }

        Rectangle {
            anchors.right: parent.right
            width: Theme.hairline
            height: parent.height
            color: Theme.rule
        }
    }

    Item {
        id: laneSlot
        x: frame.headerWidth
        width: parent.width - frame.headerWidth
        height: parent.height
        clip: true
    }

    Rectangle {
        width: parent.width
        height: Theme.hairline
        color: Theme.rule
    }
}
