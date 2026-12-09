import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App
import Emerick.Ui

// The voice and language that sing the vocal track, and how far its phrases have rendered.
ColumnLayout {
    id: vocalInspector
    property string trackId
    // We read the renders again while phrases render, since a finished render edits nothing in the project.
    property int poll: 0
    readonly property var voices: (Voices.state.voices ?? []).map(voice => ({id: voice.id, name: voice.name}))
    readonly property var status: trackId !== "" && Tracks.revision >= 0 && poll >= 0 && voices !== undefined
                                  ? Registry.runAction("vocal.status", {track: trackId}) : ({})
    readonly property var track: status.tracks?.[0] ?? ({})
    readonly property var failures: (track.phrases ?? []).filter(phrase => phrase.state === "failed")
    readonly property var languageNames: ({en: "English", ja: "Japanese", zh: "Chinese", ko: "Korean", es: "Spanish",
                                           fr: "French", de: "German", it: "Italian", pt: "Portuguese"})
    readonly property var languages: withDefault("Default language", track.languages, code => languageNames[code] ?? code)
    readonly property var speakers: withDefault("Default speaker", track.speakers, name => name)
    spacing: Theme.space1

    function withDefault(label, ids, nameOf) {
        return [{id: "", name: label}].concat((ids ?? []).map(id => ({id: id, name: nameOf(id)})))
    }

    function setVoice(params) {
        Registry.runAction("vocal.setVoice", Object.assign({track: trackId, voice: track.voice ?? ""}, params))
    }

    component FieldLabel: Label {
        color: Theme.inkDim
        font.pixelSize: Theme.textLabel
        Layout.topMargin: Theme.space2
    }

    Timer {
        interval: 300
        repeat: true
        running: vocalInspector.track.rendering ?? false
        onTriggered: vocalInspector.poll++
    }

    FieldLabel { text: "Voice" }
    SearchCombo {
        objectName: "vocal.setVoice:" + vocalInspector.trackId
        visible: vocalInspector.voices.length > 0
        model: vocalInspector.voices
        currentId: vocalInspector.track.voice ?? ""
        missingText: "Choose voice"
        toolTip: Registry.actionInfo("vocal.setVoice").title
        onPicked: entry => vocalInspector.setVoice({voice: entry.id})
        Layout.fillWidth: true
    }
    ChromeButton {
        objectName: "voice.open:" + vocalInspector.trackId
        visible: vocalInspector.voices.length === 0
        actionId: "voice.open"
        text: "Install a voice"
        hint: "Import or download a singing voicebank"
        implicitHeight: Theme.headerButton
        Layout.fillWidth: true
    }

    FieldLabel { text: "Language"; visible: vocalInspector.languages.length > 1 }
    SearchCombo {
        objectName: "vocal.setVoice:" + vocalInspector.trackId + ":language"
        visible: vocalInspector.languages.length > 1
        model: vocalInspector.languages
        currentId: vocalInspector.track.language ?? ""
        acceptsText: true
        toolTip: "Choose the language the voice sings, or type its code"
        onPicked: entry => vocalInspector.setVoice({language: entry.id})
        onTyped: text => vocalInspector.setVoice({language: text})
        Layout.fillWidth: true
    }

    FieldLabel { text: "Speaker"; visible: vocalInspector.speakers.length > 1 }
    SearchCombo {
        objectName: "vocal.setVoice:" + vocalInspector.trackId + ":speaker"
        visible: vocalInspector.speakers.length > 1
        model: vocalInspector.speakers
        currentId: vocalInspector.track.speaker ?? ""
        toolTip: "Choose the speaker the voice sings as"
        onPicked: entry => vocalInspector.setVoice({speaker: entry.id})
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: Theme.space1
        Layout.topMargin: Theme.space2
        Layout.fillWidth: true
        BusyIndicator {
            objectName: "vocal.status:" + vocalInspector.trackId
            visible: vocalInspector.track.rendering ?? false
            running: visible
            implicitWidth: Theme.headerButton
            implicitHeight: Theme.headerButton
        }
        Label {
            text: (vocalInspector.track.total ?? 0) === 0 ? "Write notes with lyrics to sing them"
                  : (vocalInspector.track.ready ?? 0) + " of " + vocalInspector.track.total + " phrases ready"
            color: Theme.inkDim
            font.pixelSize: Theme.textLabel
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        ChromeButton {
            objectName: "vocal.render:" + vocalInspector.trackId
            actionId: "vocal.render"
            params: ({track: vocalInspector.trackId, wait: false})
            iconName: "repeat"
            hint: "Render the phrases now and try failed ones again"
            implicitWidth: Theme.headerButton
            implicitHeight: Theme.headerButton
        }
    }

    Repeater {
        model: vocalInspector.failures
        Label {
            required property var modelData
            text: "Edit the phrase at " + Project.ticksText(modelData.start, false) + ": " + modelData.error
            color: Theme.rec
            font.pixelSize: Theme.textLabel
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
