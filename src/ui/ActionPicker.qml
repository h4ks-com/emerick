import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// Asks for the value an action needs, with the same search-as-you-type list the settings use, and runs the action with
// the picked entry's params.
Popup {
    id: picker
    objectName: "picker"
    property string actionId
    property string title
    property var entries: []

    x: Math.round((parent.width - width) / 2)
    y: Theme.paletteTop
    width: Math.min(Theme.paletteWidth, parent.width - 2 * Theme.space4)
    padding: Theme.space2
    modal: true
    onOpened: choice.open()

    function ask(request) {
        actionId = request.id
        title = request.title
        entries = request.entries
        open()
    }

    background: GlassPanel {}

    contentItem: Column {
        spacing: Theme.space2

        Label {
            text: picker.title
            color: Theme.inkDim
            font.pixelSize: Theme.textLabel
            leftPadding: Theme.space2
        }
        SearchCombo {
            id: choice
            objectName: "picker.choice"
            model: picker.entries
            toolTip: picker.title
            missingText: "Search"
            width: parent.width
            onPicked: entry => {
                picker.close()
                Registry.runAction(picker.actionId, entry.params)
            }
        }
    }
}
