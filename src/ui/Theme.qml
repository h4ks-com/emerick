pragma Singleton
import QtQuick

// Design tokens from docs/design.md. Views read colors and sizes only from here.
QtObject {
    readonly property color graphite: "#1B1C20"
    readonly property color slate: "#25272D"
    readonly property color lift: "#30333A"
    readonly property color rule: "#3B3E46"
    readonly property color ink: "#E6E7EA"
    readonly property color inkDim: "#9599A3"
    readonly property color tape: "#F2B544"
    readonly property color rec: "#EF5350"
    readonly property color mute: "#4A86C8"
    readonly property color glass: Qt.rgba(slate.r, slate.g, slate.b, 0.96)
    readonly property color highlight: Qt.rgba(1, 1, 1, 0.06)
    // Text buttons lighten whatever row they sit on, so they stay visible on a selected row too.
    readonly property color buttonFill: Qt.rgba(1, 1, 1, 0.07)
    readonly property color buttonHover: Qt.rgba(1, 1, 1, 0.13)
    readonly property color buttonDown: Qt.rgba(1, 1, 1, 0.2)
    readonly property color clear: "transparent"

    readonly property var trackColors: ["#3FA59A", "#4A86C8", "#8A6CC9", "#C8607E", "#D59A3C", "#5FA35A", "#B59B76", "#7A8796"]

    readonly property int radiusClip: 6
    readonly property int radiusWindow: 10

    readonly property int textSmall: 11
    readonly property int textLabel: 12
    readonly property int textBody: 13
    readonly property int textTitle: 15
    readonly property int textCounter: 28

    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 24

    readonly property int hairline: 1
    readonly property int buttonHeight: 28
    readonly property int headerHeight: 56
    readonly property int listRowHeight: 36
    readonly property int swatchSize: 24
    readonly property int switchWidth: 36
    readonly property int snapDuration: 120
    readonly property int sidebarWidth: 200
    readonly property int labelWidth: 160
    readonly property int paletteWidth: 560
    readonly property int menuWidth: 240
    readonly property int channelPickerWidth: 76
    readonly property int chordPickerWidth: 104
    readonly property int pickerRows: 10
    readonly property int paletteTop: 72
    readonly property int paletteListHeight: 360
    readonly property int windowWidth: 1280
    readonly property int windowHeight: 800
    readonly property real mutedOpacity: 0.4

    readonly property string monoFamily: Qt.platform.os === "osx" ? "Menlo" : "monospace"
    // Lua syntax colors, muted like the track colors so code reads calmly next to the timeline.
    readonly property var codeColors: ({
        keyword: "#C38FD4",
        stringLiteral: "#9CC07A",
        numberLiteral: "#E0956A",
        comment: "#6B707A",
        call: "#6FC2CF",
        api: "#6FA0E0",
        actionId: "#D88AA0"
    })
    readonly property real dockShare: 0.6
    readonly property int consoleHeight: 240
    readonly property int consoleMinHeight: 96
    readonly property int consoleInputLines: 8
    readonly property int completionWidth: 520
    readonly property int completionRows: 8
    readonly property int splitterGrip: 6
    readonly property int mixerHeight: 320
    readonly property int mixerMinHeight: 200
    readonly property int faderMinHeight: 64
    readonly property int faderGroove: 3
    readonly property int faderCapWidth: 28
    readonly property int faderCapHeight: 14
    // Level meters turn from meterSafe to meterHot between these levels and reach rec at full scale.
    readonly property color meterSafe: "#5FA35A"
    readonly property color meterHot: "#E0C341"
    readonly property real meterSafeDb: -18
    readonly property real meterHotDb: -6
    readonly property int meterBar: 2
    readonly property int meterGap: 1
    readonly property int meterClipLight: 4
    readonly property int progressHeight: 4

    readonly property int transportButton: 36
    readonly property int displayHeight: 44
    readonly property int tooltipDelay: 500
    readonly property int tipWidth: 320
    readonly property int noticeDuration: 10000
    readonly property color displayInset: Qt.rgba(0, 0, 0, 0.35)
    function glow(color) {
        return Qt.rgba(color.r, color.g, color.b, 0.18)
    }

    function markerTint(marker) {
        return marker.color === null ? lift : trackColors[marker.color % trackColors.length]
    }

    readonly property int padWidth: 220
    readonly property int padHeight: 140
    readonly property real padQueuedWidth: 2
    readonly property int partFormLabelWidth: 56
    readonly property real padPlayingOpacity: 0.35
    readonly property int padProgressHeight: 8
    readonly property int eventResultDuration: 3000
    readonly property int rulerHeight: 28
    readonly property int markerLaneHeight: 20
    readonly property real addRowScale: 1.5
    readonly property int markerListRows: 8
    readonly property real markerListShare: 0.25
    readonly property int colorStripe: 4
    readonly property int iconSize: 18
    readonly property int headerButton: 20
    readonly property int badgeSize: 12
    readonly property int clipLabelHeight: 16
    readonly property int clipGrip: 8
    readonly property int fadeHandle: 8
    readonly property int selectionWidth: 2
    readonly property int playheadCap: 10
    readonly property int labelSpacing: 64
    readonly property int beatSpacing: 12
    readonly property int maxTextureWidth: 4096
    readonly property int dragThreshold: 4
    readonly property int dragPixelsPerStep: 4
    readonly property real dragFineFactor: 0.1
    readonly property int dragCoarseSteps: 10
    readonly property int sweepSampleSpacing: 4
    readonly property real gainMinDb: -60
    readonly property real gainMaxDb: 6
    readonly property real gainStepDb: 0.5
    readonly property real clipGainMaxDb: 24
    readonly property real trimMaxDb: 24
    readonly property real panStep: 0.01
    readonly property real maxRecordDelayMs: 1000
    readonly property real panKnobStep: 0.02
    readonly property int panKnob: 20
    readonly property real panKnobSweep: 135
    readonly property real minBpm: 20
    readonly property real maxBpm: 400
    readonly property real numberSettingStep: 0.1
    readonly property int numberSettingDecimals: 2
    readonly property int gainReadoutWidth: 64
    readonly property real followLead: 0.1
    readonly property real followEdge: 0.95
    readonly property int timelineTailBars: 16
    readonly property color clipLabel: Qt.rgba(0, 0, 0, 0.28)
    readonly property color clipInk: Qt.rgba(0, 0, 0, 0.5)
    // A muted clip greys out, as a muted region does in Logic.
    readonly property color mutedClip: "#5A5D66"
    // A take in progress shows in a dimmed record color until it lands as a clip. It stays opaque, so the clips it
    // records over do not show through it.
    readonly property color takePreview: Qt.tint(graphite, Qt.rgba(0.937, 0.325, 0.314, 0.6))
    // A looped clip's repeats draw as lighter copies of its content, with a notch at each repeat boundary.
    readonly property color loopWash: Qt.rgba(1, 1, 1, 0.22)
    readonly property int loopNotch: 4
    readonly property color fadeShade: Qt.rgba(0, 0, 0, 0.3)
    readonly property color fadeLine: Qt.rgba(1, 1, 1, 0.7)
    readonly property color warpOnset: Qt.rgba(1, 1, 1, 0.3)
    readonly property color warpMarker: tape
    readonly property color warpSlow: "#4F8EF7"
    readonly property color warpFast: "#F28C38"
    readonly property real warpTintMax: 0.45
    readonly property int warpGrip: 7
    readonly property real warpMinGapSeconds: 0.005
    readonly property int clipInset: 2
    readonly property color barLine: Qt.rgba(1, 1, 1, 0.07)
    readonly property color beatLine: Qt.rgba(1, 1, 1, 0.03)

    readonly property real paramStep: 0.004
    readonly property int effectKnob: 36
    readonly property int knobRing: 3
    readonly property int effectKnobWidth: 76
    readonly property int effectKnobHeight: 80
    readonly property int eqBands: 7
    readonly property int eqBandParams: 4
    readonly property int eqBandWidth: 84
    readonly property int eqGraphHeight: 220
    readonly property int eqPoint: 12
    readonly property int eqCurveSpacing: 2
    readonly property real eqCurveWidth: 1.5
    readonly property real eqRangeDb: 24
    readonly property real eqMinHz: 20
    readonly property real eqMaxHz: 20000
    readonly property real eqWheelQ: 1.15
    readonly property color eqFill: Qt.rgba(1, 1, 1, 0.08)
    readonly property real reductionRangeDb: 20

    readonly property int pianoRollHeight: 320
    readonly property int pianoRollMinHeight: 200
    readonly property int controlLaneHeight: 64
    readonly property real controlLanesShare: 0.4
    readonly property int controlPointSlack: 6
    readonly property int velocityBar: 4
    readonly property int noteGrip: 6
    readonly property int lyricFieldWidth: 64
    readonly property int minGridSpacing: 6
    readonly property color whiteKey: "#D9DADD"
    readonly property color blackKey: "#202125"
    readonly property real blackKeyLength: 0.6
    readonly property color blackKeyRow: Qt.rgba(0, 0, 0, 0.22)
    readonly property color outsideClip: Qt.rgba(0, 0, 0, 0.35)
    readonly property color bandFill: Qt.rgba(1, 1, 1, 0.08)
    readonly property real pitchLineWidth: 1.5
    readonly property color pitchLine: ink
    readonly property color pitchGuide: Qt.rgba(ink.r, ink.g, ink.b, 0.45)
    readonly property var pitchGuideDash: [3, 3]
    readonly property int phraseBand: 4
    readonly property color phraseGuide: rule
    readonly property color phraseRendering: inkDim
    readonly property color phraseReady: meterSafe
    readonly property int phraseRenderingPulse: 600
    readonly property int lyricsFieldWidth: 320

    readonly property int tunerWidth: 420
    readonly property int tunerHeight: 440
    readonly property int tunerGauge: 300
    readonly property int tunerArc: 6
    readonly property int tunerTick: 10
    readonly property int tunerNeedle: 3
    readonly property int tunerNote: 64
    readonly property real tunerRangeCents: 50
    readonly property real tunerSweep: 120
    readonly property real tunerInTuneCents: 3
    readonly property real tunerCloseCents: 10
    readonly property real referenceMinHz: 430
    readonly property real referenceMaxHz: 450
    readonly property int spectrogramWidth: 960
    readonly property int spectrogramHeight: 600
    readonly property int spectrumHeight: 140
    readonly property int axisWidth: 44
    readonly property int axisHeight: 20
    readonly property color spectrumLine: "#E6E7EA"
    readonly property color spectrumPeak: "#F2B544"
    readonly property color spectrumBand: "#141519"
    readonly property color axisShade: Qt.rgba(0, 0, 0, 0.55)
    // Notes run from blue at the softest velocity through green and amber to red at the loudest, as in Logic.
    function velocityColor(velocity) {
        return Qt.hsla(0.62 * (1 - Math.max(0, velocity - 1) / 126), 0.55, 0.55, 1)
    }
    // A selected note keeps its velocity hue but turns pale, because an amber outline vanishes on the loud notes.
    function selectedNote(velocity) {
        return Qt.hsla(0.62 * (1 - Math.max(0, velocity - 1) / 126), 0.55, 0.82, 1)
    }

    // We round a notes texture's width up to a power of two, so a zoom repaints a clip only when its width doubles or
    // halves, and the texture scales to the clip in between.
    function notesTexture(width, height) {
        return Qt.size(Math.min(Math.pow(2, Math.ceil(Math.log2(Math.max(1, width)))), maxTextureWidth),
                       Math.max(1, Math.ceil(height)))
    }

    // Track icons are Phosphor names and fade icons are our own; an icon we do not bundle shows as a note.
    readonly property var icons: ["arrows-merge", "automation", "books", "broom", "caret-left", "caret-right", "chart-bar", "circle", "copy", "dots-three", "equalizer", "fade-equalPower", "fade-exponential", "fade-linear", "fade-logarithmic", "fade-sCurve", "file", "gauge", "gear-six", "guitar", "list", "magnet", "magnifying-glass", "metronome", "music-note", "music-notes", "pause", "pencil-simple", "piano-keys", "play", "plus", "power", "repeat", "sidebar-simple", "skip-back", "sliders", "speaker-slash", "squares-four", "stop", "text-aa", "warning-octagon", "wave-sine", "waveform", "x"]
    function iconSource(name) {
        return "icons/" + (icons.indexOf(name) >= 0 ? name : "music-note") + ".svg"
    }

    // A right click, or a Control click on macOS, where Qt reports the Control key as Meta.
    function clipHeading(trackName, clipTitle) {
        return [...new Set([trackName, clipTitle])].filter(Boolean).join("   ")
    }

    function isContextClick(mouse) {
        return mouse.button === Qt.RightButton
            || (Qt.platform.os === "osx" && mouse.button === Qt.LeftButton && (mouse.modifiers & Qt.MetaModifier))
    }

    function escaped(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
    }

    // Styled text that bolds the matched [begin, end) ranges of text, as the fuzzy matcher reports them.
    function highlighted(text, ranges) {
        let html = ""
        let last = 0
        for (const range of ranges) {
            html += escaped(text.slice(last, range[0])) + "<b>" + escaped(text.slice(range[0], range[1])) + "</b>"
            last = range[1]
        }
        return html + escaped(text.slice(last))
    }

    // Registry shortcuts use Qt's portable "Ctrl+" spelling, which macOS maps to Command and writes as ⇧⌘S.
    function shortcutText(sequence) {
        if (Qt.platform.os !== "osx") {
            return sequence
        }
        const keys = sequence.split("+")
        const key = keys.pop() || "+"
        return (keys.includes("Meta") ? "⌃" : "") + (keys.includes("Alt") ? "⌥" : "") + (keys.includes("Shift") ? "⇧" : "")
            + (keys.includes("Ctrl") ? "⌘" : "") + (macKeys[key] ?? key)
    }
    readonly property var macKeys: ({Left: "←", Right: "→", Up: "↑", Down: "↓", Return: "↩", Enter: "⌅", Backspace: "⌫",
                                     Del: "⌦", Delete: "⌦", Esc: "⎋", Escape: "⎋", Tab: "⇥", Home: "↖", End: "↘",
                                     PgUp: "⇞", PgDown: "⇟"})
}
