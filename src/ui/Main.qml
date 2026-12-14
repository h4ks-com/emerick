import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Dialogs
import QtQuick.Layouts
import Emerick.App

ApplicationWindow {
    id: window
    objectName: "window.main"
    width: Theme.windowWidth
    height: Theme.windowHeight
    visible: true
    title: Project.name + (Project.edited ? "  •" : "")
    color: Theme.graphite

    // We set the palette for the stock controls and for the dialogs Qt draws itself on Linux.
    palette.window: Theme.slate
    palette.windowText: Theme.ink
    palette.base: Theme.lift
    palette.alternateBase: Theme.slate
    palette.text: Theme.ink
    palette.placeholderText: Theme.inkDim
    palette.button: Theme.lift
    palette.buttonText: Theme.ink
    palette.brightText: Theme.ink
    palette.highlight: Theme.rule
    palette.highlightedText: Theme.ink
    palette.light: Theme.lift
    palette.midlight: Theme.rule
    palette.mid: Theme.rule
    palette.dark: Theme.inkDim
    palette.shadow: Theme.graphite
    palette.toolTipBase: Theme.slate
    palette.toolTipText: Theme.ink

    // macOS shows these menus in its global menu bar; elsewhere they sit at the top of the window.
    menuBar: MenuBar {
        id: menus
        background: Rectangle {
            color: Theme.slate
        }
        Instantiator {
            model: Registry.menuBar
            delegate: ActionMenu {
                required property string modelData
                objectName: "menu." + modelData.toLowerCase()
                title: modelData
                menuName: modelData
            }
            onObjectAdded: (index, object) => menus.insertMenu(index, object)
            onObjectRemoved: (index, object) => menus.removeMenu(object)
        }
    }

    FileDialog {
        id: fileDialog
        property string actionId
        property var params
        onAccepted: Registry.runWithFile(actionId, selectedFile, params)
    }
    FolderDialog {
        id: folderDialog
        property string actionId
        property var params
        onAccepted: Registry.runWithFile(actionId, selectedFolder, params)
    }
    // macOS draws an application modal alert as its own window, whose corners stay clean where a sheet's are cut.
    MessageDialog {
        id: confirmDialog
        property string actionId
        modality: Qt.ApplicationModal
        buttons: MessageDialog.Ok | MessageDialog.Cancel
        onAccepted: Registry.runAction(actionId, {confirm: true})
    }
    MessageDialog {
        id: noticeDialog
        modality: Qt.ApplicationModal
        buttons: MessageDialog.Ok
        objectName: "dialog.notice"
    }
    Connections {
        target: Registry
        function onNoticeRaised(title, text, issues) {
            if (issues.length > 0) {
                issuesPanel.show(title, text, issues)
                return
            }
            noticeDialog.title = title
            noticeDialog.text = text
            noticeDialog.open()
        }
        function onFileDialogRequested(request) {
            if (request.mode === App.Folder) {
                folderDialog.actionId = request.id
                folderDialog.params = request.params
                folderDialog.title = request.title
                folderDialog.open()
                return
            }
            fileDialog.actionId = request.id
            fileDialog.params = request.params
            fileDialog.title = request.title
            fileDialog.fileMode = request.mode === App.Save ? FileDialog.SaveFile : FileDialog.OpenFile
            fileDialog.nameFilters = request.nameFilter ? [request.nameFilter] : []
            fileDialog.defaultSuffix = request.suffix
            fileDialog.open()
        }
        function onConfirmRequested(request) {
            confirmDialog.actionId = request.id
            confirmDialog.title = request.title
            confirmDialog.text = request.text
            confirmDialog.open()
        }
        function onPickerRequested(request) {
            actionPicker.ask(request)
        }
        function onToastRaised(text) {
            toast.show(text)
        }
    }

    ActionShortcuts {}

    Shortcut {
        sequence: "Escape"
        enabled: Registry.gesturing
        onActivated: Registry.cancelGesture()
    }

    header: GlassPanel {
        height: Theme.headerHeight
        radius: 0
        border.width: 0
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: Theme.hairline
            color: Theme.rule
        }
        Row {
            anchors.left: parent.left
            anchors.leftMargin: Theme.space3
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space1
            ChromeButton {
                objectName: "view.toggleInspector"
                iconName: "sidebar-simple"
                active: Nav.inspectorOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "view.toggleMixer"
                iconName: "sliders"
                active: Nav.mixerOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "view.toggleParts"
                iconName: "squares-four"
                active: Nav.partsOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "view.togglePianoRoll"
                iconName: "music-notes"
                active: Nav.pianoRollOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                id: projectButton
                objectName: "project.showMenu"
                iconName: "file"
                active: Nav.projectMenuOpen
                activeColor: Theme.ink
                ActionMenu {
                    objectName: "menu.project"
                    menuName: "Project"
                    y: projectButton.height + Theme.space1
                    visible: Nav.projectMenuOpen
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    onClosed: Nav.projectMenuOpen = false
                }
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                leftPadding: Theme.space1
                text: window.title
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
                elide: Text.ElideRight
                width: Math.min(implicitWidth, Theme.labelWidth)
            }
        }
        Row {
            anchors.centerIn: parent
            spacing: Theme.space3
            TransportBar {
                anchors.verticalCenter: parent.verticalCenter
            }
            TransportDisplay {
                anchors.verticalCenter: parent.verticalCenter
            }
            Repeater {
                model: Registry.transportBadges
                Loader {
                    required property string modelData
                    anchors.verticalCenter: parent.verticalCenter
                    visible: item !== null && item.shown
                    source: modelData
                }
            }
            IconImage {
                id: startReason
                objectName: "transport.startReason"
                anchors.verticalCenter: parent.verticalCenter
                visible: Project.startReason !== ""
                source: Theme.iconSource("magnet")
                sourceSize: Qt.size(Theme.iconSize, Theme.iconSize)
                color: Theme.inkDim
                HoverHandler {
                    id: startReasonHover
                }
                ToolTip.text: Project.startReason
                ToolTip.visible: startReasonHover.hovered
                ToolTip.delay: Theme.tooltipDelay
            }
            Repeater {
                model: Project.syncBadges
                Item {
                    id: sync
                    required property var modelData
                    readonly property string details: modelData.label + (modelData.detail ? "\n" + modelData.detail : "")
                    objectName: "transport.sync." + modelData.source
                    anchors.verticalCenter: parent.verticalCenter
                    implicitWidth: modelData.ok ? syncLabel.implicitWidth : syncWarning.implicitWidth
                    implicitHeight: modelData.ok ? syncLabel.implicitHeight : syncWarning.implicitHeight
                    Label {
                        id: syncLabel
                        visible: sync.modelData.ok
                        text: sync.modelData.label
                        color: Theme.inkDim
                        font.pixelSize: Theme.textSmall
                        HoverHandler {
                            id: syncHover
                        }
                        ToolTip.text: sync.details
                        ToolTip.visible: syncHover.hovered
                        ToolTip.delay: Theme.tooltipDelay
                    }
                    WarningBadge {
                        id: syncWarning
                        visible: !sync.modelData.ok
                        message: sync.details
                    }
                }
            }
            WarningBadge {
                objectName: "transport.streamError"
                anchors.verticalCenter: parent.verticalCenter
                message: Project.streamError
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: Theme.space3
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.space1
            ChromeButton {
                objectName: "view.toggleTuner"
                iconName: "gauge"
                active: Nav.tunerOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "view.toggleSpectrogram"
                iconName: "equalizer"
                active: Nav.spectrogramOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "library.open"
                iconName: "books"
                active: Nav.librariesOpen
                activeColor: Theme.ink
            }
            ChromeButton {
                objectName: "palette.open"
                iconName: "magnifying-glass"
            }
            ChromeButton {
                objectName: "settings.open"
                iconName: "gear-six"
            }
        }
    }

    RowLayout {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: pianoRollDock.top
        visible: Nav.page === App.Main
        spacing: 0
        Inspector {
            visible: Nav.inspectorOpen
            Layout.preferredWidth: Registry.settings["view.inspectorWidth"]
            Layout.fillHeight: true
            PaneEdge {
                settingId: "view.inspectorWidth"
                anchors.right: parent.right
                height: parent.height
            }
        }
        Rectangle {
            visible: Nav.inspectorOpen
            Layout.preferredWidth: Theme.hairline
            Layout.fillHeight: true
            color: Theme.rule
        }
        TrackList {
            visible: !Nav.partsOpen
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        Loader {
            active: Nav.partsOpen
            Layout.fillWidth: Nav.partsOpen
            Layout.fillHeight: Nav.partsOpen
            sourceComponent: PartsView {}
        }
    }

    // The open docks share at most dockShare of the window: each keeps its minimum and they give up the height above it
    // in proportion, so the tracks always keep the rest.
    readonly property var docks: [pianoRollDock, mixerDock, consoleDock].filter(dock => dock.active)
    readonly property real dockBudget: contentItem.height * Theme.dockShare
    readonly property real dockMinimums: docks.reduce((sum, dock) => sum + dock.minimum, 0)
    readonly property real dockWanted: docks.reduce((sum, dock) => sum + dock.panelHeight, 0)
    readonly property real dockGive: Math.min(1, Math.max(0, dockBudget - dockMinimums) / Math.max(1, dockWanted - dockMinimums))

    // A panel loads only while open, so its height lives here and survives closing it.
    component Dock: Loader {
        property real panelHeight
        property real minimum
        anchors.left: parent.left
        anchors.right: parent.right
        height: !active ? 0 : window.dockMinimums > window.dockBudget ? minimum * window.dockBudget / window.dockMinimums
                                                                        : minimum + (panelHeight - minimum) * window.dockGive
        function resizeBy(delta) {
            panelHeight = Math.max(minimum, Math.min(window.dockBudget, panelHeight + delta))
        }
    }

    Dock {
        id: pianoRollDock
        panelHeight: Theme.pianoRollHeight
        minimum: Theme.pianoRollMinHeight
        anchors.bottom: mixerDock.top
        active: Nav.pianoRollOpen && Nav.page === App.Main
        sourceComponent: PianoRoll {
            onResizeBy: delta => pianoRollDock.resizeBy(delta)
        }
    }

    Dock {
        id: mixerDock
        panelHeight: Theme.mixerHeight
        minimum: Theme.mixerMinHeight
        anchors.bottom: consoleDock.top
        active: Nav.mixerOpen && Nav.page === App.Main
        sourceComponent: Mixer {
            onResizeBy: delta => mixerDock.resizeBy(delta)
        }
    }

    Dock {
        id: consoleDock
        panelHeight: Theme.consoleHeight
        minimum: Theme.consoleMinHeight
        anchors.bottom: parent.bottom
        active: Nav.consoleOpen && Nav.page === App.Main
        sourceComponent: ConsolePanel {
            onResizeBy: delta => consoleDock.resizeBy(delta)
        }
    }

    Loader {
        anchors.fill: parent
        active: Nav.page === App.Settings
        sourceComponent: SettingsPage {}
    }

    CommandPalette {}
    ActionPicker {
        id: actionPicker
    }
    Toast {
        id: toast
    }

    HealthPanel {}

    ScriptsPanel {}

    IssuesPanel {
        id: issuesPanel
    }

    GlassPanel {
        id: healthNotice
        property bool shown: false
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.space4
        width: noticeButton.implicitWidth + 2 * Theme.space2
        height: noticeButton.implicitHeight + 2 * Theme.space2
        visible: shown && !Nav.healthOpen
        ChromeButton {
            id: noticeButton
            objectName: "project.health"
            anchors.centerIn: parent
            text: "Review " + Project.healthIssues.length + (Project.healthIssues.length === 1 ? " project issue" : " project issues")
            onClicked: healthNotice.shown = false
        }
        Timer {
            id: noticeTimer
            interval: Theme.noticeDuration
            onTriggered: healthNotice.shown = false
        }
        Connections {
            target: Project
            function onHealthChanged() {
                healthNotice.shown = Project.healthIssues.length > 0 && !Nav.healthOpen
                noticeTimer.restart()
            }
        }
        Connections {
            target: Nav
            function onChanged() {
                if (Nav.healthOpen)
                    healthNotice.shown = false
            }
        }
    }

    // We keep a ListModel in step with Nav so an open editor keeps its place when another opens, closes or rises.
    ListModel {
        id: openEditors
        function sync() {
            for (let row = count - 1; row >= 0; --row) {
                if (!Nav.editingInserts.includes(get(row).insertId))
                    remove(row)
            }
            for (const insert of Nav.editingInserts) {
                let found = false
                for (let row = 0; row < count; ++row)
                    found = found || get(row).insertId === insert
                if (!found)
                    append({insertId: insert})
            }
        }
    }
    Connections {
        target: Nav
        function onChanged() { openEditors.sync() }
    }
    Instantiator {
        model: openEditors
        delegate: InsertEditor {
            parent: window.contentItem
        }
        onObjectAdded: (index, editor) => {
            const before = objectAt(index - 1)
            if (before) {
                editor.x = before.x + Theme.space5 * 2
                editor.y = before.y + Theme.space5 * 2
            }
        }
    }

    Loader {
        active: Nav.tunerOpen
        sourceComponent: TunerWindow {}
    }
    Loader {
        active: Nav.spectrogramOpen
        sourceComponent: SpectrogramWindow {}
    }
    Loader {
        anchors.fill: parent
        active: Nav.librariesOpen
        sourceComponent: LibrariesPanel {}
    }
    Repeater {
        model: Registry.overlays
        Loader {
            required property string modelData
            anchors.fill: parent
            source: modelData
        }
    }

    Popup {
        objectName: "video.progress"
        anchors.centerIn: parent
        width: Theme.menuWidth
        padding: Theme.space5
        modal: true
        closePolicy: Popup.NoAutoClose
        visible: Video.running
        background: GlassPanel {}
        contentItem: Column {
            spacing: Theme.space2
            Label {
                text: "Rendering video " + Math.round(Video.progress * 100) + "%"
                color: Theme.ink
                font.pixelSize: Theme.textBody
                font.features: {"tnum": 1}
            }
            Rectangle {
                width: parent.width
                implicitHeight: Theme.progressHeight
                radius: height / 2
                color: Theme.rule
                Rectangle {
                    width: parent.width * Video.progress
                    height: parent.height
                    radius: parent.radius
                    color: Theme.tape
                }
            }
            ChromeButton {
                objectName: "video.cancel"
            }
        }
    }

    Popup {
        anchors.centerIn: parent
        padding: Theme.space5
        modal: true
        focus: true
        visible: Nav.aboutOpen
        onClosed: Nav.aboutOpen = false
        background: GlassPanel {}
        contentItem: Column {
            objectName: "about"
            spacing: Theme.space2
            Label {
                text: "Emerick"
                color: Theme.ink
                font.pixelSize: Theme.textTitle
            }
            Label {
                objectName: "about.version"
                text: "Version " + Qt.application.version
                color: Theme.ink
                font.pixelSize: Theme.textLabel
            }
            Label {
                text: "A small DAW for recording instruments. GPL-3.0-or-later."
                color: Theme.inkDim
                font.pixelSize: Theme.textLabel
            }
            ChromeButton {
                objectName: "app.openRepository"
            }
        }
    }
}
