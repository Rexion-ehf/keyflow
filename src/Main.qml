import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 980
    minimumHeight: 640
    visible: true
    title: "Keyflow"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool chromeOpen: help.opened || topBar.popupOpen || playPage.popupOpen || humDialog.opened

    // PC piano keys are an application event filter, so they also see key-up.
    // They stay off unless this is on and no popup is eating the keyboard.
    Binding {
        target: backend
        property: "captureComputerKeys"
        value: backend.computerKeys && !win.chromeOpen
    }

    // Window context, so a popup can take the keys. W, T, and O are piano keys
    // while PC keys are on, and those shortcuts step aside.
    Shortcut {
        sequence: "?"
        context: Qt.WindowShortcut
        onActivated: help.opened ? help.close() : help.open()
    }
    Shortcut {
        sequence: "Q"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: Qt.quit()
    }
    Shortcut {
        sequence: "Space"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.togglePlaying()
    }
    Shortcut {
        sequence: "R"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.restart()
    }
    Shortcut {
        sequence: "W"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: backend.toggleWaitMode()
    }
    Shortcut {
        sequence: "D"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: backend.toggleDemoMode()
    }
    Shortcut {
        sequence: "/"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && backend.view === 0
        onActivated: topBar.openSongSearch()
    }
    Shortcut {
        sequence: "1"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.view = 0
    }
    Shortcut {
        sequence: "2"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.view = 1
    }
    Shortcut {
        sequence: "3"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.view = 2
    }
    Shortcut {
        sequence: "N"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.nextDrill()
    }
    Shortcut {
        sequence: "T"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: backend.sendTestChord()
    }
    Shortcut {
        sequence: "C"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.computerKeys = !backend.computerKeys
    }
    Shortcut {
        sequence: "O"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: backend.cycleOutputMode()
    }
    Shortcut {
        sequence: "I"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.cycleTone()
    }
    Shortcut {
        sequence: "B"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.toggleBandMode()
    }
    Shortcut {
        sequence: "M"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.cycleDemoHands()
    }
    Shortcut {
        sequence: "-"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.nudgePlaybackVolume(-5)
    }
    Shortcut {
        sequence: "="
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen
        onActivated: backend.nudgePlaybackVolume(5)
    }
    Shortcut {
        sequence: "H"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: humDialog.open()
    }
    Shortcut {
        sequence: "["
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && backend.playlistActive
        onActivated: backend.previousTrack()
    }
    Shortcut {
        sequence: "]"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && backend.playlistActive
        onActivated: backend.nextTrack()
    }
    Shortcut {
        sequence: "L"
        context: Qt.WindowShortcut
        enabled: !win.chromeOpen && !backend.computerKeys
        onActivated: backend.view === 1 ? backend.toggleDrillLoop() : backend.toggleLoop()
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            HeaderBar {
                id: topBar
                Layout.fillWidth: true
                onHumRequested: humDialog.open()
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.view

                PlayPage { id: playPage }
                TrainPage {}
                MidiPage {}
            }

            PianoKeyboard { Layout.fillWidth: true }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        implicitWidth: helpColumn.implicitWidth + 48
        implicitHeight: helpColumn.implicitHeight + 48
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            id: helpColumn
            width: 600
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Shortcuts")
                font.pixelSize: 20
            }

            Repeater {
                model: [
                    { keys: "/", action: qsTr("Search songs") },
                    { keys: "Space", action: qsTr("Play or pause") },
                    { keys: "R", action: qsTr("Restart the song") },
                    { keys: "W", action: qsTr("Toggle Wait Mode") },
                    { keys: "D", action: qsTr("Toggle Demo Listen") },
                    { keys: "1  2  3", action: qsTr("Practice, Train, and MIDI views") },
                    { keys: "N", action: qsTr("Next drill") },
                    { keys: "T", action: qsTr("Send a test chord") },
                    { keys: "C", action: qsTr("Toggle PC piano keys") },
                    { keys: "O", action: qsTr("Cycle audio output") },
                    { keys: "I", action: qsTr("Cycle Casio tone") },
                    { keys: "B", action: qsTr("Toggle band mode") },
                    { keys: "M", action: qsTr("Cycle demo hands") },
                    { keys: "-  =", action: qsTr("Playback volume down or up") },
                    { keys: "H", action: qsTr("Hum or sing to MIDI") },
                    { keys: "[  ]", action: qsTr("Previous track") + " / " + qsTr("Next track") },
                    { keys: "L", action: qsTr("Toggle playlist loop") + " / " + qsTr("Toggle train loop") },
                    { keys: "—", action: qsTr("Repeat song, Set A, Set B, and Clear A-B are Practice buttons") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") },
                    { keys: "A S D F G H J K L ;", action: qsTr("White keys from C4, when PC keys are on") },
                    { keys: "W E T Y U O P", action: qsTr("Black keys, when PC keys are on") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    width: 600
                    spacing: 16

                    Label {
                        Layout.preferredWidth: 210
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label {
                        text: modelData.action
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }

            Label {
                text: qsTr("While PC keys are on, W, D, T, H, and O are piano keys. Wait Mode, Demo, the test chord, Hum / Sing, and audio output stay on the buttons.")
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                color: theme.colors.muted
            }
        }
    }

    HumDialog { id: humDialog }
}
