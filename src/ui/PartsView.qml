import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

Rectangle {
    id: view
    objectName: "parts"
    color: Theme.graphite

    readonly property var parts: Project.parts
    property string when: parts.when
    property string via: ""
    property string eventResult

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space3
        spacing: Theme.space3

        RowLayout {
            spacing: Theme.space2
            visible: view.parts.pads.length > 0
            SearchCombo {
                objectName: "part.play:when"
                model: view.parts.whens
                currentId: view.when
                toolTip: "Choose when a part starts"
                onPicked: entry => view.when = entry.id
            }
            SearchCombo {
                objectName: "part.play:via"
                model: view.parts.fills
                currentId: view.via
                toolTip: "Choose the fill to play first"
                onPicked: entry => view.via = entry.id
            }
            ChromeButton {
                objectName: "dynamic.check"
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: Theme.space2
            visible: view.parts.events.length > 0
            Repeater {
                model: view.parts.events.length
                delegate: ChromeButton {
                    id: eventButton
                    required property int index
                    readonly property string event: view.parts.events[index] ?? ""
                    objectName: "part.event:" + event
                    actionId: "part.event"
                    text: "Send " + event
                    run: () => {
                        const result = Registry.runAction("part.event", {event: event})
                        if (result !== undefined) {
                            view.eventResult = result.message
                            resultTimer.restart()
                        }
                    }
                }
            }
            Label {
                objectName: "parts.eventResult"
                height: Theme.buttonHeight
                verticalAlignment: Text.AlignVCenter
                text: view.eventResult
                color: Theme.tape
                font.pixelSize: Theme.textLabel
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: pads.height
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Flow {
                id: pads
                width: parent.width
                spacing: Theme.space2
                Repeater {
                    model: view.parts.pads.length
                    delegate: PartPad {
                        required property int index
                        part: view.parts.pads[index] ?? {id: "", name: "", state: "idle", progress: 0, triggers: [], roleTitle: "", lengthText: "", queuedIn: "", color: null, froms: []}
                        when: view.when
                        via: view.via
                        onAddTriggerRequested: part => form.openFor(part)
                    }
                }
            }
        }
    }

    Label {
        objectName: "parts.empty"
        anchors.centerIn: parent
        visible: view.parts.pads.length === 0
        text: "No parts yet, right-click a marker and choose Make part up to next marker"
        color: Theme.inkDim
        font.pixelSize: Theme.textBody
    }

    Timer {
        id: resultTimer
        interval: Theme.eventResultDuration
        onTriggered: view.eventResult = ""
    }

    Popup {
        id: form
        objectName: "part.addTrigger:form"
        property var part: ({id: "", name: "", froms: []})
        property string from: ""
        property string when
        property string via

        function openFor(target) {
            part = target
            eventField.text = ""
            from = ""
            when = view.when
            via = view.via
            open()
        }

        function submit() {
            const params = {part: part.id, event: eventField.text, when: when}
            if (from !== "")
                params.from = from
            if (via !== "")
                params.via = via
            Registry.runAction("part.addTrigger", params)
            close()
        }

        anchors.centerIn: parent
        padding: Theme.space4
        modal: true
        focus: true
        background: GlassPanel {}
        onOpened: eventField.forceActiveFocus()

        contentItem: GridLayout {
            columns: 2
            rowSpacing: Theme.space2
            columnSpacing: Theme.space2

            Label {
                Layout.columnSpan: 2
                text: Registry.actionInfo("part.addTrigger").title + ": " + form.part.name
                color: Theme.ink
                font.pixelSize: Theme.textTitle
            }
            TextField {
                id: eventField
                objectName: "part.addTrigger:event"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                placeholderText: "Name the game event, Return to add"
                placeholderTextColor: Theme.inkDim
                ToolTip.text: "Name the game event that moves playback here"
                ToolTip.visible: hovered && !activeFocus
                ToolTip.delay: Theme.tooltipDelay
                color: Theme.ink
                font.pixelSize: Theme.textLabel
                background: Rectangle {
                    color: Theme.graphite
                    radius: Theme.radiusClip
                    border.color: Theme.rule
                }
                onAccepted: if (text !== "") form.submit()
            }
            Label {
                text: "from"
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
            }
            SearchCombo {
                objectName: "part.addTrigger:from"
                model: form.part.froms
                currentId: form.from
                toolTip: "Choose the part the event moves from"
                Layout.fillWidth: true
                onPicked: entry => form.from = entry.id
            }
            Label {
                text: "when"
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
            }
            SearchCombo {
                objectName: "part.addTrigger:when"
                model: view.parts.whens
                currentId: form.when
                toolTip: "Choose when the part starts"
                Layout.fillWidth: true
                onPicked: entry => form.when = entry.id
            }
            Label {
                text: "via"
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
            }
            SearchCombo {
                objectName: "part.addTrigger:via"
                model: view.parts.fills
                currentId: form.via
                toolTip: "Choose the fill to play first"
                Layout.fillWidth: true
                onPicked: entry => form.via = entry.id
            }
            ChromeButton {
                objectName: "part.addTrigger:submit"
                actionId: "part.addTrigger"
                iconName: "plus"
                enabled: eventField.text !== ""
                Layout.columnSpan: 2
                Layout.alignment: Qt.AlignRight
                run: () => form.submit()
            }
        }
    }
}
