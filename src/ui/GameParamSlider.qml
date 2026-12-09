import QtQuick
import QtQuick.Controls.Basic
import Emerick.App

// A game parameter's live value from its min to its max. A drag sets it as dynamic.setParam does.
Slider {
    id: slider
    // {id, name, min, max, value} as Project.gameParams lists it.
    required property var game

    objectName: "dynamic.setParam:" + game.id
    from: game.min
    to: game.max
    value: game.value
    padding: 0
    implicitHeight: Theme.fadeHandle + Theme.space1
    HoverHandler {
        id: pointer
    }
    ToolTip.visible: pressed || pointer.hovered
    ToolTip.delay: Theme.tooltipDelay
    ToolTip.text: "Set " + game.name + "   " + value.toFixed(2)
    onMoved: Registry.runAction("dynamic.setParam", {param: game.id, value: value})
    background: Rectangle {
        x: slider.leftPadding
        y: slider.topPadding + (slider.availableHeight - height) / 2
        width: slider.availableWidth
        height: Theme.faderGroove
        radius: height / 2
        color: Theme.graphite
        Rectangle {
            width: slider.visualPosition * parent.width
            height: parent.height
            radius: parent.radius
            color: Theme.inkDim
        }
    }
    handle: Rectangle {
        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
        y: slider.topPadding + (slider.availableHeight - height) / 2
        width: Theme.fadeHandle + Theme.space1
        height: width
        radius: width / 2
        color: slider.pressed ? Theme.ink : Theme.inkDim
    }
}
