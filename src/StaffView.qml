import QtQuick

import "KeyboardGeom.js" as Geom

// Notation stays left to right. Clefs come from Noto Music; noteheads are drawn.
Rectangle {
    id: staff
    color: theme.background
    border.color: theme.colors.selection
    border.width: 1
    radius: theme.radius
    clip: true
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    FontLoader {
        id: musicFont
        source: backend.musicFontUrl
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        anchors.margins: 8

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        Component.onCompleted: requestPaint()

        Connections {
            target: backend
            function onDrillChanged() { canvas.requestPaint() }
            function onHintChanged() { canvas.requestPaint() }
            function onPressedNotesChanged() { canvas.requestPaint() }
        }
        Connections {
            target: theme
            function onChanged() { canvas.requestPaint() }
        }
        Connections {
            target: musicFont
            function onStatusChanged() { canvas.requestPaint() }
        }

        function pitchClass(midi) {
            return ((midi % 12) + 12) % 12
        }
        function diatonic(midi) {
            let steps = [0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6]
            return (Math.floor(midi / 12) - 1) * 7 + steps[pitchClass(midi)]
        }
        function isSharp(midi) {
            let pc = pitchClass(midi)
            return pc === 1 || pc === 3 || pc === 6 || pc === 8 || pc === 10
        }

        onPaint: {
            let ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            let marks = backend.drillStaffMarks
            let notes = []
            for (let m = 0; m < marks.length; m++)
                notes.push(marks[m].midi)
            let wrongStaff = backend.drillStatusKind === "bad"
            let grand = backend.drillClef === "grand"
            let bass = backend.drillClef === "bass"
            let gap = Math.max(11, Math.min(16, height / (grand ? 16 : 10)))
            let trebleBottom = grand ? height * 0.38 : (bass ? 0 : height * 0.62)
            let bassBottom = grand ? height * 0.82 : height * 0.62

            function drawLines(bottomY) {
                ctx.strokeStyle = Geom.rgba(theme.foreground, 0.9)
                ctx.lineWidth = 1
                for (let i = 0; i < 5; i++) {
                    let y = bottomY - i * gap
                    ctx.beginPath()
                    ctx.moveTo(28, y)
                    ctx.lineTo(width - 16, y)
                    ctx.stroke()
                }
            }
            function drawClef(kind, bottomY) {
                ctx.fillStyle = Geom.rgba(theme.foreground, 1)
                if (musicFont.status === FontLoader.Ready) {
                    ctx.font = Math.round(gap * 4.4) + "px '" + musicFont.name + "'"
                    ctx.textBaseline = "alphabetic"
                    // The music font's clef sits on the staff's middle, not on the baseline.
                    if (kind === "treble")
                        ctx.fillText("\uD834\uDD1E", 30, bottomY - gap * 0.15)
                    else
                        ctx.fillText("\uD834\uDD22", 30, bottomY - gap * 1.15)
                } else {
                    ctx.font = "italic " + Math.round(gap * 2.4) + "px sans-serif"
                    ctx.textBaseline = "middle"
                    ctx.fillText(kind === "treble" ? "G" : "F", 36, bottomY - gap * 2)
                }
            }
            function noteY(midi, bottomMidi, bottomY) {
                return bottomY - (diatonic(midi) - diatonic(bottomMidi)) * (gap / 2)
            }
            function drawLedgers(rel, x, bottomY) {
                ctx.strokeStyle = Geom.rgba(theme.foreground, 0.9)
                ctx.lineWidth = 1
                let from = 0
                let to = 0
                if (rel >= 10) {
                    from = 10
                    to = rel % 2 === 0 ? rel : rel - 1
                } else if (rel <= -2) {
                    from = rel % 2 === 0 ? rel : rel + 1
                    to = -2
                } else {
                    return
                }
                for (let step = from; step <= to; step += 2) {
                    let y = bottomY - step * (gap / 2)
                    ctx.beginPath()
                    ctx.moveTo(x - 14, y)
                    ctx.lineTo(x + 14, y)
                    ctx.stroke()
                }
            }
            function drawSharp(x, y) {
                ctx.strokeStyle = Geom.rgba(theme.foreground, 1)
                ctx.lineWidth = 1.4
                ctx.beginPath()
                ctx.moveTo(x - 7, y - 9)
                ctx.lineTo(x - 7, y + 9)
                ctx.moveTo(x - 2, y - 9)
                ctx.lineTo(x - 2, y + 9)
                ctx.moveTo(x - 11, y - 2)
                ctx.lineTo(x + 2, y - 5)
                ctx.moveTo(x - 11, y + 5)
                ctx.lineTo(x + 2, y + 2)
                ctx.stroke()
            }
            function fingerFor(midi) {
                let hints = backend.fingerHints
                for (let i = 0; i < hints.length; i++) {
                    if (hints[i].midi === midi)
                        return hints[i]
                }
                return null
            }
            function drawNote(midi, x, bottomMidi, bottomY, state) {
                let y = noteY(midi, bottomMidi, bottomY)
                let rel = diatonic(midi) - diatonic(bottomMidi)
                let head = Math.max(7, gap * 0.48)
                let color = theme.accent
                if (state === "held")
                    color = theme.colors.green
                else if (state === "wrong" || wrongStaff)
                    color = theme.colors.red
                drawLedgers(rel, x, bottomY)
                if (isSharp(midi))
                    drawSharp(x - head * 2.6, y)
                if (state === "held") {
                    ctx.fillStyle = Geom.rgba(theme.colors.green, 0.28)
                    ctx.beginPath()
                    ctx.arc(x, y, head * 2.1, 0, Math.PI * 2)
                    ctx.fill()
                }
                ctx.fillStyle = Geom.rgba(color, 1)
                ctx.save()
                ctx.translate(x, y)
                ctx.rotate(-0.45)
                ctx.scale(1.2, 0.82)
                ctx.beginPath()
                ctx.arc(0, 0, head, 0, Math.PI * 2)
                ctx.fill()
                ctx.restore()
                ctx.strokeStyle = Geom.rgba(color, 1)
                ctx.lineWidth = Math.max(1.6, gap * 0.1)
                ctx.beginPath()
                if (rel < 4) {
                    ctx.moveTo(x + head * 0.95, y)
                    ctx.lineTo(x + head * 0.95, y - gap * 3.1)
                } else {
                    ctx.moveTo(x - head * 0.95, y)
                    ctx.lineTo(x - head * 0.95, y + gap * 3.1)
                }
                ctx.stroke()
                let hint = fingerFor(midi)
                if (hint && hint.finger > 0) {
                    ctx.fillStyle = Geom.rgba(theme.foreground, 1)
                    ctx.font = "bold 12px sans-serif"
                    ctx.textAlign = "center"
                    ctx.textBaseline = "bottom"
                    ctx.fillText(hint.label, x, y - head - 4)
                }
            }

            if (grand || !bass)
                drawLines(trebleBottom)
            if (grand || bass)
                drawLines(bassBottom)
            if (grand || !bass)
                drawClef("treble", trebleBottom)
            if (grand || bass)
                drawClef("bass", bassBottom)

            let x0 = Math.min(width * 0.42, 220)
            for (let n = 0; n < marks.length; n++) {
                let midi = marks[n].midi
                let useBass = grand ? midi < 60 : bass
                let bottomMidi = useBass ? 43 : 64
                let bottomY = useBass ? bassBottom : trebleBottom
                drawNote(midi, x0 + n * 36, bottomMidi, bottomY, marks[n].state)
            }
            if (backend.handPlacement.length > 0) {
                ctx.fillStyle = Geom.rgba(theme.colors.cyan, 1)
                ctx.font = "13px sans-serif"
                ctx.textAlign = "left"
                ctx.textBaseline = "top"
                ctx.fillText(backend.handPlacement, 28, 8)
            }
        }
    }
}
