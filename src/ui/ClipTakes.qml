import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import Emerick.App

// How many takes the clip's group holds, and a menu that plays one of them or keeps this one.
Item {
    id: badge

    required property var clip
    readonly property var takes: clip.takes ?? []
    // The takes of a group stack on one spot, so only the playing take, or else the newest, shows the badge.
    readonly property var topTake: takes.find(take => take.active) ?? takes[takes.length - 1]
    // The width between the clip's resize grips. We hide the badge on a narrower clip, whose menu still lists the takes.
    property real room: Infinity

    objectName: "take.setActive:" + clip.id
    visible: takes.length > 1 && topTake.id === clip.id && width <= room
    width: row.implicitWidth + 2 * Theme.space1
    height: Theme.clipLabelHeight

    Row {
        id: row
        anchors.centerIn: parent
        spacing: Theme.hairline * 2
        IconImage {
            anchors.verticalCenter: parent.verticalCenter
            source: Theme.iconSource("copy")
            sourceSize: Qt.size(Theme.clipLabelHeight - Theme.space1, Theme.clipLabelHeight - Theme.space1)
            color: Theme.ink
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: badge.takes.length
            color: Theme.ink
            font.pixelSize: Theme.textSmall
            font.weight: Font.Medium
        }
    }

    HoverHandler {
        id: hover
    }

    // The clip body calls this on a tap on the badge, because a handler here would keep a drag from the clip body.
    function openMenu() {
        choices.popup(badge, 0, badge.height)
    }

    ToolTip.text: Registry.actionInfo("take.setActive").title
    ToolTip.visible: hover.hovered && !choices.visible
    ToolTip.delay: Theme.tooltipDelay

    GlassMenu {
        id: choices
        objectName: badge.objectName + ":menu"
        marks: true

        Instantiator {
            model: badge.takes
            delegate: ActionMenuItem {
                required property var modelData
                objectName: badge.objectName + ":" + modelData.id
                actionId: "take.setActive"
                title: modelData.title
                marked: modelData.active
                params: ({group: badge.clip.takeGroup, take: modelData.id})
            }
            onObjectAdded: (index, object) => choices.insertItem(index, object)
            onObjectRemoved: (index, object) => choices.removeItem(object)
        }
        MenuSeparator {}
        ActionMenuItem {
            objectName: "take.keep:" + badge.clip.id
            actionId: "take.keep"
            title: Registry.actionInfo("take.keep").title
            params: ({group: badge.clip.takeGroup, take: badge.clip.id})
        }
        ActionMenuItem {
            objectName: "take.delete:" + badge.clip.id
            actionId: "take.delete"
            title: Registry.actionInfo("take.delete").title
            params: ({group: badge.clip.takeGroup, take: badge.clip.id})
        }
    }
}
