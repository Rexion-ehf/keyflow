import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "trainView"

    function shown(n) {
        return translator.language.length >= 0 ? Number(n).toLocaleString(Qt.locale(), "f", 0) : ""
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 14

        ColumnLayout {
            Layout.preferredWidth: 340
            Layout.maximumWidth: 400
            Layout.fillHeight: true
            spacing: 8

            Label {
                text: backend.drillTitle
                font.pixelSize: 22
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            GridLayout {
                columns: 2
                columnSpacing: 6
                rowSpacing: 6
                Layout.fillWidth: true

                AccentButton {
                    text: qsTr("Notes")
                    highlighted: backend.drillMode === "notes"
                    Layout.fillWidth: true
                    onClicked: backend.drillMode = "notes"
                }
                AccentButton {
                    text: qsTr("Chords")
                    highlighted: backend.drillMode === "chords"
                    Layout.fillWidth: true
                    onClicked: backend.drillMode = "chords"
                }
                AccentButton {
                    text: qsTr("Scales")
                    highlighted: backend.drillMode === "scales"
                    Layout.fillWidth: true
                    onClicked: backend.drillMode = "scales"
                }
                AccentButton {
                    text: qsTr("Intervals")
                    highlighted: backend.drillMode === "intervals"
                    Layout.fillWidth: true
                    onClicked: backend.drillMode = "intervals"
                }
            }

            Label {
                text: backend.drillPrompt
                font.pixelSize: 18
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label {
                visible: text.length > 0
                text: backend.drillHint
                color: theme.colors.cyan
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label {
                visible: backend.drillLoopLabel.length > 0
                text: backend.drillLoopLabel
                font.pixelSize: 13
                color: theme.colors.cyan
            }
            Label {
                visible: text.length > 0
                text: backend.drillStatus
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                font.pixelSize: 14
                color: backend.drillStatusKind === "good" ? theme.colors.green : theme.colors.red
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AccentButton {
                    objectName: "nextDrill"
                    text: qsTr("Next")
                    highlighted: true
                    onClicked: backend.nextDrill()
                }
                AccentButton {
                    text: qsTr("Hear")
                    onClicked: backend.hearDrill()
                }
                AccentButton {
                    objectName: "drillLoopButton"
                    text: qsTr("Loop")
                    highlighted: backend.drillLoop
                    onClicked: backend.toggleDrillLoop()
                }
                AccentButton {
                    objectName: "drillSetButton"
                    text: qsTr("Set")
                    highlighted: backend.drillLoopSet
                    enabled: backend.drillLoop
                    onClicked: backend.drillLoopSet = !backend.drillLoopSet
                }
                Item { Layout.fillWidth: true }
                Label { text: qsTr("Hints"); font.pixelSize: 13 }
                Switch {
                    checked: backend.drillShowHints
                    focusPolicy: Qt.NoFocus
                    onToggled: {
                        if (backend.drillShowHints !== checked)
                            backend.drillShowHints = checked
                    }
                }
            }

            Label {
                visible: text.length > 0
                text: backend.actionMessage
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                color: theme.colors.yellow
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Label { text: qsTr("Solved") + " " + page.shown(backend.drillSolvedCount); font.pixelSize: 13 }
                Label { text: qsTr("Streak") + " " + page.shown(backend.drillStreak); font.pixelSize: 13 }
                Label {
                    text: qsTr("Avg") + " " + qsTr("%1 s").arg(translator.language.length >= 0 ? (backend.drillAvgMs / 1000).toLocaleString(Qt.locale(), "f", 1) : "")
                    font.pixelSize: 13
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }
            Item { Layout.fillHeight: true }
        }

        StaffView {
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }
}
