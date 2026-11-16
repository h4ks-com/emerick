import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App
import Emerick.Ui

// What the selected drummer region of the track plays: its style, feel, fills, right hand and kit pieces.
ColumnLayout {
    id: drummerInspector
    property string trackId
    readonly property var region: Tracks.revision >= 0 && Nav.selectedClips.length > 0
                                  ? Registry.runAction("drummer.region", {track: trackId}) : ({})
    readonly property string clipId: region.clip ?? ""
    readonly property var settings: region.settings ?? ({})
    readonly property bool shown: clipId !== ""
    spacing: Theme.space1

    function setRegion(params) {
        return {id: "drummer.setRegion", params: Object.assign({clip: drummerInspector.clipId}, params)}
    }

    component FieldLabel: Label {
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
        Layout.topMargin: Theme.space2
    }

    component UnitNumber: DragNumber {
        required property string key
        objectName: "drummer.setRegion:" + drummerInspector.clipId + ":" + key
        actionId: "drummer.setRegion"
        value: drummerInspector.settings[key] ?? 0
        from: 0
        to: 1
        step: 0.01
        textFromValue: number => Math.round(number * 100) + " %"
        actionsFor: number => [drummerInspector.setRegion({[key]: number})]
        Layout.fillWidth: true
    }

    Label {
        visible: !drummerInspector.shown
        text: "Select a drummer region to edit it"
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
        Layout.topMargin: Theme.space2
    }

    RowLayout {
        visible: drummerInspector.shown
        spacing: Theme.space1
        Layout.topMargin: Theme.space2
        Layout.fillWidth: true
        SearchCombo {
            id: style
            objectName: "drummer.setRegion:" + drummerInspector.clipId + ":style"
            model: (drummerInspector.region.styles ?? []).map(style => ({id: style.name, name: style.title}))
            currentId: drummerInspector.settings.style ?? ""
            missingText: "Choose style"
            toolTip: Registry.actionInfo("drummer.setRegion").title
            onPicked: entry => Registry.runAction("drummer.setRegion", {clip: drummerInspector.clipId, style: entry.id})
            Layout.fillWidth: true
        }
        ChromeButton {
            objectName: "drummer.regenerate:" + drummerInspector.clipId
            actionId: "drummer.regenerate"
            params: ({clip: drummerInspector.clipId})
            iconName: "repeat"
            hint: "Regenerate drummer region"
            implicitWidth: Theme.headerButton
            implicitHeight: Theme.headerButton
        }
    }

    FieldLabel { text: "Complexity"; visible: drummerInspector.shown }
    UnitNumber { key: "complexity"; visible: drummerInspector.shown }
    FieldLabel { text: "Loudness"; visible: drummerInspector.shown }
    UnitNumber { key: "loudness"; visible: drummerInspector.shown }
    FieldLabel { text: "Fill amount"; visible: drummerInspector.shown }
    UnitNumber { key: "fillAmount"; visible: drummerInspector.shown }

    RowLayout {
        visible: drummerInspector.shown
        spacing: Theme.space1
        Layout.topMargin: Theme.space2
        Layout.fillWidth: true
        ChromeButton {
            id: fillLength
            objectName: "drummer.setRegion:" + drummerInspector.clipId + ":fillBars"
            actionId: "drummer.setRegion"
            text: (drummerInspector.settings.fillBars ?? 1) === 2 ? "2-bar fills" : "1-bar fills"
            hint: "Set fill length in bars of the time feel"
            menu: fillMenu
            implicitHeight: Theme.headerButton
            Layout.fillWidth: true
            GlassMenu {
                id: fillMenu
                objectName: fillLength.objectName + ":menu"
                Instantiator {
                    model: [1, 2]
                    delegate: ActionMenuItem {
                        required property int modelData
                        objectName: fillLength.objectName + ":" + modelData
                        actionId: "drummer.setRegion"
                        title: modelData === 1 ? "Play 1-bar fills" : "Play 2-bar fills"
                        params: ({clip: drummerInspector.clipId, fillBars: modelData})
                    }
                    onObjectAdded: (index, object) => fillMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => fillMenu.removeItem(object)
                }
            }
        }
        ChromeButton {
            id: rightHand
            objectName: "drummer.setRegion:" + drummerInspector.clipId + ":rightHand"
            actionId: "drummer.setRegion"
            text: (drummerInspector.region.rightHands ?? []).find(hand => hand.name === drummerInspector.settings.rightHand)?.title ?? ""
            hint: "Choose what the right hand plays"
            menu: handMenu
            implicitHeight: Theme.headerButton
            Layout.fillWidth: true
            GlassMenu {
                id: handMenu
                objectName: rightHand.objectName + ":menu"
                Instantiator {
                    model: drummerInspector.region.rightHands ?? []
                    delegate: ActionMenuItem {
                        required property var modelData
                        objectName: rightHand.objectName + ":" + modelData.name
                        actionId: "drummer.setRegion"
                        title: modelData.title
                        params: ({clip: drummerInspector.clipId, rightHand: modelData.name})
                    }
                    onObjectAdded: (index, object) => handMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => handMenu.removeItem(object)
                }
            }
        }
    }

    ChromeButton {
        id: feel
        visible: drummerInspector.shown
        objectName: "drummer.setRegion:" + drummerInspector.clipId + ":feel"
        actionId: "drummer.setRegion"
        text: (drummerInspector.region.feels ?? []).find(each => each.name === drummerInspector.settings.feel)?.title ?? ""
        hint: "Choose the time feel; half time doubles fill and phrase length"
        menu: feelMenu
        implicitHeight: Theme.headerButton
        Layout.topMargin: Theme.space1
        Layout.fillWidth: true
        GlassMenu {
            id: feelMenu
            objectName: feel.objectName + ":menu"
            Instantiator {
                model: drummerInspector.region.feels ?? []
                delegate: ActionMenuItem {
                    required property var modelData
                    objectName: feel.objectName + ":" + modelData.name
                    actionId: "drummer.setRegion"
                    title: modelData.title
                    params: ({clip: drummerInspector.clipId, feel: modelData.name})
                }
                onObjectAdded: (index, object) => feelMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => feelMenu.removeItem(object)
            }
        }
    }

    FieldLabel { text: "Swing"; visible: drummerInspector.shown }
    DragNumber {
        visible: drummerInspector.shown
        objectName: "drummer.setRegion:" + drummerInspector.clipId + ":swing"
        actionId: "drummer.setRegion"
        value: drummerInspector.settings.swing ?? 50
        from: 50
        to: 75
        step: 0.5
        decimals: 1
        actionsFor: number => [drummerInspector.setRegion({swing: number})]
        Layout.fillWidth: true
    }
    FieldLabel { text: "Humanize"; visible: drummerInspector.shown }
    UnitNumber { key: "humanize"; visible: drummerInspector.shown }

    FieldLabel { text: "Kit pieces"; visible: drummerInspector.shown }
    Repeater {
        model: drummerInspector.shown ? drummerInspector.region.pieces : []
        RowLayout {
            id: piece
            required property var modelData
            readonly property var setting: drummerInspector.settings.pieces?.[modelData.name] ?? ({on: true, level: 1})
            spacing: Theme.space1
            Layout.fillWidth: true
            ChromeButton {
                objectName: "drummer.setRegion:" + drummerInspector.clipId + ":" + piece.modelData.name + ":on"
                actionId: "drummer.setRegion"
                params: ({clip: drummerInspector.clipId, piece: piece.modelData.name, on: !piece.setting.on})
                active: piece.setting.on
                activeColor: Theme.ink
                text: piece.modelData.title
                hint: piece.setting.on ? "Mute " + piece.modelData.title : "Play " + piece.modelData.title
                implicitHeight: Theme.headerButton
                Layout.fillWidth: true
            }
            DragNumber {
                objectName: "drummer.setRegion:" + drummerInspector.clipId + ":" + piece.modelData.name + ":level"
                actionId: "drummer.setRegion"
                value: piece.setting.level
                from: 0
                to: 1
                step: 0.01
                textFromValue: number => Math.round(number * 100) + " %"
                actionsFor: number => [drummerInspector.setRegion({piece: piece.modelData.name, level: number})]
                Layout.preferredWidth: Theme.channelPickerWidth
            }
        }
    }
}
