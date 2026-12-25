import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: midiPage
    objectName: "midiView"

    component FloorPedal: Rectangle {
        id: tile
        property string title
        property string hint
        property bool lit: false
        property string extra: ""
        Layout.fillWidth: true
        implicitHeight: body.implicitHeight + 16
        radius: Math.min(8, theme.radius)
        color: lit ? theme.colors.cyan : theme.colors.selection
        border.width: 1
        border.color: lit ? theme.accent : "transparent"
        readonly property color ink: (0.299 * color.r + 0.587 * color.g + 0.114 * color.b) > 0.6 ? "#1a1a1e" : "#f7f7f8"

        Column {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 2

            Label {
                width: parent.width
                text: tile.extra.length > 0 ? tile.title + "  " + tile.extra : tile.title
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                font.bold: true
                color: tile.lit ? tile.ink : theme.foreground
            }
            Label {
                width: parent.width
                text: tile.hint
                wrapMode: Text.WordWrap
                font.pixelSize: 11
                color: tile.lit ? tile.ink : theme.colors.muted
            }
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight + 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds

    ColumnLayout {
        id: column
        x: 12
        y: 12
        width: flick.width - 24
        spacing: 8

        Label {
            text: qsTr("Connection")
            font.pixelSize: 20
        }
        Label {
            text: backend.statusMessage
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Label {
            objectName: "outputTarget"
            text: outputRoute()
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 14
        }
        Rectangle {
            objectName: "pedalUnit"
            Layout.fillWidth: true
            implicitHeight: pedalColumn.implicitHeight + 20
            radius: theme.radius
            color: "transparent"
            border.color: theme.colors.selection
            border.width: 1

            ColumnLayout {
                id: pedalColumn
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8

                Label {
                    text: qsTr("3-Pedal Floor Unit (SP-34)")
                    font.pixelSize: 14
                    font.bold: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FloorPedal {
                        objectName: "softPedal"
                        title: qsTr("Left: Soft / Una Corda (CC67)")
                        hint: qsTr("Softens the tone")
                        lit: backend.softDown
                    }
                    FloorPedal {
                        objectName: "sostPedal"
                        title: qsTr("Middle: Sostenuto (CC66)")
                        hint: qsTr("Holds only notes already pressed")
                        lit: backend.sostenutoDown
                    }
                    FloorPedal {
                        objectName: "sustainPedal"
                        title: qsTr("Right: Sustain / Damper (CC64)")
                        hint: qsTr("Holds all notes, and supports half-pedal")
                        extra: backend.sustainValue > 0 && backend.sustainValue < 127
                               ? qsTr("%1%").arg(midiPage.pageText(Math.round(backend.sustainValue * 100 / 127)))
                               : ""
                        lit: backend.sustainDown
                    }
                }
            }
        }

        AccentButton {
            objectName: "testChordButton"
            text: qsTr("Send test chord")
            highlighted: true
            onClicked: backend.sendTestChord()
        }

        Label {
            text: qsTr("Casio tone")
            font.pixelSize: 16
        }
        Label {
            text: qsTr("Bank Select MSB 0, then Program Change, from the CDP-S150 Tone List.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
        ComboBox {
            id: midiToneBox
            objectName: "midiToneBox"
            model: backend.toneNames
            currentIndex: backend.toneIndex
            Layout.preferredWidth: 240
            Material.roundedScale: theme.radius
            focusPolicy: Qt.NoFocus
            onActivated: function (index) {
                if (backend.toneIndex !== index)
                    backend.toneIndex = index
            }
        }
        RowLayout {
            spacing: 8
            Label {
                text: qsTr("Band mode")
                font.pixelSize: 13
            }
            Switch {
                objectName: "bandSwitch"
                checked: backend.bandMode
                focusPolicy: Qt.NoFocus
                onToggled: {
                    if (backend.bandMode !== checked)
                        backend.bandMode = checked
                }
            }
            Label {
                text: qsTr("Drums on PC synth")
                font.pixelSize: 13
            }
            Switch {
                objectName: "drumsPcSwitch"
                checked: backend.drumsToPc
                enabled: backend.bandMode
                focusPolicy: Qt.NoFocus
                onToggled: {
                    if (backend.drumsToPc !== checked)
                        backend.drumsToPc = checked
                }
            }
        }
        Label {
            visible: backend.bandMode
            text: qsTr("Training stays on the piano part. Other parts play on their own MIDI channels.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Repeater {
            model: backend.bandMode ? backend.bandParts : []
            delegate: RowLayout {
                required property var modelData
                spacing: 8
                Label {
                    text: qsTr("Ch %1").arg(modelData.channel)
                          + (modelData.pianoPart ? qsTr(" · piano part") : "")
                    font.pixelSize: 12
                    Layout.preferredWidth: 140
                }
                ComboBox {
                    model: backend.toneNames
                    currentIndex: modelData.toneIndex
                    Layout.preferredWidth: 200
                    font.pixelSize: 12
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onActivated: function (index) {
                        backend.setPartTone(modelData.channelIndex, index)
                    }
                }
            }
        }
        Label {
            objectName: "actionMessage"
            visible: text.length > 0
            text: backend.actionMessage
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            color: theme.colors.yellow
        }

        Label {
            text: qsTr("MIDI log")
            font.pixelSize: 16
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 80

            Label {
                anchors.centerIn: parent
                visible: backend.midiLog.length === 0
                text: qsTr("Play a key to see MIDI events")
                color: theme.colors.muted
            }

            ListView {
                id: log
                anchors.fill: parent
                clip: true
                model: backend.midiLog
                spacing: 2
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: log.width
                    height: row.implicitHeight + 8
                    color: index % 2 === 0 ? theme.colors.selection : "transparent"
                    radius: Math.min(4, theme.radius)

                    RowLayout {
                        id: row
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: 6
                        spacing: 10

                        Label {
                            text: modelData.time
                            font.pixelSize: 12
                            Layout.preferredWidth: 68
                        }
                        Label {
                            text: modelData.kind === "on" ? qsTr("Note on") : modelData.kind === "off" ? qsTr("Note off") : qsTr("Pedal")
                            font.pixelSize: 12
                            Layout.preferredWidth: 72
                        }
                        Label {
                            text: modelData.name
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            Layout.preferredWidth: modelData.kind === "pedal" ? 176 : 40
                            Layout.fillWidth: modelData.kind === "pedal"
                        }
                        Label {
                            text: modelData.kind === "on" || modelData.kind === "off"
                                  ? midiPage.pageText(modelData.velocity)
                                  : (modelData.velocity >= 64 ? qsTr("down") : qsTr("up"))
                            font.pixelSize: 12
                            Layout.preferredWidth: 48
                        }
                        Label {
                            text: modelData.sourceKey === "computer" ? qsTr("Computer") : modelData.sourceName
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }

        Label {
            text: qsTr("Plug the Casio CDP-S150 into a USB port. It is class-compliant, so it needs no driver.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Label {
            text: qsTr("Keyflow connects when the keyboard shows up, and prefers a device whose name contains CASIO.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Label {
            text: qsTr("The on-screen keys and the PC keys work the same as the Casio. Press C to toggle the PC keys.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
        Label {
            text: qsTr("The sustain pedal is controller 64 and shows in the log.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
            color: theme.colors.muted
        }
    }
    }

    function pageText(n) {
        return translator.language.length >= 0 ? Number(n).toLocaleString(Qt.locale(), "f", 0) : ""
    }

    function outputRoute() {
        const modes = [qsTr("Auto"), qsTr("PC Speakers"), qsTr("MIDI Keyboard"), qsTr("Both")]
        const index = Math.max(0, Math.min(modes.length - 1, backend.outputMode))
        let target = qsTr("No keyboard")
        if (backend.pcAudioActive && backend.midiOutputActive)
            target = qsTr("PC Speakers") + " + " + backend.deviceName
        else if (backend.midiOutputActive)
            target = backend.deviceName.length > 0 ? backend.deviceName : qsTr("MIDI Keyboard")
        else if (backend.pcAudioActive)
            target = qsTr("PC Speakers")
        return qsTr("%1 → %2").arg(modes[index]).arg(target)
    }
}
