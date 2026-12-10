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

    function nextGameParamName() {
        let number = 1
        while (Project.gameParams.some(game => game.name === "Parameter " + number)) {
            ++number
        }
        return "Parameter " + number
    }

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
                visible: !Registry.readOnly
            }
            ChromeButton {
                objectName: "dynamic.export"
                visible: !Registry.readOnly
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: Theme.space3
            ChromeButton {
                objectName: "gameParam.add"
                visible: !Registry.readOnly
                iconName: "plus"
                params: ({name: view.nextGameParamName()})
            }
            Repeater {
                model: Project.gameParams.length
                delegate: RowLayout {
                    id: paramSlider
                    required property int index
                    readonly property var game: Project.gameParams[index] ?? {id: "", name: "", min: 0, max: 1, default: 0, value: 0}
                    spacing: Theme.space2
                    Label {
                        visible: Registry.readOnly
                        text: paramSlider.game.name
                        color: Theme.ink
                        font.pixelSize: Theme.textLabel
                    }
                    TextField {
                        visible: !Registry.readOnly
                        objectName: "gameParam.edit:" + paramSlider.game.id + ":name"
                        text: paramSlider.game.name
                        placeholderText: "Name the game parameter"
                        placeholderTextColor: Theme.inkDim
                        ToolTip.text: "Rename the game parameter"
                        ToolTip.visible: hovered && !activeFocus
                        ToolTip.delay: Theme.tooltipDelay
                        color: Theme.ink
                        font.pixelSize: Theme.textLabel
                        implicitWidth: Theme.channelPickerWidth
                        background: Rectangle {
                            color: Theme.graphite
                            radius: Theme.radiusClip
                            border.color: Theme.rule
                        }
                        onEditingFinished: {
                            if (text !== paramSlider.game.name) {
                                Registry.runAction("gameParam.edit", {param: paramSlider.game.id, name: text})
                            }
                        }
                    }
                    DragNumber {
                        objectName: "gameParam.edit:" + paramSlider.game.id + ":min"
                        visible: !Registry.readOnly
                        actionId: "gameParam.edit"
                        toolTip: "Set the lowest value"
                        step: 0.1
                        decimals: 2
                        value: paramSlider.game.min
                        implicitWidth: Theme.channelPickerWidth
                        actionsFor: number => [{id: "gameParam.edit", params: {param: paramSlider.game.id, min: number}}]
                    }
                    DragNumber {
                        objectName: "gameParam.edit:" + paramSlider.game.id + ":default"
                        visible: !Registry.readOnly
                        actionId: "gameParam.edit"
                        toolTip: "Set the starting value"
                        step: 0.1
                        decimals: 2
                        value: paramSlider.game.default
                        implicitWidth: Theme.channelPickerWidth
                        actionsFor: number => [{id: "gameParam.edit", params: {param: paramSlider.game.id, default: number}}]
                    }
                    GameParamSlider {
                        game: paramSlider.game
                        Layout.preferredWidth: Theme.labelWidth
                    }
                    DragNumber {
                        objectName: "gameParam.edit:" + paramSlider.game.id + ":max"
                        visible: !Registry.readOnly
                        actionId: "gameParam.edit"
                        toolTip: "Set the highest value"
                        step: 0.1
                        decimals: 2
                        value: paramSlider.game.max
                        implicitWidth: Theme.channelPickerWidth
                        actionsFor: number => [{id: "gameParam.edit", params: {param: paramSlider.game.id, max: number}}]
                    }
                    ChromeButton {
                        objectName: "gameParam.remove:" + paramSlider.game.id
                        visible: !Registry.readOnly
                        actionId: "gameParam.remove"
                        params: ({param: paramSlider.game.id})
                        iconName: "x"
                        iconColor: Theme.inkDim
                        implicitWidth: Theme.headerButton
                        implicitHeight: Theme.headerButton
                    }
                }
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
                        part: view.parts.pads[index] ?? {id: "", name: "", state: "idle", progress: 0, triggers: [], follows: [], roleTitle: "", lengthText: "", queuedIn: "", color: null, froms: [], tos: []}
                        when: view.when
                        via: view.via
                        onAddTriggerRequested: part => form.openFor(part)
                        onAddFollowRequested: part => followForm.openFor(part)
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

    PartForm {
        id: followForm
        objectName: "part.addFollow:form"
        actionId: "part.addFollow"
        iconName: "repeat"
        partName: part.name
        canSubmit: to !== "" && chanceField.acceptableInput
        property var part: ({id: "", name: "", tos: []})
        property string to: ""
        property string via

        function openFor(target) {
            part = target
            chanceField.text = "1"
            to = target.tos.length > 0 ? target.tos[0].id : ""
            via = ""
            open()
        }

        onOpened: chanceField.forceActiveFocus()
        onSubmitRequested: {
            const params = {part: part.id, to: to, chance: parseInt(chanceField.text)}
            if (via !== "")
                params.via = via
            Registry.runAction("part.addFollow", params)
            close()
        }

        PartFormChoice {
            label: "to"
            comboName: "part.addFollow:to"
            choices: followForm.part.tos
            currentId: followForm.to
            toolTip: "Choose the part to play at the end"
            onPicked: entry => followForm.to = entry.id
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Label {
                text: "chance"
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
                Layout.preferredWidth: Theme.partFormLabelWidth
            }
            PartFormText {
                id: chanceField
                objectName: "part.addFollow:chance"
                tip: "Give how often this part plays next, against the part's other follow actions"
                placeholderText: "Give the chance, Return to add"
                validator: IntValidator {
                    bottom: 0
                }
                onAccepted: if (acceptableInput) followForm.submitRequested()
            }
        }
        PartFormChoice {
            label: "via"
            comboName: "part.addFollow:via"
            choices: view.parts.fills
            currentId: followForm.via
            toolTip: "Choose the fill to play first"
            onPicked: entry => followForm.via = entry.id
        }
    }

    PartForm {
        id: form
        objectName: "part.addTrigger:form"
        actionId: "part.addTrigger"
        iconName: "plus"
        partName: part.name
        canSubmit: eventField.text !== ""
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

        onOpened: eventField.forceActiveFocus()
        onSubmitRequested: {
            const params = {part: part.id, event: eventField.text, when: when}
            if (from !== "")
                params.from = from
            if (via !== "")
                params.via = via
            Registry.runAction("part.addTrigger", params)
            close()
        }

        PartFormText {
            id: eventField
            objectName: "part.addTrigger:event"
            tip: "Name the game event that moves playback here"
            placeholderText: "Name the game event, Return to add"
            onAccepted: if (text !== "") form.submitRequested()
        }
        PartFormChoice {
            label: "from"
            comboName: "part.addTrigger:from"
            choices: form.part.froms
            currentId: form.from
            toolTip: "Choose the part the event moves from"
            onPicked: entry => form.from = entry.id
        }
        PartFormChoice {
            label: "when"
            comboName: "part.addTrigger:when"
            choices: view.parts.whens
            currentId: form.when
            toolTip: "Choose when the part starts"
            onPicked: entry => form.when = entry.id
        }
        PartFormChoice {
            label: "via"
            comboName: "part.addTrigger:via"
            choices: view.parts.fills
            currentId: form.via
            toolTip: "Choose the fill to play first"
            onPicked: entry => form.via = entry.id
        }
    }
}
