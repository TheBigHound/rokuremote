import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 980
    height: 760
    minimumWidth: 380
    minimumHeight: 520
    visible: true
    title: qsTr("Roku Remote")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    readonly property color panelColor: "#17171a"
    readonly property color buttonColor: "#26262b"
    readonly property color buttonHover: "#33333a"
    readonly property color textColor: "#f2f5f7"
    readonly property color mutedColor: "#9a9aa3"
    readonly property color goodColor: "#a6e38a"
    readonly property color badColor: "#ff8787"
    readonly property bool wide: width >= 760

    // An LG TV has a few keys a Roku lacks, and the other way round.
    readonly property bool lg: backend.status.kind === "webos"
    readonly property string pairing: backend.status.pairing ?? ""

    property bool helpVisible: false
    property string flashKey: ""

    // Sends one remote key and lights its button, whether it came from the
    // mouse or the keyboard.
    function send(key) {
        backend.key(key)
        flashKey = key
        flashTimer.restart()
        if (key === "FindRemote")
            toast(qsTr("Beeping your remote…"), true)
    }

    function toast(message, good) {
        toastText.text = message
        toastBox.good = good
        toastBox.shown = true
        toastTimer.restart()
    }

    Timer { id: flashTimer; interval: 130; onTriggered: win.flashKey = "" }
    Timer { id: toastTimer; interval: 4500; onTriggered: toastBox.shown = false }

    Connections {
        target: backend
        function onFailed(message) { win.toast(message, false) }
        function onDone(message) { win.toast(message, true) }
    }

    // A Roku can be handed a video file to play; an LG TV cannot.
    readonly property bool canPlayFiles: backend.currentIp !== "" && !lg

    FileDialog {
        id: filePicker
        title: qsTr("Play a video on the TV")
        nameFilters: [qsTr("Videos (*.mp4 *.m4v *.mkv *.mov *.webm *.ts)"), qsTr("All files (*)")]
        onAccepted: win.playFile(selectedFile)
    }
    Connections {
        target: mirror
        function onFailed(message) { win.toast(message, false) }
        function onDone(message) { win.toast(message, true) }
    }

    // The Roku plays one thing at a time, so a file takes the mirror's place.
    function playFile(file) {
        mirror.stop()
        backend.playFile(file)
    }

    // Keyboard key -> remote key, by its Roku name. Arrows and volume repeat while held.
    readonly property var keymap: ({
        [Qt.Key_Up]: "Up", [Qt.Key_Down]: "Down", [Qt.Key_Left]: "Left", [Qt.Key_Right]: "Right",
        [Qt.Key_Return]: "Select", [Qt.Key_Enter]: "Select",
        [Qt.Key_Backspace]: "Back", [Qt.Key_Escape]: "Back",
        [Qt.Key_H]: "Home", [Qt.Key_Space]: "PlayPause",
        [Qt.Key_Comma]: "Rev", [Qt.Key_Period]: "Fwd", [Qt.Key_I]: "InstantReplay",
        [Qt.Key_Minus]: "VolumeDown", [Qt.Key_Plus]: "VolumeUp", [Qt.Key_Equal]: "VolumeUp",
        [Qt.Key_M]: "VolumeMute", [Qt.Key_Asterisk]: "Info", [Qt.Key_Slash]: "Search"
    })
    readonly property var repeating: ["Up", "Down", "Left", "Right", "VolumeDown", "VolumeUp"]

    readonly property var topRow: [
        { key: "Back", tip: qsTr("Back"), glyph: "M9 14 4 9l5-5M4 9h11a5 5 0 0 1 0 10h-3" },
        { key: "Home", tip: qsTr("Home"), glyph: "M3 10.5 12 3l9 7.5M5 9v11h14V9" },
        { key: "FindRemote", tip: qsTr("Find my remote"), tint: "#ffce54",
          glyph: "M12 3a6 6 0 0 1 6 6c0 2-1 3.5-1 6H7c0-2.5-1-4-1-6a6 6 0 0 1 6-6ZM9 21h6M3.5 6.5 2 5M20.5 6.5 22 5" },
        { key: "Power", tip: qsTr("Power"), tint: "#ff8787", glyph: "M12 3v8M6.3 6.8a8 8 0 1 0 11.4 0" }
    ]
    readonly property var volumeRow: [
        { key: "VolumeDown", repeat: true, tip: qsTr("Volume down"), glyph: "M4 9v6h4l5 4V5L8 9zM17 12h4" },
        { key: "VolumeMute", tip: qsTr("Mute"), glyph: "M4 9v6h4l5 4V5L8 9zM17 9l4 6M21 9l-4 6" },
        { key: "VolumeUp", repeat: true, tip: qsTr("Volume up"), glyph: "M4 9v6h4l5 4V5L8 9zM17 12h4M19 10v4" }
    ]
    readonly property var rokuRows: [
        [
            { key: "InstantReplay", tip: qsTr("Instant replay"), glyph: "M3 12a9 9 0 1 0 3-6.7M3 4v5h5" },
            { key: "Search", tip: qsTr("Search"), glyph: "M4 11a7 7 0 1 0 14 0a7 7 0 1 0-14 0M20 20l-4-4" },
            { key: "Info", tip: qsTr("Options"), glyph: "M12 4v16M5 8l14 8M19 8 5 16" }
        ],
        [
            { key: "Rev", tip: qsTr("Rewind"), glyph: "M11 18 4 12l7-6zM20 18l-7-6 7-6z" },
            { key: "PlayPause", tip: qsTr("Play / Pause"), glyph: "M5 5v14l8-7zM16 5v14M20 5v14" },
            { key: "Fwd", tip: qsTr("Fast forward"), glyph: "m13 18 7-6-7-6zM4 18l7-6-7-6z" }
        ],
        volumeRow
    ]
    readonly property var lgRows: [
        [
            { key: "Menu", tip: qsTr("Settings"), glyph: "M4 7h10M18 7h2M4 17h2M10 17h10M14 7a2 2 0 1 0 4 0a2 2 0 1 0-4 0M6 17a2 2 0 1 0 4 0a2 2 0 1 0-4 0" },
            { key: "Info", tip: qsTr("Info"), glyph: "M3 12a9 9 0 1 0 18 0a9 9 0 1 0-18 0M12 11v6M12 7v.5" },
            { key: "Exit", tip: qsTr("Exit"), glyph: "M6 6l12 12M18 6 6 18" }
        ],
        [
            { key: "Rev", tip: qsTr("Rewind"), glyph: "M11 18 4 12l7-6zM20 18l-7-6 7-6z" },
            { key: "Play", tip: qsTr("Play"), glyph: "M7 5v14l11-7z" },
            { key: "Pause", tip: qsTr("Pause"), glyph: "M8 5v14M16 5v14" },
            { key: "Fwd", tip: qsTr("Fast forward"), glyph: "m13 18 7-6-7-6zM4 18l7-6-7-6z" }
        ],
        volumeRow
    ]
    readonly property var lowerRows: lg ? lgRows : rokuRows
    readonly property var arrows: [
        { key: "Up", x: 77, y: 0, glyph: "m6 15 6-6 6 6" },
        { key: "Left", x: 0, y: 77, glyph: "m15 6-6 6 6 6" },
        { key: "Right", x: 154, y: 77, glyph: "m9 6 6 6-6 6" },
        { key: "Down", x: 77, y: 154, glyph: "m6 9 6 6 6-6" }
    ]
    readonly property var shortcuts: [
        ["←  ↑  →  ↓", qsTr("Move")],
        ["Enter", qsTr("OK")],
        ["Backspace / Esc", qsTr("Back")],
        ["H", qsTr("Home")],
        ["Space", qsTr("Play / Pause")],
        [",   .", qsTr("Rewind / Fast forward")],
        ["I", qsTr("Instant replay")],
        ["-   +   M", qsTr("Volume down / up / mute")],
        ["*", qsTr("Options")],
        ["/", qsTr("Search")],
        ["T", qsTr("Type text to send")],
        ["F", qsTr("Find my remote")],
        ["R", qsTr("Look for TVs again")],
        ["S", qsTr("Mirror this screen, or stop")],
        ["O", qsTr("Play a video file on the Roku")],
        ["?", qsTr("Show or hide this list")],
        ["Q", qsTr("Quit")]
    ]

    // One button of the remote: lights up while pressed, and repeats while
    // held when the key is one you'd hold on a real remote.
    component KeyButton: Rectangle {
        id: button

        property string key
        property string glyph
        property string tip
        property bool repeat: false
        property color tint: "#f2f5f7"
        property color base: "#26262b"
        property color hover: "#33333a"
        property color lit: "#ffd60a"
        property color litText: "black"
        property bool flashing: false
        property real glyphSize: 22
        property real glyphStroke: 2
        readonly property bool down: area.pressed || flashing
        signal activated()

        implicitWidth: 52
        implicitHeight: 52
        color: down ? lit : area.containsMouse ? hover : base
        scale: down ? 0.95 : 1
        Behavior on scale { NumberAnimation { duration: 60 } }

        Glyph {
            anchors.centerIn: parent
            path: button.glyph
            size: button.glyphSize
            stroke: button.glyphStroke
            color: button.down ? button.litText : button.tint
        }

        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onPressed: {
                button.activated()
                if (button.repeat) {
                    held.interval = 450
                    held.start()
                }
            }
            onReleased: held.stop()
            onCanceled: held.stop()
        }

        Timer {
            id: held
            repeat: true
            onTriggered: {
                interval = 140
                button.activated()
            }
        }

        ToolTip.text: tip
        ToolTip.delay: 700
        ToolTip.visible: tip !== "" && area.containsMouse && !area.pressed
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        id: root
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        DropArea {
            anchors.fill: parent
            enabled: win.canPlayFiles
            onDropped: (drop) => {
                if (drop.hasUrls && drop.urls.length > 0)
                    win.playFile(drop.urls[0])
            }
        }

        // The remote's keys are plain keys, so they are handled here rather
        // than as application shortcuts: while the text box has focus, typing
        // goes into the box instead of to the TV.
        Keys.onPressed: (event) => {
            if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
                return
            event.accepted = true
            if (event.text === "?") {
                if (!event.isAutoRepeat)
                    win.helpVisible = !win.helpVisible
                return
            }
            if (win.helpVisible) {
                if (!event.isAutoRepeat)
                    win.helpVisible = false
                return
            }
            const key = win.keymap[event.key]
            if (key !== undefined) {
                if (!event.isAutoRepeat || win.repeating.indexOf(key) >= 0)
                    win.send(key)
                return
            }
            if (event.isAutoRepeat)
                return
            if (event.key === Qt.Key_Q)
                Qt.quit()
            else if (event.key === Qt.Key_R)
                backend.rescan()
            else if (event.key === Qt.Key_T)
                typeBox.forceActiveFocus()
            else if (event.key === Qt.Key_S && mirror.available && win.canPlayFiles)
                mirror.toggle(backend.currentIp)
            else if (event.key === Qt.Key_O && win.canPlayFiles)
                filePicker.open()
            else if (event.key === Qt.Key_F && backend.status.supportsFindRemote === true)
                win.send("FindRemote")
            else
                event.accepted = false
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            // ---- device picker
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Label {
                    text: qsTr("Roku Remote")
                    color: win.textColor
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    visible: win.wide
                }
                Item { Layout.fillWidth: true; visible: win.wide }

                ComboBox {
                    id: devicePicker
                    Layout.fillWidth: !win.wide
                    Layout.preferredWidth: 340
                    focusPolicy: Qt.NoFocus
                    model: backend.devices
                    textRole: "label"
                    displayText: count > 0 ? currentText : qsTr("No TV")
                    Material.roundedScale: theme.radius

                    // Picking an entry replaces the binding on currentIndex,
                    // so it is set by hand whenever the backend's choice moves.
                    function sync() { currentIndex = backend.currentIndex }
                    onModelChanged: sync()
                    Component.onCompleted: sync()
                    onActivated: (index) => {
                        backend.select(backend.devices[index].ip)
                        root.forceActiveFocus()
                    }
                    Connections {
                        target: backend
                        function onCurrentIndexChanged() { devicePicker.sync() }
                    }
                }

                Button {
                    text: backend.scanning ? qsTr("Looking…") : qsTr("Rescan")
                    enabled: !backend.scanning
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.rescan()
                }

                Button {
                    text: "?"
                    focusPolicy: Qt.NoFocus
                    implicitWidth: implicitHeight
                    Material.roundedScale: theme.radius
                    onClicked: win.helpVisible = !win.helpVisible
                }
            }

            // ---- what this machine can put on the TV
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                visible: win.canPlayFiles

                Label {
                    text: qsTr("From this computer")
                    color: win.mutedColor
                    font.pixelSize: 13
                    visible: win.wide
                }
                Item { Layout.fillWidth: true }

                // The file is served from here and played by the Roku itself,
                // sound included. Dropping a file on the window does the same.
                Button {
                    text: qsTr("Play file…")
                    visible: win.canPlayFiles
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: filePicker.open()
                }

                // Shows this machine's screen on the Roku, sound included,
                // a few seconds behind.
                Button {
                    text: mirror.active ? qsTr("Stop mirroring") : qsTr("Mirror screen")
                    visible: mirror.available && win.canPlayFiles
                    enabled: !mirror.busy
                    highlighted: mirror.active
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: mirror.toggle(backend.currentIp)
                }
            }

            // ---- status line
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: backend.currentIp === "" ? win.mutedColor
                         : backend.status.on === true ? win.goodColor : win.badColor
                }
                Label {
                    Layout.fillWidth: true
                    color: win.mutedColor
                    font.pixelSize: 13
                    elide: Text.ElideRight
                    text: {
                        if (backend.currentIp === "")
                            return backend.scanning
                                ? qsTr("Looking for Rokus and LG TVs…")
                                : qsTr("Nothing found. Make sure your Roku or LG TV is on and on the same Wi-Fi, then rescan.")
                        const status = backend.status
                        if (win.pairing !== "")
                            return qsTr("%1 · Not paired yet").arg(status.model)
                        if (status.responding !== true)
                            return win.lg ? qsTr("%1 is off or not responding. Power switches it on.").arg(status.name)
                                          : qsTr("%1 is not responding.").arg(status.name)
                        const parts = [status.model, status.on ? qsTr("On") : qsTr("Standby")]
                        if (backend.activeAppName !== "")
                            parts.push(qsTr("Now on: %1").arg(backend.activeAppName))
                        return parts.join(" · ")
                    }
                }
            }

            // ---- shown while the Roku refuses control from the network
            Rectangle {
                Layout.fillWidth: true
                visible: backend.locked
                implicitHeight: lockText.implicitHeight + 24
                color: "#2d2510"
                border.color: "#5b4a1c"
                radius: theme.radius

                Label {
                    id: lockText
                    anchors.fill: parent
                    anchors.margins: 12
                    wrapMode: Text.WordWrap
                    color: "#f3dc9a"
                    textFormat: Text.StyledText
                    text: qsTr("<b>This Roku is blocking remote control.</b> With the Roku's own remote, on the TV open Settings > System > Advanced system settings > Control by mobile apps > Network access and choose Default. This window unlocks by itself a few seconds later.")
                }
            }

            // ---- shown until an LG TV has agreed to be controlled from here
            Rectangle {
                Layout.fillWidth: true
                visible: win.pairing !== ""
                implicitHeight: pairRow.implicitHeight + 24
                color: "#2d2510"
                border.color: "#5b4a1c"
                radius: theme.radius

                RowLayout {
                    id: pairRow
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: "#f3dc9a"
                        textFormat: Text.StyledText
                        text: win.pairing === "waiting"
                            ? qsTr("<b>Look at the TV.</b> It is asking whether to allow this computer; choose Yes with the TV's own remote.")
                            : win.pairing === "refused"
                            ? qsTr("<b>The TV did not allow it.</b> The request was declined or ran out of time.")
                            : qsTr("<b>This LG TV needs to be paired once.</b> With the TV on, press Pair, then accept the request that appears on its screen.")
                    }
                    Button {
                        visible: win.pairing !== "waiting"
                        text: win.pairing === "refused" ? qsTr("Ask again") : qsTr("Pair")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.pair()
                    }
                }
            }

            Flickable {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: content.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { }

                GridLayout {
                    id: content
                    width: scroller.width
                    columns: win.wide ? 2 : 1
                    columnSpacing: 20
                    rowSpacing: 20

                    // ---- the remote
                    Rectangle {
                        id: remote
                        Layout.preferredWidth: 340
                        Layout.maximumWidth: 340
                        Layout.fillWidth: !win.wide
                        Layout.alignment: Qt.AlignTop | Qt.AlignHCenter
                        implicitHeight: remoteColumn.implicitHeight + 48
                        color: win.panelColor
                        radius: theme.radius

                        ColumnLayout {
                            id: remoteColumn
                            anchors.fill: parent
                            anchors.margins: 24
                            spacing: 16

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Repeater {
                                    model: win.topRow
                                    KeyButton {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        visible: modelData.key !== "FindRemote" || backend.status.supportsFindRemote === true
                                        key: modelData.key
                                        glyph: modelData.glyph
                                        tip: modelData.tip
                                        tint: modelData.tint ?? win.textColor
                                        base: win.buttonColor
                                        hover: win.buttonHover
                                        lit: theme.accent
                                        litText: theme.accentForeground
                                        radius: theme.radius
                                        flashing: win.flashKey === key
                                        onActivated: win.send(key)
                                    }
                                }
                            }

                            // The pad is a true circle whatever the window rounding is.
                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                width: 230
                                height: 230
                                radius: 115
                                color: theme.accent

                                Repeater {
                                    model: win.arrows
                                    KeyButton {
                                        required property var modelData
                                        x: modelData.x
                                        y: modelData.y
                                        width: 76
                                        height: 76
                                        radius: 38
                                        key: modelData.key
                                        glyph: modelData.glyph
                                        glyphSize: 30
                                        glyphStroke: 2.6
                                        repeat: true
                                        tint: theme.accentForeground
                                        base: "transparent"
                                        hover: Qt.rgba(0.5, 0.5, 0.5, 0.25)
                                        lit: Qt.rgba(0.5, 0.5, 0.5, 0.5)
                                        litText: theme.accentForeground
                                        flashing: win.flashKey === key
                                        onActivated: win.send(key)
                                    }
                                }

                                Rectangle {
                                    id: okButton
                                    readonly property bool down: okArea.pressed || win.flashKey === "Select"
                                    anchors.centerIn: parent
                                    width: 100
                                    height: 100
                                    radius: 50
                                    color: theme.accentForeground
                                    opacity: down ? 0.7 : okArea.containsMouse ? 0.95 : 0.85
                                    scale: down ? 0.95 : 1

                                    Label {
                                        anchors.centerIn: parent
                                        text: qsTr("OK")
                                        color: theme.accent
                                        font.pixelSize: 18
                                        font.weight: Font.Bold
                                        font.letterSpacing: 1
                                    }
                                    MouseArea {
                                        id: okArea
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onPressed: win.send("Select")
                                    }
                                }
                            }

                            Repeater {
                                model: win.lowerRows
                                RowLayout {
                                    id: lowerRow
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: 12
                                    Repeater {
                                        model: lowerRow.modelData
                                        KeyButton {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            key: modelData.key
                                            glyph: modelData.glyph
                                            tip: modelData.tip
                                            repeat: modelData.repeat === true
                                            tint: win.textColor
                                            base: win.buttonColor
                                            hover: win.buttonHover
                                            lit: theme.accent
                                            litText: theme.accentForeground
                                            radius: theme.radius
                                            flashing: win.flashKey === key
                                            onActivated: win.send(key)
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                TextField {
                                    id: typeBox
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("Type text to send…")
                                    enabled: !backend.typing
                                    Material.roundedScale: theme.radius
                                    onAccepted: sendButton.clicked()
                                    Keys.onEscapePressed: root.forceActiveFocus()
                                    // With nothing left to delete here, Backspace
                                    // deletes on the TV instead.
                                    Keys.onPressed: (event) => {
                                        if (event.key === Qt.Key_Backspace && text === "") {
                                            backend.key("Backspace")
                                            event.accepted = true
                                        }
                                    }
                                }
                                Button {
                                    id: sendButton
                                    text: backend.typing ? qsTr("Sending…") : qsTr("Send")
                                    enabled: !backend.typing && typeBox.text !== ""
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: theme.radius
                                    onClicked: {
                                        backend.typeText(typeBox.text)
                                        typeBox.text = ""
                                    }
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                color: win.mutedColor
                                font.pixelSize: 12
                                text: qsTr("Press ? for keyboard shortcuts")
                            }
                        }
                    }

                    // ---- channels
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        implicitHeight: channelColumn.implicitHeight + 32
                        color: win.panelColor
                        radius: theme.radius

                        ColumnLayout {
                            id: channelColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 16
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: win.lg ? qsTr("Apps") : qsTr("Channels")
                                    color: win.textColor
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    visible: backend.apps.length > 0
                                    text: qsTr("%n installed", "", backend.apps.length)
                                    color: win.mutedColor
                                    font.pixelSize: 13
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                Layout.topMargin: 16
                                Layout.bottomMargin: 16
                                visible: backend.apps.length === 0
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                color: win.mutedColor
                                text: backend.currentIp === "" ? qsTr("No TV selected")
                                    : backend.locked ? qsTr("Locked by the Roku (see the note above)")
                                    : win.pairing !== "" ? qsTr("Pair with the TV to see its apps")
                                    : backend.appsMessage !== "" ? backend.appsMessage
                                    : win.lg && backend.status.on !== true ? qsTr("The TV is off")
                                    : win.lg ? qsTr("Loading apps…")
                                    : qsTr("Loading channels…")
                            }

                            Grid {
                                id: tiles
                                Layout.fillWidth: true
                                visible: backend.apps.length > 0
                                readonly property int gap: 12
                                readonly property real tileWidth: (width - (columns - 1) * gap) / columns
                                columns: Math.max(2, Math.floor((width + gap) / 142))
                                spacing: gap

                                Repeater {
                                    model: backend.apps
                                    Rectangle {
                                        id: tile
                                        required property var modelData
                                        readonly property bool active: modelData.id === backend.activeAppId
                                        width: tiles.tileWidth
                                        height: art.height + 32
                                        color: win.color
                                        radius: theme.radius
                                        border.width: active ? 2 : 1
                                        border.color: active ? win.goodColor
                                                    : tileArea.containsMouse ? theme.accent : "#2a2a30"
                                        scale: tileArea.pressed ? 0.97 : 1

                                        Rectangle {
                                            anchors.fill: art
                                            visible: win.lg
                                            color: tile.modelData.color || "#2a2a30"
                                        }
                                        Image {
                                            id: art
                                            x: tile.border.width
                                            y: tile.border.width
                                            width: tile.width - 2 * tile.border.width
                                            height: Math.round(width * 218 / 290)
                                            source: tile.modelData.icon
                                            asynchronous: true
                                            // Roku art fills the tile; an LG icon is a
                                            // square logo on the app's own color.
                                            fillMode: win.lg ? Image.PreserveAspectFit : Image.PreserveAspectCrop
                                        }
                                        Label {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            anchors.margins: 9
                                            text: tile.modelData.name
                                            color: win.textColor
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                        }
                                        MouseArea {
                                            id: tileArea
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: backend.launch(tile.modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ---- something went wrong, or a short confirmation
        Rectangle {
            id: toastBox
            property bool shown: false
            property bool good: false
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: shown ? 20 : -height
            width: Math.min(parent.width - 32, toastText.implicitWidth + 32)
            height: toastText.height + 20
            radius: theme.radius
            color: good ? win.goodColor : win.badColor
            opacity: shown ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 160 } }
            Behavior on anchors.bottomMargin { NumberAnimation { duration: 160 } }

            Label {
                id: toastText
                anchors.centerIn: parent
                width: Math.min(implicitWidth, root.width - 64)
                wrapMode: Text.WordWrap
                color: "black"
                font.pixelSize: 14
            }
        }

        // ---- every shortcut, on ?
        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: Qt.rgba(0, 0, 0, 0.72)

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                onClicked: win.helpVisible = false
                onWheel: (wheel) => wheel.accepted = true
            }

            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 420)
                height: Math.min(parent.height - 32, helpGrid.implicitHeight + 48)
                color: win.panelColor
                radius: theme.radius
                clip: true

                GridLayout {
                    id: helpGrid
                    anchors.fill: parent
                    anchors.margins: 24
                    columns: 2
                    columnSpacing: 24
                    rowSpacing: 8

                    Repeater {
                        model: win.shortcuts.length * 2
                        Label {
                            required property int index
                            readonly property bool isKey: index % 2 === 0
                            Layout.fillWidth: !isKey
                            text: win.shortcuts[Math.floor(index / 2)][index % 2]
                            color: isKey ? theme.accent : win.textColor
                            font.pixelSize: 14
                            font.family: isKey ? "monospace" : win.font.family
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }
}
