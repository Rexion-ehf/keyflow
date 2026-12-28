import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Two rows, so Danish labels still fit beside the song and the speed slider.
Item {
    id: root
    implicitHeight: column.implicitHeight + 16
    readonly property bool popupOpen: songPopup.opened || deviceBox.popup.opened || difficultyBox.popup.opened
            || outputBox.popup.opened || toneBox.popup.opened
    signal humRequested()

    function openSongSearch() {
        songPopup.open()
    }

    function pickFiltered(row) {
        const songs = backend.filteredSongs
        if (row < 0 || row >= songs.length)
            return
        backend.songIndex = songs[row].index
        songPopup.close()
    }

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            AccentButton {
                text: qsTr("Practice")
                highlighted: backend.view === 0
                onClicked: backend.view = 0
            }
            AccentButton {
                text: qsTr("Train")
                highlighted: backend.view === 1
                onClicked: backend.view = 1
            }
            AccentButton {
                text: qsTr("MIDI")
                highlighted: backend.view === 2
                onClicked: backend.view = 2
            }

            Rectangle {
                // Width follows the label's own text, so a short status is not
                // squeezed down to the dot and then ellipsized.
                Layout.preferredHeight: 28
                Layout.preferredWidth: Math.min(280, pillText.implicitWidth + 36)
                radius: height / 2
                color: theme.colors.selection

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    width: 8
                    height: 8
                    radius: 4
                    // Green once a keyboard is subscribed; amber while we wait.
                    color: backend.connected ? theme.colors.green : theme.colors.yellow
                }
                Label {
                    id: pillText
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 24
                    anchors.rightMargin: 10
                    text: backend.connected && backend.deviceName.length > 0 ? backend.deviceName : qsTr("No keyboard")
                    elide: Text.ElideRight
                    font.pixelSize: 12
                }
            }

            Item { Layout.fillWidth: true }

            RowLayout {
                visible: backend.transcribing
                spacing: 6
                BusyIndicator {
                    running: backend.transcribing
                    implicitWidth: 16
                    implicitHeight: 16
                }
                Label {
                    text: backend.transcribeStatus
                    font.pixelSize: 12
                    color: theme.colors.muted
                    elide: Text.ElideRight
                    Layout.maximumWidth: 160
                }
            }

            AccentButton {
                text: qsTr("Open MIDI")
                leftPadding: 8
                rightPadding: 8
                onClicked: backend.openMidi()
            }
            AccentButton {
                text: qsTr("Import Audio")
                leftPadding: 8
                rightPadding: 8
                enabled: !backend.transcribing
                onClicked: backend.importAudio()
            }
            AccentButton {
                text: qsTr("Hum / Sing")
                leftPadding: 8
                rightPadding: 8
                enabled: !backend.transcribing && !backend.recording
                onClicked: root.humRequested()
            }

            Label {
                text: qsTr("PC keys")
                font.pixelSize: 13
            }
            Switch {
                checked: backend.computerKeys
                focusPolicy: Qt.NoFocus
                onToggled: {
                    if (backend.computerKeys !== checked)
                        backend.computerKeys = checked
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Button {
                id: songButton
                objectName: "songButton"
                visible: backend.view === 0
                Layout.fillWidth: true
                Layout.minimumWidth: 148
                Layout.preferredWidth: 280
                Layout.maximumWidth: 420
                Layout.horizontalStretchFactor: 3
                font.pixelSize: 13
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                text: backend.songTitle
                onClicked: songPopup.open()

                contentItem: Item {
                    RowLayout {
                        anchors.fill: parent
                        spacing: 8
                        Label {
                            text: songButton.text
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            font: songButton.font
                            color: theme.foreground
                            verticalAlignment: Text.AlignVCenter
                        }
                        Label {
                            text: translator.language.length >= 0
                                  ? Number(backend.totalSongCount).toLocaleString(Qt.locale(), "f", 0) : ""
                            color: theme.colors.muted
                            font.pixelSize: 12
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }

            ComboBox {
                id: deviceBox
                model: backend.availableDevices.length > 0 ? backend.availableDevices : [qsTr("No keyboard")]
                enabled: backend.availableDevices.length > 0
                currentIndex: backend.availableDevices.length > 0 ? Math.max(0, backend.deviceIndex) : 0
                Layout.fillWidth: true
                Layout.minimumWidth: 72
                Layout.preferredWidth: 140
                Layout.maximumWidth: 200
                Layout.horizontalStretchFactor: 1
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.availableDevices.length > 0)
                        backend.deviceIndex = index
                }
            }

            Label {
                text: qsTr("Output")
                font.pixelSize: 13
            }
            ComboBox {
                id: outputBox
                objectName: "outputBox"
                model: [qsTr("Auto"), qsTr("PC Speakers"), qsTr("MIDI Keyboard"), qsTr("Both")]
                currentIndex: backend.outputMode
                Layout.minimumWidth: 148
                Layout.preferredWidth: implicitWidth
                Layout.maximumWidth: 188
                font.pixelSize: 13
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.outputMode !== index)
                        backend.outputMode = index
                }
            }

            Label {
                text: qsTr("Tone")
                font.pixelSize: 13
            }
            ComboBox {
                id: toneBox
                objectName: "toneBox"
                model: backend.toneNames
                currentIndex: backend.toneIndex
                Layout.minimumWidth: 148
                Layout.preferredWidth: implicitWidth
                Layout.maximumWidth: 200
                font.pixelSize: 13
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.toneIndex !== index)
                        backend.toneIndex = index
                }
            }

            Label {
                visible: backend.view === 0
                text: qsTr("Wait")
                font.pixelSize: 13
            }
            Switch {
                visible: backend.view === 0
                checked: backend.waitMode
                focusPolicy: Qt.NoFocus
                onToggled: {
                    if (backend.waitMode !== checked)
                        backend.waitMode = checked
                }
            }

            Label {
                visible: backend.view === 0
                text: qsTr("Difficulty")
                font.pixelSize: 13
            }
            ComboBox {
                id: difficultyBox
                objectName: "difficultyBox"
                visible: backend.view === 0
                model: [qsTr("Beginner"), qsTr("Intermediate"), qsTr("Normal"), qsTr("Expert")]
                currentIndex: backend.difficulty
                Layout.minimumWidth: 128
                Layout.preferredWidth: 140
                Layout.maximumWidth: 148
                Material.roundedScale: theme.radius
                focusPolicy: Qt.NoFocus
                onActivated: function (index) {
                    if (backend.difficulty !== index)
                        backend.difficulty = index
                }
            }

            Label {
                visible: backend.view === 0
                text: qsTr("Speed")
                font.pixelSize: 13
            }
            Slider {
                visible: backend.view === 0
                from: 0.4
                to: 1.5
                value: backend.tempoScale
                Layout.fillWidth: true
                Layout.minimumWidth: 48
                Layout.preferredWidth: 110
                Layout.maximumWidth: 160
                Layout.horizontalStretchFactor: 1
                focusPolicy: Qt.NoFocus
                onMoved: backend.tempoScale = value
            }
            Label {
                visible: backend.view === 0
                text: qsTr("%1%").arg(translator.language.length >= 0 ? Math.round(backend.tempoScale * 100).toLocaleString(Qt.locale(), "f", 0) : "")
                font.pixelSize: 13
                Layout.preferredWidth: 52
            }
        }

        Label {
            visible: text.length > 0
            text: backend.loadError
            color: theme.colors.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: 12
        }
    }

    Popup {
        id: songPopup
        objectName: "songPopup"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        height: Math.min(540, parent ? parent.height - 48 : 540)
        modal: true
        focus: true
        padding: 12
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

        onAboutToShow: songSearchField.text = ""
        onOpened: songSearchField.forceActiveFocus()
        onClosed: songSearchField.focus = false

        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                TextField {
                    id: songSearchField
                    objectName: "songSearchField"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search songs…")
                    selectByMouse: true
                    font.pixelSize: 14
                    Material.roundedScale: theme.radius
                    onTextChanged: {
                        if (backend.songFilter !== text)
                            backend.songFilter = text
                    }
                    Keys.onReturnPressed: function (event) {
                        root.pickFiltered(0)
                        event.accepted = true
                    }
                    Keys.onEnterPressed: function (event) {
                        root.pickFiltered(0)
                        event.accepted = true
                    }
                    Keys.onEscapePressed: function (event) {
                        songPopup.close()
                        event.accepted = true
                    }
                }

                AccentButton {
                    text: qsTr("Clear")
                    visible: songSearchField.text.length > 0
                    onClicked: {
                        songSearchField.text = ""
                        songSearchField.forceActiveFocus()
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: songList
                    anchors.fill: parent
                    clip: true
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    model: backend.filteredSongs
                    section.property: "group"
                    section.criteria: ViewSection.FullString
                    section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    section.delegate: Rectangle {
                        id: sectionHeader
                        objectName: "songSection"
                        required property string section
                        width: songList.width
                        height: sectionTitle.implicitHeight + 10
                        color: theme.colors.selection

                        Label {
                            id: sectionTitle
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            text: sectionHeader.section
                            elide: Text.ElideRight
                            font.pixelSize: 11
                            font.bold: true
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: 0.8
                            color: theme.accent
                        }
                    }

                    delegate: ItemDelegate {
                        id: songRow
                        required property var modelData
                        width: ListView.view.width
                        hoverEnabled: true
                        highlighted: modelData.index === backend.songIndex
                        onClicked: {
                            backend.songIndex = modelData.index
                            songPopup.close()
                        }

                        background: Rectangle {
                            color: songRow.highlighted || songRow.hovered ? theme.colors.selection : "transparent"
                            radius: theme.radius
                        }

                        contentItem: Label {
                            text: modelData.title
                            elide: Text.ElideRight
                            font.pixelSize: 14
                            color: theme.foreground
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: songList.count === 0
                    text: qsTr("No matching songs")
                    color: theme.colors.muted
                }
            }
        }
    }
}
