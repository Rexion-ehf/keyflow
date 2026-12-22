.pragma library

// The highway and the keyboard share this geometry, so a falling note lands on its key.

function isWhite(midi) {
    var pc = midi % 12
    return pc === 0 || pc === 2 || pc === 4 || pc === 5 || pc === 7 || pc === 9 || pc === 11
}

function countWhites(start, end) {
    var n = 0
    for (var m = start; m <= end; m++) {
        if (isWhite(m))
            n++
    }
    return n
}

function whiteIndex(midi, start) {
    var n = 0
    for (var m = start; m < midi; m++) {
        if (isWhite(m))
            n++
    }
    return n
}

function whiteWidth(start, end, width) {
    var n = countWhites(start, end)
    return n > 0 ? width / n : width
}

function keyCenter(midi, start, end, width) {
    var ww = whiteWidth(start, end, width)
    if (isWhite(midi))
        return whiteIndex(midi, start) * ww + ww / 2
    return whiteIndex(midi, start) * ww
}

function noteName(midi) {
    var names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    var pc = ((midi % 12) + 12) % 12
    return names[pc] + (Math.floor(midi / 12) - 1)
}

function rgba(c, alpha) {
    if (!c || c.r === undefined)
        return "rgba(128,128,128,1)"
    var a = alpha === undefined ? c.a : alpha
    function channel(v) {
        return Math.max(0, Math.min(255, Math.round(v * 255)))
    }
    return "rgba(" + channel(c.r) + "," + channel(c.g) + "," + channel(c.b) + "," + a + ")"
}
