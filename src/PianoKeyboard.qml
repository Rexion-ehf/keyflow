import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import "KeyboardGeom.js" as Geom

// Ivory and ebony stay the colors of a piano. Theme colors mark targets and hits.
Item {
    id: board
    implicitHeight: 168
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    function shownTargets() {
        if (backend.view === 1)
            return backend.drillRemainingNotes
        return backend.targetNotes
    }

    function contains(list, midi) {
        for (let i = 0; i < list.length; i++) {
            if (list[i] === midi)
                return true
        }
        return false
    }

    function fingerText(midi) {
        if (!backend.drillShowHints)
            return ""
        let hints = backend.fingerHints
        for (let i = 0; i < hints.length; i++) {
            if (hints[i].midi === midi)
                return hints[i].label
        }
        return ""
    }

    function keyFill(midi, white) {
        let ivory = white ? "#f7f4ee" : "#17171c"
        if (contains(backend.flashNotes, midi)) {
            if (backend.flashKind === "bad")
                return theme.colors.red
            if (backend.flashKind === "warn")
                return theme.colors.orange
            return theme.colors.green
        }
        if (contains(backend.pressedNotes, midi))
            return theme.accent
        if (contains(backend.previewNotes, midi))
            return theme.colors.cyan
        return ivory
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            spacing: 6

            AccentButton {
                text: qsTr("3 oct")
                highlighted: backend.keyboardRange === 0
                onClicked: backend.keyboardRange = 0
            }
            AccentButton {
                text: qsTr("61 keys")
                highlighted: backend.keyboardRange === 1
                onClicked: backend.keyboardRange = 1
            }
            AccentButton {
                text: qsTr("88 keys")
                highlighted: backend.keyboardRange === 2
                onClicked: backend.keyboardRange = 2
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                Layout.preferredWidth: 14
                Layout.preferredHeight: 10
                radius: Math.min(2, theme.radius)
                color: theme.accent
            }
            Label { text: qsTr("Right hand"); font.pixelSize: 12 }
            Rectangle {
                Layout.preferredWidth: 14
                Layout.preferredHeight: 10
                radius: Math.min(2, theme.radius)
                color: theme.colors.magenta
            }
            Label { text: qsTr("Left hand"); font.pixelSize: 12 }
        }

        Item {
            id: keys
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8

            readonly property var whites: {
                let list = []
                let from = backend.rangeStart
                let to = backend.rangeEnd
                for (let midi = from; midi <= to; midi++) {
                    if (Geom.isWhite(midi))
                        list.push(midi)
                }
                return list
            }
            readonly property var blacks: {
                let list = []
                let from = backend.rangeStart
                let to = backend.rangeEnd
                for (let midi = from; midi <= to; midi++) {
                    if (!Geom.isWhite(midi))
                        list.push(midi)
                }
                return list
            }
            readonly property real whiteW: whites.length > 0 ? width / whites.length : width

            Repeater {
                model: keys.whites
                delegate: Rectangle {
                    required property int modelData
                    objectName: "key" + modelData
                    x: Geom.whiteIndex(modelData, backend.rangeStart) * keys.whiteW
                    width: Math.max(1, keys.whiteW - 1)
                    height: keys.height
                    radius: Math.min(3, theme.radius)
                    color: board.keyFill(modelData, true)
                    border.width: board.contains(board.shownTargets(), modelData) ? 2 : 0
                    border.color: theme.accent

                    Label {
                        visible: modelData % 12 === 0 && parent.width > 16
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 4
                        text: Geom.noteName(modelData)
                        color: "#3a342c"
                        font.pixelSize: parent.width > 22 ? 11 : 9
                    }
                    Label {
                        visible: board.fingerText(modelData).length > 0
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.topMargin: 4
                        text: board.fingerText(modelData)
                        color: "#1a1a1e"
                        font.pixelSize: 11
                        font.bold: true
                    }
                    MouseArea {
                        anchors.fill: parent
                        onPressed: backend.simulateNoteOn(modelData)
                        onReleased: backend.simulateNoteOff(modelData)
                        onCanceled: backend.simulateNoteOff(modelData)
                    }
                }
            }

            Repeater {
                model: keys.blacks
                delegate: Rectangle {
                    required property int modelData
                    objectName: "key" + modelData
                    z: 2
                    x: Geom.whiteIndex(modelData, backend.rangeStart) * keys.whiteW - keys.whiteW * 0.28
                    y: 0
                    width: keys.whiteW * 0.56
                    height: keys.height * 0.58
                    radius: Math.min(3, theme.radius)
                    color: board.keyFill(modelData, false)
                    border.width: board.contains(board.shownTargets(), modelData) ? 2 : 0
                    border.color: theme.accent
                    Label {
                        visible: board.fingerText(modelData).length > 0
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.topMargin: 3
                        text: board.fingerText(modelData)
                        color: "#f7f7f8"
                        font.pixelSize: 10
                        font.bold: true
                    }
                    MouseArea {
                        anchors.fill: parent
                        onPressed: backend.simulateNoteOn(modelData)
                        onReleased: backend.simulateNoteOff(modelData)
                        onCanceled: backend.simulateNoteOff(modelData)
                    }
                }
            }
        }
    }
}
