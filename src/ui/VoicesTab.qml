import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Emerick.App

Column {
    id: tab
    objectName: "voice.list"
    readonly property var voices: Voices.state
    readonly property var catalog: voices.catalog
    readonly property bool indexOn: catalog.enabled
    // Every Voices change rebuilds the rows, so we keep what a row shows here, keyed by voice id.
    property var shownTerms: ({})
    property string confirmingRemove
    spacing: Theme.space2
    onIndexOnChanged: if (indexOn) Registry.runAction("voice.catalog", {wait: false})
    Component.onCompleted: if (indexOn) Registry.runAction("voice.catalog", {wait: false})

    function downloading(id) {
        return voices.downloads.some(download => download.id === id && download.state !== "failed")
    }

    RowLayout {
        width: parent.width
        spacing: Theme.space2
        Label {
            Layout.fillWidth: true
            text: tab.voices.voices.length > 0 ? "Installed voices" : "No voices yet, import a .zip or folder to add one"
            color: Theme.inkDim
            font.pixelSize: Theme.textLabel
            elide: Text.ElideRight
        }
        ChromeButton {
            objectName: "voice.import"
            text: "Import zip"
        }
        ChromeButton {
            objectName: "voice.importFolder"
            text: "Import folder"
        }
    }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, Theme.paletteListHeight / 2)
        clip: true
        spacing: Theme.space1
        model: tab.voices.voices
        delegate: Rectangle {
            id: voice
            required property var modelData
            readonly property bool confirming: tab.confirmingRemove === modelData.id
            readonly property string terms: tab.shownTerms[modelData.id] ?? ""
            readonly property var vocoder: modelData.vocoder ?? null
            objectName: "voice.row:" + modelData.id
            width: ListView.view.width
            implicitHeight: voiceContent.implicitHeight + 2 * Theme.space2
            radius: Theme.radiusClip
            color: Theme.clear
            ColumnLayout {
                id: voiceContent
                anchors.fill: parent
                anchors.margins: Theme.space2
                spacing: Theme.space1
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Label {
                        Layout.fillWidth: true
                        text: voice.modelData.name
                        color: Theme.ink
                        font.pixelSize: Theme.textBody
                        elide: Text.ElideRight
                    }
                    Label {
                        text: (voice.modelData.kind === "diffsinger" ? "DiffSinger" : "UTAU")
                              + (voice.modelData.author ? " · " + voice.modelData.author : "")
                        color: Theme.inkDim
                        font.pixelSize: Theme.textSmall
                    }
                    ChromeButton {
                        objectName: "voice.terms:" + voice.modelData.id
                        actionId: "voice.terms"
                        text: voice.terms ? "Hide terms" : "Read terms"
                        visible: voice.modelData.terms !== ""
                        run: () => {
                            const shown = Object.assign({}, tab.shownTerms)
                            if (voice.terms)
                                delete shown[voice.modelData.id]
                            else
                                shown[voice.modelData.id] = Registry.runAction("voice.terms", {voice: voice.modelData.id}).terms
                            tab.shownTerms = shown
                        }
                    }
                    ChromeButton {
                        objectName: "voice.remove:" + voice.modelData.id
                        actionId: "voice.remove"
                        text: voice.confirming ? "Confirm remove" : "Remove"
                        active: voice.confirming
                        activeColor: Theme.rec
                        run: () => {
                            if (!voice.confirming) {
                                tab.confirmingRemove = voice.modelData.id
                                return
                            }
                            tab.confirmingRemove = ""
                            Registry.runAction("voice.remove", {voice: voice.modelData.id, confirm: true})
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: voice.terms !== ""
                    text: voice.terms
                    color: Theme.inkDim
                    font.pixelSize: Theme.textLabel
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    visible: voice.vocoder !== null && !voice.vocoder.installed
                    Label {
                        Layout.fillWidth: true
                        text: voice.vocoder === null ? ""
                              : "Install the vocoder " + voice.vocoder.name + " to sing with this voice. "
                                + (voice.vocoder.installable ? voice.vocoder.terms
                                                             : "Download it by hand into the voice folder's .dependencies folder.")
                        color: Theme.inkDim
                        font.pixelSize: Theme.textLabel
                        wrapMode: Text.Wrap
                    }
                    ChromeButton {
                        objectName: "voice.installVocoder:" + voice.modelData.id
                        actionId: "voice.installVocoder"
                        params: ({voice: voice.modelData.id})
                        text: "Install vocoder"
                        visible: voice.vocoder !== null && voice.vocoder.installable
                                 && !tab.downloading(voice.vocoder.name)
                    }
                }
            }
        }
    }
    Repeater {
        model: tab.voices.downloads
        delegate: Rectangle {
            id: download
            required property var modelData
            readonly property bool failed: modelData.state === "failed"
            objectName: "voice.download:" + modelData.id
            width: tab.width
            implicitHeight: downloadContent.implicitHeight + 2 * Theme.space2
            radius: Theme.radiusClip
            color: Theme.clear
            ColumnLayout {
                id: downloadContent
                anchors.fill: parent
                anchors.margins: Theme.space2
                spacing: Theme.space1
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Label {
                        Layout.fillWidth: true
                        text: download.modelData.name
                        color: Theme.ink
                        font.pixelSize: Theme.textBody
                        elide: Text.ElideRight
                    }
                    ChromeButton {
                        objectName: "voice.cancel:" + download.modelData.id
                        actionId: "voice.cancel"
                        params: ({download: download.modelData.id})
                        text: download.failed ? "Dismiss" : "Cancel install"
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: Theme.progressHeight
                    visible: !download.failed
                    radius: height / 2
                    color: Theme.rule
                    Rectangle {
                        width: download.modelData.state === "extracting" || !(download.modelData.total > 0)
                               ? parent.width
                               : parent.width * Math.min(1, download.modelData.received / download.modelData.total)
                        height: parent.height
                        radius: parent.radius
                        color: Theme.tape
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: download.failed ? download.modelData.error
                          : download.modelData.state === "extracting" ? "Extracting" : ""
                    visible: text !== ""
                    color: download.failed ? Theme.rec : Theme.inkDim
                    font.pixelSize: Theme.textSmall
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    RowLayout {
        width: parent.width
        spacing: Theme.space2
        Label {
            Layout.fillWidth: true
            text: !tab.indexOn ? "Turn on OpenUtau's voicebank index to browse its singers"
                  : tab.catalog.state === "loading" ? "Loading OpenUtau's voicebank index"
                  : tab.catalog.state === "failed" ? tab.catalog.error
                  : "OpenUtau singers"
            color: tab.catalog.state === "failed" ? Theme.rec : Theme.inkDim
            font.pixelSize: Theme.textLabel
            wrapMode: Text.Wrap
        }
        ChromeButton {
            objectName: "settings.show.voices"
            text: "Open voice settings"
            visible: !tab.indexOn
        }
    }
    ListView {
        width: parent.width
        height: Math.min(contentHeight, Theme.paletteListHeight)
        visible: tab.indexOn
        clip: true
        spacing: Theme.space1
        model: tab.catalog.singers
        delegate: Rectangle {
            id: singer
            required property var modelData
            objectName: "voice.singer:" + modelData.id
            width: ListView.view.width
            implicitHeight: singerContent.implicitHeight + 2 * Theme.space2
            radius: Theme.radiusClip
            color: Theme.clear
            RowLayout {
                id: singerContent
                anchors.fill: parent
                anchors.margins: Theme.space2
                spacing: Theme.space2
                Label {
                    Layout.fillWidth: true
                    text: singer.modelData.name
                    color: Theme.ink
                    font.pixelSize: Theme.textBody
                    elide: Text.ElideRight
                }
                Label {
                    text: singer.modelData.kinds.concat(singer.modelData.languages).join(" · ")
                    color: Theme.inkDim
                    font.pixelSize: Theme.textSmall
                }
                ChromeButton {
                    objectName: "voice.install:" + singer.modelData.id
                    actionId: "voice.install"
                    params: ({singer: singer.modelData.id})
                    text: "Install"
                    visible: singer.modelData.installable && !tab.downloading(singer.modelData.id)
                }
                ChromeButton {
                    objectName: "voice.openPage:" + singer.modelData.id
                    actionId: "voice.openPage"
                    params: ({singer: singer.modelData.id})
                    text: "Open page"
                    visible: !singer.modelData.installable
                }
            }
        }
    }
}
