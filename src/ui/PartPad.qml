import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

Rectangle {
    id: pad
    required property var part
    property string when
    property string via
    signal addTriggerRequested(var part)
    signal addFollowRequested(var part)

    readonly property bool playing: part.state === "playing"
    readonly property bool queued: part.state === "queued"
    readonly property color tint: Theme.markerTint(part)
    readonly property alias progressBar: progress

    objectName: "part:" + part.id
    implicitWidth: Theme.padWidth
    implicitHeight: Math.max(Theme.padHeight, content.implicitHeight + 2 * Theme.space2 + Theme.colorStripe
                                               + Theme.padProgressHeight)
    radius: Theme.radiusClip
    color: Theme.slate
    border.width: queued || playing ? Theme.padQueuedWidth : Theme.hairline
    border.color: queued ? Theme.tape : playing ? Theme.ink : Theme.rule

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        visible: pad.playing
        color: pad.tint
        opacity: Theme.padPlayingOpacity
    }

    Rectangle {
        width: parent.width
        height: Theme.colorStripe
        radius: Theme.radiusClip
        color: pad.tint
    }

    MouseArea {
        objectName: "part.play:" + pad.part.id
        anchors.fill: parent
        hoverEnabled: true
        onClicked: {
            const params = {part: pad.part.id, when: pad.when}
            if (pad.via !== "")
                params.via = pad.via
            Registry.runAction("part.play", params)
        }
        ToolTip.text: Registry.actionInfo("part.play").title + ": " + pad.part.name
        ToolTip.visible: containsMouse
        ToolTip.delay: Theme.tooltipDelay
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: Theme.space2
        anchors.topMargin: Theme.colorStripe + Theme.space2
        anchors.bottomMargin: Theme.space2 + Theme.padProgressHeight
        spacing: Theme.space1

        RowLayout {
            Layout.fillWidth: true
            Label {
                text: pad.part.name
                color: Theme.ink
                font.pixelSize: Theme.textBody
                font.weight: Font.Medium
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            ChromeButton {
                objectName: "part.addTrigger:" + pad.part.id
                visible: !Registry.readOnly
                actionId: "part.addTrigger"
                iconName: "plus"
                implicitHeight: Theme.headerButton
                implicitWidth: Theme.headerButton
                run: () => pad.addTriggerRequested(pad.part)
            }
            ChromeButton {
                objectName: "part.addFollow:" + pad.part.id
                visible: !Registry.readOnly
                actionId: "part.addFollow"
                iconName: "repeat"
                implicitHeight: Theme.headerButton
                implicitWidth: Theme.headerButton
                run: () => pad.addFollowRequested(pad.part)
            }
        }
        Label {
            text: pad.part.roleTitle + "   " + pad.part.lengthText
            color: Theme.inkDim
            font.pixelSize: Theme.textSmall
            font.features: {"tnum": 1}
        }
        Label {
            visible: pad.queued
            text: pad.part.queuedIn
            color: Theme.tape
            font.pixelSize: Theme.textSmall
            font.features: {"tnum": 1}
        }
        Repeater {
            model: pad.part.triggers.length
            delegate: PartLine {
                required property int index
                readonly property var trigger: pad.part.triggers[index] ?? {event: "", from: null, summary: ""}
                summary: trigger.summary
                removeAction: "part.removeTrigger"
                removeName: "part.removeTrigger:" + pad.part.id + ":" + trigger.event + ":" + (trigger.from ?? "")
                removeParams: ({part: pad.part.id, event: trigger.event, from: trigger.from})
            }
        }
        Repeater {
            model: pad.part.follows.length
            delegate: PartLine {
                required property int index
                readonly property var follow: pad.part.follows[index] ?? {to: "", chance: 0, summary: ""}
                summary: follow.summary
                removeAction: "part.removeFollow"
                removeName: "part.removeFollow:" + pad.part.id + ":" + follow.to
                removeParams: ({part: pad.part.id, to: follow.to})
            }
        }
        Item {
            Layout.fillHeight: true
        }
    }

    Rectangle {
        visible: pad.playing
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.space1
        height: Theme.padProgressHeight
        color: Theme.graphite
        Rectangle {
            id: progress
            objectName: "part.progress:" + pad.part.id
            height: parent.height
            width: parent.width * pad.part.progress
            color: Theme.ink
        }
    }
}
