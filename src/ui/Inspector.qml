import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

Rectangle {
    id: inspector
    objectName: "inspector"
    color: Theme.slate

    readonly property DragGroup dragGroup: DragGroup {
        target: inspector
    }
    readonly property bool severalTracks: Nav.selectedTracks.length > 1
    readonly property bool presetsShown: Registry.actionInfo("track.loadPreset").title !== undefined

    function mixed(role) {
        return severalTracks && Tracks.revision >= 0 && !Tracks.sameAcross(Nav.selectedTracks, role)
    }

    component RouteLabel: Label {
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
        Layout.topMargin: Theme.space2
    }

    component AudioRoute: AudioRoutePicker {
        required property string actionId
        required property string trackId
        name: actionId + ":" + trackId
        toolTip: Registry.actionInfo(actionId).title
        onPicked: params => Registry.runAction(actionId, Object.assign({track: trackId, selection: true}, params))
        Layout.fillWidth: true
    }

    component MidiRoute: RowLayout {
        id: midiRoute
        required property string actionId
        required property string trackId
        required property var ports
        required property var route
        property bool mixed: false
        Layout.fillWidth: true
        RouteCombo {
            actionId: midiRoute.actionId
            trackId: midiRoute.trackId
            model: midiRoute.ports
            currentId: midiRoute.route.source
            mixed: midiRoute.mixed
            Layout.fillWidth: true
        }
        RouteCombo {
            actionId: midiRoute.actionId
            trackId: midiRoute.trackId
            part: "channel"
            model: Project.routeDevices.midiChannels
            currentId: String(midiRoute.route.channel)
            mixed: midiRoute.mixed
            Layout.preferredWidth: Theme.channelPickerWidth
        }
    }

    // A clip number that, with several clips selected, applies to every one of them as one undo step.
    component ClipNumber: DragNumber {
        required property var clipPanel
        objectName: actionId + ":" + (clipPanel.clip ? clipPanel.clip.id : "") + ":" + param
        badge: Nav.selectedClips.length > 1 ? Nav.selectedClips.length + " clips" : ""
        actionsFor: number => clipPanel.clipCalls(actionId, {[param]: number})
        Layout.fillWidth: true
    }

    // The shape choices of a fade, which apply to every selected clip. Fade out icons mirror the fade in ones.
    component FadeShapes: RowLayout {
        id: shapes
        required property string actionId
        required property string current
        property bool mirrored: false
        spacing: 0
        Repeater {
            model: Registry.actionInfo(shapes.actionId).choices
            ChromeButton {
                required property var modelData
                objectName: shapes.actionId + ":" + modelData.id
                actionId: shapes.actionId
                params: modelData.params
                iconName: "fade-" + modelData.id
                hint: modelData.title
                active: shapes.current === modelData.id
                transform: Scale {
                    origin.x: Theme.buttonHeight / 2
                    xScale: shapes.mirrored ? -1 : 1
                }
            }
        }
    }

    component PositionNumber: ClipNumber {
        property bool duration: false
        step: Project.ticksPerBeat / 4
        from: 0
        textFromValue: ticks => Project.ticksText(Math.round(ticks), duration)
        valueFromText: text => {
            const ticks = Project.parseTicks(text, duration)
            return ticks < 0 ? NaN : ticks
        }
    }

    Flickable {
        objectName: "inspector.scroll"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: markers.top
        anchors.bottomMargin: Theme.space3
        contentHeight: contentItem.childrenRect.height + 2 * Theme.space3
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar {}

        Repeater {
            model: Tracks
            delegate: ColumnLayout {
                id: panel
                required property string trackId
                required property string name
                required property var clips
                required property bool audioRoutes
                required property bool midiRoutes
                required property bool busRoutes
                required property bool playsAudio
                required property string instrumentId
                required property string instrumentName
                required property string inspectorComponent
                required property var sends
                required property var inserts
                required property string preset
                required property var audioIn
                required property var audioOut
                required property var midiIn
                required property var midiOut
                required property real pan
                required property real recordDelayMs
                required property real gainDb
                required property real trimDb
                required property bool mute
                required property bool solo
                required property bool armed
                required property bool monitor
                readonly property bool records: !busRoutes
                readonly property var instrument: Project.instruments[trackId]
                readonly property var clip: visible && Nav.selectedClips.length > 0
                                            ? clips.find(entry => entry.id === Nav.selectedClips[0]) : undefined
                readonly property bool audioClip: clip !== undefined && clip.type === "audio"
                readonly property bool severalClips: Nav.selectedClips.length > 1

                function clipCalls(actionId, params) {
                    return Nav.selectedClips.map(id => ({id: actionId, params: Object.assign({clip: id}, params)}))
                }
                visible: trackId === Nav.selectedTrack
                x: Theme.space3
                y: Theme.space3
                width: parent.width - 2 * Theme.space3
                spacing: Theme.space1

                Label {
                    objectName: "inspector.trackTitle"
                    text: inspector.severalTracks ? Nav.selectedTracks.length + " tracks" : panel.name
                    color: Theme.ink
                    font.pixelSize: Theme.textBody
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                RowLayout {
                    spacing: Theme.space1
                    Repeater {
                        model: [{flag: "track.setMute", text: "M", role: "mute", color: Theme.mute, recording: false},
                            {flag: "track.setSolo", text: "S", role: "solo", color: Theme.tape, recording: false},
                            {flag: "track.setArm", text: "R", role: "armed", color: Theme.rec, recording: true},
                            {flag: "track.setMonitor", text: "I", role: "monitor", color: Theme.tape, recording: true}]
                        FlagButton {
                            required property var modelData
                            objectName: modelData.flag + ":" + panel.trackId + ":inspector"
                            visible: panel.records || !modelData.recording
                            trackId: panel.trackId
                            flag: modelData.flag
                            value: panel[modelData.role]
                            text: modelData.text
                            activeColor: modelData.color
                        }
                    }
                    TrimKnob {
                        objectName: "track.setTrim:" + panel.trackId + ":inspector"
                        visible: panel.playsAudio
                        trackId: panel.trackId
                        trimDb: panel.trimDb
                    }
                    GainReadout {
                        objectName: "track.setGain:" + panel.trackId + ":inspector"
                        trackId: panel.trackId
                        gainDb: panel.gainDb
                        framed: true
                        textColor: Theme.ink
                        font.pixelSize: Theme.textLabel
                        badge: inspector.mixed("gainDb") ? "Mixed" : ""
                        Layout.fillWidth: true
                    }
                }

                RouteLabel { text: "Record delay"; visible: panel.records }
                DragNumber {
                    visible: panel.records
                    objectName: "track.setRecordDelay:" + panel.trackId
                    actionId: "track.setRecordDelay"
                    value: panel.recordDelayMs
                    from: -Theme.maxRecordDelayMs
                    to: Theme.maxRecordDelayMs
                    decimals: 1
                    unit: "ms"
                    badge: inspector.mixed("recordDelayMs") ? "Mixed" : ""
                    actionsFor: number => [{id: actionId, params: {track: panel.trackId, ms: number, selection: true}}]
                    Layout.fillWidth: true
                }

                RouteLabel { text: "Pan" }
                PanNumber {
                    trackId: panel.trackId
                    pan: panel.pan
                    badge: inspector.mixed("pan") ? "Mixed" : ""
                    Layout.fillWidth: true
                }

                RouteLabel { text: "Instrument"; visible: panel.midiRoutes }
                RowLayout {
                    visible: panel.midiRoutes
                    spacing: Theme.space1
                    Layout.fillWidth: true
                    // We list the plugins only while the picker is open, because the first listing scans them.
                    SearchCombo {
                        id: instrumentPicker
                        objectName: "instrument.load:" + panel.trackId
                        model: [{id: "", name: "None"}].concat(!instrumentPicker.popup.visible ? []
                            : Registry.actionInfo("instrument.load").choices.map(
                                choice => ({id: choice.id, name: choice.title, params: choice.params})))
                        currentId: panel.instrumentId
                        missingText: panel.instrumentName
                        toolTip: Registry.actionInfo("instrument.load").title
                        onPicked: entry => {
                            if (entry.id === panel.instrumentId) {
                                return
                            }
                            if (entry.id === "") {
                                Registry.runAction("instrument.remove", {track: panel.trackId})
                            } else {
                                Registry.runAction("instrument.load", Object.assign({track: panel.trackId}, entry.params))
                            }
                        }
                        Layout.fillWidth: true
                    }
                    ChromeButton {
                        objectName: "instrument.showEditor:" + panel.trackId + ":inspector"
                        visible: panel.instrument !== undefined && panel.instrument.editor
                        actionId: "instrument.showEditor"
                        params: ({track: panel.trackId})
                        iconName: "sliders"
                        implicitWidth: Theme.headerButton
                        implicitHeight: Theme.headerButton
                    }
                }

                // The model is a count, so a new value keeps each param's control, and a drag on it, alive. A plugin with
                // its own editor shows its settings there.
                Repeater {
                    model: panel.midiRoutes && panel.instrument !== undefined && !panel.instrument.editor
                           ? panel.instrument.params.length : 0
                    ColumnLayout {
                        id: setting
                        required property int index
                        readonly property var modelData: panel.instrument?.params[index]
                            ?? {id: 0, name: "", min: 0, max: 0, value: 0, stepped: false, text: "", choices: [], shown: false}
                        readonly property string controlName: "instrument.setParam:" + panel.trackId + ":" + modelData.id
                        visible: modelData.shown
                        spacing: Theme.space1
                        Layout.fillWidth: true

                        function set(value) {
                            return {id: "instrument.setParam", params: {track: panel.trackId, param: setting.modelData.id, value: value}}
                        }

                        readonly property bool previewsVoice:
                            panel.instrument?.params.findIndex(param => param.choices.length > 0 && param.shown) === index
                        readonly property bool isSwitch: setting.modelData.stepped && setting.modelData.min === 0
                                                         && setting.modelData.max === 1
                        RouteLabel { text: setting.modelData.name; visible: !setting.isSwitch }
                        Loader {
                            sourceComponent: setting.isSwitch ? switchButton
                                           : setting.modelData.choices.length > 0 ? choicePicker : numberField
                            Layout.fillWidth: !setting.isSwitch
                        }
                        Component {
                            id: switchButton
                            ChromeButton {
                                objectName: setting.controlName
                                actionId: "instrument.setParam"
                                params: setting.set(setting.modelData.value >= 0.5 ? 0 : 1).params
                                active: setting.modelData.value >= 0.5
                                activeColor: Theme.ink
                                text: setting.modelData.name
                                hint: "Turn " + setting.modelData.name.toLowerCase() + (setting.modelData.value >= 0.5 ? " off" : " on")
                                implicitHeight: Theme.headerButton
                            }
                        }
                        Component {
                            id: choicePicker
                            SearchCombo {
                                objectName: setting.controlName
                                model: setting.modelData.choices.map(
                                    (name, index) => ({id: String(setting.modelData.min + index), name: name}))
                                currentId: String(Math.round(setting.modelData.value))
                                missingText: setting.modelData.text
                                toolTip: Registry.actionInfo("instrument.setParam").title
                                previewActionId: setting.previewsVoice ? "voices.audition" : ""
                                previewOwner: panel.trackId
                                previewBusy: VoicePreview.busyTrack === panel.trackId
                                onPreviewRequested: entry => VoicePreview.play(panel.trackId, setting.modelData.id, entry.name)
                                onPicked: entry => {
                                    const call = setting.set(Number(entry.id))
                                    Registry.runAction(call.id, call.params)
                                }
                            }
                        }
                        Component {
                            id: numberField
                            DragNumber {
                                objectName: setting.controlName
                                actionId: "instrument.setParam"
                                value: setting.modelData.value
                                from: setting.modelData.min
                                to: setting.modelData.max
                                step: setting.modelData.stepped ? 1 : (setting.modelData.max - setting.modelData.min) / 100
                                decimals: setting.modelData.stepped ? 0 : 2
                                actionsFor: number => [setting.set(number)]
                            }
                        }
                    }
                }

                Loader {
                    active: panel.inspectorComponent !== ""
                    visible: active
                    source: panel.inspectorComponent
                    onLoaded: item.trackId = Qt.binding(() => panel.trackId)
                    Layout.fillWidth: true
                }

                RouteLabel { text: "Audio input"; visible: panel.audioRoutes }
                AudioRoute {
                    visible: panel.audioRoutes
                    actionId: "track.setAudioIn"
                    trackId: panel.trackId
                    devices: Project.routeDevices.audioIn
                    route: panel.audioIn
                    mixed: inspector.mixed("audioIn")
                }
                RouteLabel { text: "Audio output"; visible: panel.playsAudio }
                AudioRoute {
                    visible: panel.playsAudio
                    actionId: "track.setAudioOut"
                    trackId: panel.trackId
                    devices: Project.routeDevices.audioOut
                    route: panel.audioOut
                    mixed: inspector.mixed("audioOut")
                }
                TrackAnalysisRow {
                    visible: panel.playsAudio
                    trackId: panel.trackId
                }

                RouteLabel { text: "Inserts"; visible: panel.playsAudio }
                TrackPresetButton {
                    visible: panel.playsAudio && !Registry.readOnly && inspector.presetsShown
                    trackId: panel.trackId
                    preset: panel.preset
                    Layout.fillWidth: true
                }
                InsertList {
                    visible: panel.playsAudio
                    trackId: panel.trackId
                    inserts: panel.inserts
                    Layout.fillWidth: true
                }

                RouteLabel { text: "Sends"; visible: panel.playsAudio }
                SendList {
                    visible: panel.playsAudio
                    trackId: panel.trackId
                    sends: panel.sends
                    Layout.fillWidth: true
                }

                RouteLabel { text: "MIDI input"; visible: panel.midiRoutes }
                MidiRoute {
                    visible: panel.midiRoutes
                    actionId: "track.setMidiIn"
                    trackId: panel.trackId
                    ports: Project.routeDevices.midiIn.concat(Project.midiSources.filter(source => source.id !== panel.trackId))
                    route: panel.midiIn
                    mixed: inspector.mixed("midiIn")
                }
                RouteLabel { text: "MIDI output"; visible: panel.midiRoutes }
                MidiRoute {
                    visible: panel.midiRoutes
                    actionId: "track.setMidiOut"
                    trackId: panel.trackId
                    ports: Project.routeDevices.midiOut
                    route: panel.midiOut
                    mixed: inspector.mixed("midiOut")
                }
                WarningBadge {
                    objectName: "inspector.trackErrors"
                    message: Project.trackErrors[panel.trackId] ?? ""
                    Layout.topMargin: Theme.space2
                }

                Loader {
                    active: panel.clip !== undefined
                    Layout.topMargin: Theme.space4
                    Layout.fillWidth: true
                    sourceComponent: clipProperties
                }

                Component {
                    id: clipProperties
                    GridLayout {
                    columns: 2
                    columnSpacing: Theme.space2
                    rowSpacing: Theme.space1

                    Label {
                        objectName: "inspector.clipTitle"
                        text: panel.severalClips ? Nav.selectedClips.length + " clips" : panel.clip ? [...new Set([panel.name, panel.clip.title])].filter(Boolean).join("   ") : ""
                        color: Theme.ink
                        font.pixelSize: Theme.textBody
                        font.weight: Font.Medium
                        Layout.columnSpan: 2
                    }
                    RouteLabel { text: "Start" }
                    PositionNumber {
                        clipPanel: panel
                        actionId: "clip.move"
                        param: "start"
                        value: panel.clip ? panel.clip.start : 0
                        // clip.move moves the whole selection by the same offset itself.
                        actionsFor: number => [{id: "clip.move", params: {clip: panel.clip.id, start: number, selection: true}}]
                    }
                    RouteLabel { text: "End"; visible: !panel.severalClips }
                    PositionNumber {
                        visible: !panel.severalClips
                        clipPanel: panel
                        actionId: panel.clip && panel.clip.looped ? "clip.setLoopLength" : "clip.resize"
                        param: "end"
                        from: panel.clip ? panel.clip.start + 1 : 0
                        value: panel.clip ? panel.clip.end : 0
                    }
                    RouteLabel { text: "Length" }
                    PositionNumber {
                        clipPanel: panel
                        actionId: "clip.resize"
                        param: "length"
                        duration: true
                        from: 1
                        value: panel.clip ? panel.clip.length : 0
                    }
                    RouteLabel { text: "Loop"; visible: !panel.audioClip }
                    ChromeButton {
                        objectName: "clip.loop:" + (panel.clip ? panel.clip.id : "")
                        visible: !panel.audioClip
                        actionId: "clip.loop"
                        iconName: "repeat"
                        active: panel.clip !== undefined && panel.clip.looped === true
                    }
                    RouteLabel {
                        text: "Fades"
                        visible: panel.audioClip
                        Layout.columnSpan: 2
                    }
                    RouteLabel { text: "In"; visible: panel.audioClip }
                    ClipNumber {
                        visible: panel.audioClip
                        clipPanel: panel
                        actionId: "clip.setFade"
                        param: "fadeIn"
                        from: 0
                        to: panel.clip ? panel.clip.length : 0
                        step: Project.ticksPerBeat / 16
                        unit: "ticks"
                        value: panel.audioClip ? panel.clip.fadeIn : 0
                    }
                    RouteLabel { text: "In shape"; visible: panel.audioClip }
                    FadeShapes {
                        visible: panel.audioClip
                        actionId: "clip.setFadeInShape"
                        current: panel.audioClip ? panel.clip.fadeInShape : ""
                    }
                    RouteLabel { text: "In curve"; visible: panel.audioClip }
                    ClipNumber {
                        visible: panel.audioClip
                        clipPanel: panel
                        actionId: "clip.setFade"
                        param: "fadeInCurve"
                        from: -1
                        to: 1
                        step: 0.05
                        decimals: 2
                        value: panel.audioClip ? panel.clip.fadeInCurve : 0
                    }
                    RouteLabel { text: "Out"; visible: panel.audioClip }
                    ClipNumber {
                        visible: panel.audioClip
                        clipPanel: panel
                        actionId: "clip.setFade"
                        param: "fadeOut"
                        from: 0
                        to: panel.clip ? panel.clip.length : 0
                        step: Project.ticksPerBeat / 16
                        unit: "ticks"
                        value: panel.audioClip ? panel.clip.fadeOut : 0
                    }
                    RouteLabel { text: "Out shape"; visible: panel.audioClip }
                    FadeShapes {
                        visible: panel.audioClip
                        actionId: "clip.setFadeOutShape"
                        current: panel.audioClip ? panel.clip.fadeOutShape : ""
                        mirrored: true
                    }
                    RouteLabel { text: "Out curve"; visible: panel.audioClip }
                    ClipNumber {
                        visible: panel.audioClip
                        clipPanel: panel
                        actionId: "clip.setFade"
                        param: "fadeOutCurve"
                        from: -1
                        to: 1
                        step: 0.05
                        decimals: 2
                        value: panel.audioClip ? panel.clip.fadeOutCurve : 0
                    }
                    RouteLabel { text: "Gain"; visible: panel.audioClip }
                    ClipNumber {
                        visible: panel.audioClip
                        clipPanel: panel
                        actionId: "clip.setGain"
                        param: "db"
                        from: Theme.gainMinDb
                        to: Theme.clipGainMaxDb
                        step: Theme.gainStepDb
                        decimals: 1
                        unit: "dB"
                        value: panel.audioClip ? panel.clip.gainDb : 0
                    }
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.bottom: markers.top
        anchors.bottomMargin: Theme.space2
        width: parent.width
        height: Theme.hairline
        color: Theme.rule
    }

    ColumnLayout {
        id: markers
        objectName: "inspector.markers"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.space3
        spacing: Theme.space1

        RowLayout {
            spacing: 0
            Label {
                text: "Markers"
                color: Theme.ink
                font.pixelSize: Theme.textBody
                font.weight: Font.Medium
                Layout.fillWidth: true
            }
            Repeater {
                model: [{id: "marker.previous", icon: "caret-left"}, {id: "marker.next", icon: "caret-right"},
                    {id: "marker.add", icon: "plus"}]
                ChromeButton {
                    required property var modelData
                    objectName: modelData.id + ":inspector"
                    actionId: modelData.id
                    iconName: modelData.icon
                    iconColor: Theme.inkDim
                }
            }
        }
        Label {
            visible: Nav.markerListOpen && Project.markers.length === 0
            text: "No markers yet, click + or press " + Theme.shortcutText(Registry.actionInfo("marker.add").shortcut)
                  + " to add one at the playhead"
            color: Theme.inkDim
            font.pixelSize: Theme.textLabel
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        ListView {
            visible: Nav.markerListOpen
            clip: true
            model: Project.markers
            boundsBehavior: Flickable.StopAtBounds
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.min(count, Theme.markerListRows) * Theme.buttonHeight,
                                             Math.max(Theme.buttonHeight, inspector.height * Theme.markerListShare))
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property var modelData
                objectName: "marker.goto:" + modelData.id
                width: ListView.view.width
                height: Theme.buttonHeight
                highlighted: Nav.selectedMarker === modelData.id
                ToolTip.text: Registry.actionInfo("marker.goto").title + " " + modelData.number
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                onClicked: Registry.runAction("marker.goto", {marker: modelData.id})
                background: Rectangle {
                    radius: Theme.radiusClip
                    color: row.highlighted ? Theme.glow(Theme.tape) : row.hovered ? Theme.lift : Theme.clear
                }
                contentItem: RowLayout {
                    spacing: Theme.space2
                    Label {
                        text: row.modelData.number
                        color: Theme.inkDim
                        font.pixelSize: Theme.textLabel
                        font.features: {"tnum": 1}
                    }
                    Label {
                        text: row.modelData.name
                        color: Theme.ink
                        font.pixelSize: Theme.textLabel
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Label {
                        text: row.modelData.position
                        color: Theme.inkDim
                        font.pixelSize: Theme.textLabel
                        font.features: {"tnum": 1}
                    }
                }
            }
        }
    }

    Label {
        anchors.centerIn: parent
        visible: Nav.selectedTrack === ""
        text: "Select a track to see its routes"
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
    }
}
