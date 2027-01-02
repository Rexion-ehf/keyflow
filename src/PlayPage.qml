import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    objectName: "playView"
    readonly property bool popupOpen: playlistBox.popup.opened || handsBox.popup.opened

    function shown(n) {
        return translator.language.length >= 0 ? Number(n).toLocaleString(Qt.locale(), "f", 0) : ""
    }

    component PedalPill: Rectangle {
        id: pill
        property string label
        property bool lit: false
        property string detail: ""
        implicitWidth: pillLabel.implicitWidth + 16
        implicitHeight: 24
        radius: height / 2
        color: lit ? theme.colors.selection : "transparent"
        border.width: 1
        border.color: lit ? theme.accent : theme.colors.selection

        Label {
            id: pillLabel
            anchors.centerIn: parent
            text: pill.detail.length > 0 ? pill.label + " " + pill.detail : pill.label
            font.pixelSize: 12
            color: pill.lit ? theme.colors.cyan : theme.colors.muted
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            spacing: 10

            AccentButton {
                objectName: "playButton"
                text: backend.playing ? qsTr("Pause") : qsTr("Play")
                highlighted: true
                onClicked: backend.togglePlaying()
            }
            AccentButton {
                text: qsTr("Restart")
                onClicked: backend.restart()
            }
            AccentButton {
                objectName: "demoButton"
                text: qsTr("Demo")
                highlighted: backend.demoMode
                onClicked: backend.toggleDemoMode()
            }
            AccentButton {
                objectName: "repeatSongButton"
                text: qsTr("Repeat song")
                highlighted: backend.songLoop
                onClicked: backend.toggleSongLoop()
            }
            AccentButton {
                objectName: "loopAButton"
                text: qsTr("Set A")
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.setLoopPointA()
            }
            AccentButton {
                objectName: "loopBButton"
                text: qsTr("Set B")
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.setLoopPointB()
            }
            AccentButton {
                objectName: "clearLoopButton"
                text: qsTr("Clear A-B")
                visible: backend.sectionLoop || backend.loopStart >= 0
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.clearSectionLoop()
            }
            Label {
                visible: backend.songLoop
                text: qsTr("Repeat %1").arg(page.shown(backend.songLoopCount))
                font.pixelSize: 12
                color: theme.colors.cyan
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                visible: backend.waitingForKeys
                implicitWidth: waitLabel.implicitWidth + 16
                implicitHeight: waitLabel.implicitHeight + 8
                radius: height / 2
                color: theme.colors.selection
                border.color: theme.accent
                border.width: 1
                Label {
                    id: waitLabel
                    anchors.centerIn: parent
                    text: qsTr("Waiting for: %1").arg(backend.waitingLabel)
                    font.pixelSize: 13
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            spacing: 10

            Label { text: qsTr("Hits") + " " + page.shown(backend.hits); font.pixelSize: 13 }
            Label { text: qsTr("Wrong") + " " + page.shown(backend.wrongCount); font.pixelSize: 13 }
            Label { text: qsTr("Streak") + " " + page.shown(backend.streak); font.pixelSize: 13 }
            Label {
                text: qsTr("Accuracy") + " " + qsTr("%1%").arg(page.shown(Math.round(backend.accuracyPercent)))
                font.pixelSize: 13
            }
            Label {
                objectName: "noteCount"
                text: backend.activeNoteCount === backend.rawNoteCount
                      ? qsTr("%1 notes").arg(page.shown(backend.activeNoteCount))
                      : qsTr("%1 / %2 notes").arg(page.shown(backend.activeNoteCount)).arg(page.shown(backend.rawNoteCount))
                font.pixelSize: 13
                color: theme.colors.muted
            }
            Label {
                text: qsTr("Playback")
                font.pixelSize: 12
                color: theme.colors.muted
            }
            Slider {
                id: volumeSlider
                objectName: "volumeSlider"
                from: 10
                to: 100
                stepSize: 1
                value: backend.playbackVolume
                Layout.preferredWidth: 270
                Layout.preferredHeight: 36
                implicitHeight: 36
                focusPolicy: Qt.NoFocus
                onMoved: backend.playbackVolume = Math.round(value)
                handle: Rectangle {
                    x: volumeSlider.leftPadding + volumeSlider.visualPosition * (volumeSlider.availableWidth - width)
                    y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                    width: 28
                    height: 28
                    radius: 14
                    color: volumeSlider.pressed ? theme.accent : theme.colors.cyan
                    border.color: theme.accent
                    border.width: 2
                }
            }
            Label {
                text: qsTr("%1%").arg(page.shown(backend.playbackVolume))
                font.pixelSize: 12
                Layout.preferredWidth: 40
            }
            Item { Layout.fillWidth: true }
            PedalPill {
                objectName: "softPill"
                label: qsTr("Soft")
                lit: backend.softDown
            }
            PedalPill {
                objectName: "sostPill"
                label: qsTr("Sost")
                lit: backend.sostenutoDown
            }
            PedalPill {
                objectName: "sustainPill"
                label: qsTr("Sustain")
                lit: backend.sustainDown
                detail: backend.sustainValue > 0 && backend.sustainValue < 127
                        ? qsTr("%1%").arg(page.shown(Math.round(backend.sustainValue * 100 / 127)))
                        : ""
            }
            Label { text: qsTr("Hints"); font.pixelSize: 12; color: theme.colors.muted }
            Switch {
                objectName: "playHintsSwitch"
                checked: backend.drillShowHints
                focusPolicy: Qt.NoFocus
                onToggled: {
                    if (backend.drillShowHints !== checked)
                        backend.drillShowHints = checked
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            spacing: 8

            Label {
                text: qsTr("Playlist")
                font.pixelSize: 12
                color: theme.colors.muted
            }
            ComboBox {
                id: playlistBox
                objectName: "playlistBox"
                model: backend.playlistNames
                currentIndex: backend.playlistIndex
                Layout.preferredWidth: 200
                Layout.maximumWidth: 260
                font.pixelSize: 12
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.playlistIndex !== index)
                        backend.playlistIndex = index
                }
            }
            AccentButton {
                objectName: "prevTrackButton"
                text: qsTr("Prev")
                enabled: backend.playlistActive
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.previousTrack()
            }
            AccentButton {
                objectName: "nextTrackButton"
                text: qsTr("Next")
                enabled: backend.playlistActive
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.nextTrack()
            }
            Label {
                visible: backend.playlistActive
                text: backend.playlistPositionLabel
                font.pixelSize: 12
                color: theme.colors.muted
            }
            AccentButton {
                objectName: "loopButton"
                text: qsTr("Loop playlist")
                highlighted: backend.loopEnabled
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.toggleLoop()
            }
            AccentButton {
                objectName: "shuffleButton"
                text: qsTr("Shuffle")
                highlighted: backend.shuffleEnabled
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.toggleShuffle()
            }
            AccentButton {
                objectName: "bandButton"
                text: qsTr("Band")
                highlighted: backend.bandMode
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.toggleBandMode()
            }
            Label {
                text: qsTr("Hands")
                font.pixelSize: 12
                color: theme.colors.muted
            }
            ComboBox {
                id: handsBox
                objectName: "handsBox"
                model: [qsTr("Both hands"), qsTr("Left only"), qsTr("Right only")]
                currentIndex: backend.demoHands
                Layout.preferredWidth: 120
                font.pixelSize: 12
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.demoHands !== index)
                        backend.demoHands = index
                }
            }
            Label {
                text: qsTr("Hand span")
                font.pixelSize: 12
                color: theme.colors.muted
            }
            ComboBox {
                id: handSpanBox
                objectName: "handSpanBox"
                model: [qsTr("Small"), qsTr("Medium"), qsTr("Large")]
                currentIndex: backend.handSpan
                Layout.preferredWidth: 100
                font.pixelSize: 12
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.handSpan !== index)
                        backend.handSpan = index
                }
            }
            Label {
                text: qsTr("Split")
                font.pixelSize: 12
                color: theme.colors.muted
                visible: !backend.handsFromFile
            }
            Slider {
                objectName: "splitSlider"
                visible: !backend.handsFromFile
                from: 36
                to: 84
                stepSize: 1
                value: backend.splitPoint
                Layout.preferredWidth: 80
                focusPolicy: Qt.NoFocus
                onMoved: backend.splitPoint = Math.round(value)
            }
            Label {
                visible: backend.handPlacement.length > 0
                text: backend.handPlacement
                font.pixelSize: 12
                color: theme.colors.cyan
                elide: Text.ElideRight
                Layout.maximumWidth: 180
            }
            Item { Layout.fillWidth: true }
        }

        Rectangle {
            id: harmonyStrip
            objectName: "harmonyStrip"
            visible: backend.hasHarmonyInfo
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            implicitHeight: 28
            radius: Math.min(4, theme.radius)
            color: theme.colors.selection

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 4
                spacing: 4

                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    text: {
                        const key = backend.detectedKey
                        const bpm = translator.language.length >= 0
                                    ? Number(backend.detectedBpm).toLocaleString(Qt.locale(), "f",
                                                                                backend.detectedBpm % 1 ? 1 : 0)
                                    : ""
                        const list = backend.recommendedChords
                        const names = []
                        for (let i = 0; i < list.length; ++i)
                            names.push(list[i].chord)
                        if (names.length > 0)
                            return qsTr("Key: %1 · %2 BPM · Chords: %3").arg(key).arg(bpm).arg(names.join(" | "))
                        return qsTr("Key: %1 · %2 BPM").arg(key).arg(bpm)
                    }
                }
                Item {
                    objectName: "harmonyDismiss"
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                    Label {
                        anchors.centerIn: parent
                        text: "×"
                        font.pixelSize: 16
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: backend.clearHarmonyInfo()
                    }
                }
            }
        }

        Item {
            id: timeline
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.preferredHeight: 10
            Rectangle {
                anchors.fill: parent
                radius: 4
                color: theme.colors.selection
            }
            Rectangle {
                visible: backend.sectionLoop && backend.songDuration > 0
                x: parent.width * backend.loopStart / backend.songDuration
                width: parent.width * (backend.loopEnd - backend.loopStart) / backend.songDuration
                height: parent.height
                radius: 4
                color: theme.colors.cyan
                opacity: 0.55
            }
            Rectangle {
                width: backend.songDuration > 0 ? parent.width * Math.min(1, backend.songTime / backend.songDuration) : 0
                height: parent.height
                radius: 4
                color: theme.accent
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            NoteHighway {
                anchors.fill: parent
                LayoutMirroring.enabled: false
            }

            Item {
                z: 2
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                anchors.topMargin: 10
                width: banner.implicitWidth
                height: banner.visible ? banner.implicitHeight : 0

                Rectangle {
                    id: banner
                    visible: backend.lastFeedback.length > 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    implicitWidth: Math.max(feedbackTitle.implicitWidth, feedbackDetail.implicitWidth) + 28
                    implicitHeight: feedbackTitle.implicitHeight + (feedbackDetail.visible ? feedbackDetail.implicitHeight + 2 : 0) + 14
                    radius: theme.radius
                    color: {
                        if (backend.lastFeedbackKind === "good")
                            return theme.colors.green
                        if (backend.lastFeedbackKind === "warn")
                            return theme.colors.orange
                        return theme.colors.red
                    }
                    readonly property color ink: (0.299 * color.r + 0.587 * color.g + 0.114 * color.b) > 0.6 ? "#1a1a1e" : "#f7f7f8"

                    Label {
                        id: feedbackTitle
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.topMargin: 7
                        text: backend.lastFeedback
                        font.pixelSize: 22
                        font.bold: true
                        color: banner.ink
                    }
                    Label {
                        id: feedbackDetail
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: feedbackTitle.bottom
                        visible: text.length > 0
                        text: backend.lastFeedbackDetail
                        font.pixelSize: 13
                        color: banner.ink
                    }
                }
            }
        }
    }
}
