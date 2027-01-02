import QtQuick

import "KeyboardGeom.js" as Geom

// Falling notes share the keyboard's inset, so each bar lands on its key.
Canvas {
    id: canvas

    readonly property real lookahead: 3400
    readonly property real hitY: height - 18

    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    Component.onCompleted: requestPaint()

    Connections {
        target: backend
        function onSongTimeChanged() { canvas.requestPaint() }
        function onActiveNotesChanged() { canvas.requestPaint() }
        function onHintChanged() { canvas.requestPaint() }
        function onKeyboardRangeChanged() { canvas.requestPaint() }
    }
    Connections {
        target: theme
        function onChanged() { canvas.requestPaint() }
    }

    onPaint: {
        let ctx = getContext("2d")
        ctx.clearRect(0, 0, width, height)
        let boardW = Math.max(1, width - 16)
        let start = backend.rangeStart
        let end = backend.rangeEnd
        let whites = Geom.countWhites(start, end)
        let whiteW = whites > 0 ? boardW / whites : boardW

        let stripe = 0
        for (let midi = start; midi <= end; midi++) {
            if (!Geom.isWhite(midi))
                continue
            ctx.fillStyle = stripe % 2 === 0 ? Geom.rgba(theme.colors.selection, 0.55) : Geom.rgba(theme.foreground, 0.03)
            ctx.fillRect(8 + stripe * whiteW, 0, whiteW, height)
            stripe++
        }

        ctx.fillStyle = Geom.rgba(theme.accent, 0.22)
        ctx.fillRect(0, hitY - 8, width, 16)
        ctx.fillStyle = Geom.rgba(theme.accent, 0.95)
        ctx.fillRect(0, hitY - 1.5, width, 3)

        let notes = backend.activeNotes
        ctx.textAlign = "center"
        ctx.textBaseline = "middle"
        ctx.font = "12px sans-serif"
        for (let i = 0; i < notes.length; i++) {
            let note = notes[i]
            if (note.midi < start || note.midi > end)
                continue
            let leadBottom = note.startMs - backend.songTime
            let leadTop = note.startMs + note.durationMs - backend.songTime
            if (leadTop < -400 || leadBottom > lookahead + 200)
                continue
            let yBottom = hitY - leadBottom / lookahead * (hitY - 4)
            let yTop = hitY - leadTop / lookahead * (hitY - 4)
            if (yBottom - yTop < 8)
                yTop = yBottom - 8
            let center = 8 + Geom.keyCenter(note.midi, start, end, boardW)
            let barW = Geom.isWhite(note.midi) ? Math.max(8, whiteW * 0.72) : Math.max(6, whiteW * 0.48)
            let x = center - barW / 2
            // Magenta stays distinct when the accent itself is blue.
            let color = theme.colors.magenta
            if (note.state === "hit")
                color = theme.colors.green
            else if (note.state === "miss")
                color = theme.colors.red
            else if (note.hand === "right")
                color = theme.accent
            ctx.fillStyle = Geom.rgba(color, 0.95)
            ctx.fillRect(x, yTop, barW, yBottom - yTop)
            if (yBottom - yTop > 16 && barW > 14) {
                let ink = (0.299 * color.r + 0.587 * color.g + 0.114 * color.b) > 0.62 ? "#1a1a1e" : "#f7f7f8"
                ctx.fillStyle = ink
                ctx.save()
                ctx.beginPath()
                ctx.rect(x, yTop, barW, yBottom - yTop)
                ctx.clip()
                ctx.fillText(note.name, center, (yTop + yBottom) / 2)
                ctx.restore()
            }
            if (backend.drillShowHints && note.fingerLabel && yBottom - yTop > 22) {
                ctx.fillStyle = Geom.rgba(theme.foreground, 0.95)
                ctx.fillText(note.fingerLabel, center, yTop + 10)
            }
            if (note.roll && yBottom - yTop > 14) {
                ctx.fillStyle = Geom.rgba(theme.colors.yellow, 0.95)
                ctx.fillText("~", center, yBottom - 10)
            }
        }
    }
}
