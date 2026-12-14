import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// A short message at the bottom of the window that goes away on its own.
Popup {
    id: toast
    objectName: "toast"
    property string text

    x: Math.round((parent.width - width) / 2)
    y: parent.height - height - Theme.space4
    padding: Theme.space3
    closePolicy: Popup.NoAutoClose

    function show(message) {
        text = message
        open()
        hideTimer.restart()
    }

    Timer {
        id: hideTimer
        interval: Theme.toastMilliseconds
        onTriggered: toast.close()
    }

    background: GlassPanel {}

    contentItem: Label {
        objectName: "toast.text"
        text: toast.text
        color: Theme.ink
        font.pixelSize: Theme.textBody
    }
}
