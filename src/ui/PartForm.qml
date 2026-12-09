import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

Popup {
    id: form
    required property string actionId
    required property string partName
    required property string iconName
    property bool canSubmit: true
    default property alias fields: fieldColumn.data
    signal submitRequested

    anchors.centerIn: parent
    padding: Theme.space4
    modal: true
    focus: true
    background: GlassPanel {}

    contentItem: ColumnLayout {
        spacing: Theme.space2

        Label {
            text: Registry.actionInfo(form.actionId).title + ": " + form.partName
            color: Theme.ink
            font.pixelSize: Theme.textTitle
        }
        ColumnLayout {
            id: fieldColumn
            Layout.fillWidth: true
            spacing: Theme.space2
        }
        ChromeButton {
            objectName: form.actionId + ":submit"
            actionId: form.actionId
            iconName: form.iconName
            enabled: form.canSubmit
            Layout.alignment: Qt.AlignRight
            run: () => form.submitRequested()
        }
    }
}
