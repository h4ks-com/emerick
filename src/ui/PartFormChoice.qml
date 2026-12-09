import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

RowLayout {
    id: row
    required property string label
    required property string toolTip
    required property var choices
    required property string currentId
    property string comboName
    signal picked(var entry)

    Layout.fillWidth: true
    spacing: Theme.space2

    Label {
        text: row.label
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
        Layout.preferredWidth: Theme.partFormLabelWidth
    }
    SearchCombo {
        objectName: row.comboName
        model: row.choices
        currentId: row.currentId
        toolTip: row.toolTip
        Layout.fillWidth: true
        onPicked: entry => row.picked(entry)
    }
}
