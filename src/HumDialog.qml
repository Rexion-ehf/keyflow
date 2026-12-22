import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Popup {
    id: root
    objectName: "humDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    padding: 20
    implicitWidth: body.implicitWidth + 40
    implicitHeight: body.implicitHeight + 40
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    onClosed: {
        if (backend.recording)
            backend.cancelRecording()
    }

    ColumnLayout {
        id: body
        implicitWidth: 440
        spacing: 12
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            text: qsTr("Hum / Sing")
            font.pixelSize: 20
        }

        Label {
            text: qsTr("Source")
            font.pixelSize: 13
            color: theme.colors.muted
        }
        ButtonGroup { id: sourceGroup }
        RowLayout {
            Layout.fillWidth: true
            spacing: 16
            RadioButton {
                id: micRadio
                objectName: "micRadio"
                text: qsTr("Microphone")
                checked: true
                ButtonGroup.group: sourceGroup
                focusPolicy: Qt.NoFocus
            }
            RadioButton {
                id: desktopRadio
                objectName: "desktopRadio"
                text: qsTr("Desktop Audio")
                ButtonGroup.group: sourceGroup
                focusPolicy: Qt.NoFocus
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Switch {
                id: harmonySwitch
                objectName: "harmonySwitch"
                checked: true
                focusPolicy: Qt.NoFocus
            }
            Label {
                text: qsTr("Add recommended chords")
                font.pixelSize: 13
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
        }

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: {
                const s = backend.recordingSeconds
                const m = Math.floor(s / 60)
                const r = s % 60
                return m + ":" + (r < 10 ? "0" : "") + r
            }
            font.pixelSize: 28
            color: backend.recording ? theme.accent : theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            AccentButton {
                objectName: "humRecordButton"
                Layout.fillWidth: true
                text: backend.recording ? qsTr("Stop & Transcribe") : qsTr("Start Recording")
                highlighted: true
                enabled: !backend.transcribing
                onClicked: {
                    if (backend.recording)
                        backend.stopRecordingAndTranscribe(harmonySwitch.checked)
                    else
                        backend.startRecording(desktopRadio.checked)
                }
            }
            Button {
                text: qsTr("Cancel")
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onClicked: {
                    if (backend.recording)
                        backend.cancelRecording()
                    root.close()
                }
            }
        }

        RowLayout {
            visible: backend.transcribing
            Layout.fillWidth: true
            spacing: 8
            BusyIndicator {
                running: backend.transcribing
                implicitWidth: 22
                implicitHeight: 22
            }
            Label {
                text: backend.transcribeStatus
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 13
            }
        }

        Label {
            visible: backend.loadError.length > 0
            text: backend.loadError
            color: theme.colors.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
        }

        ColumnLayout {
            visible: backend.hasHarmonyInfo
            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Detected Key: %1").arg(backend.detectedKey)
                font.pixelSize: 14
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Scale: %1").arg(backend.detectedScale.join("  "))
                font.pixelSize: 13
                color: theme.colors.muted
            }

            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: backend.recommendedChords
                    delegate: Rectangle {
                        required property var modelData
                        implicitWidth: pillLabel.implicitWidth + 16
                        implicitHeight: pillLabel.implicitHeight + 8
                        radius: Math.min(4, theme.radius)
                        color: theme.colors.selection
                        Label {
                            id: pillLabel
                            anchors.centerIn: parent
                            text: qsTr("Bar %1: %2 [%3]").arg(modelData.bar).arg(modelData.chord).arg(
                                      (modelData.notes || []).join(" "))
                            font.pixelSize: 12
                        }
                    }
                }
            }

            AccentButton {
                objectName: "playInKeyflow"
                text: qsTr("Play in Keyflow")
                highlighted: true
                onClicked: {
                    backend.view = 0
                    root.close()
                }
            }
        }
    }
}
