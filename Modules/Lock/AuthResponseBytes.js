.pragma library

// Qt.md5 uses QString::toUtf8(). Probe a non-secret literal once: some Qt
// releases drop lone surrogates instead of emitting a one-byte replacement.
const loneSurrogateBytes = Qt.md5("\ud800") === Qt.md5("") ? 0 : 1

// Count only: never create a second encoded copy of the response.
function utf8ByteLength(text) {
    var bytes = 0
    for (var i = 0; i < text.length; ++i) {
        var unit = text.charCodeAt(i)
        if (unit < 0x80) {
            bytes++
        } else if (unit < 0x800) {
            bytes += 2
        } else if (unit >= 0xd800 && unit <= 0xdbff) {
            var next = text.charCodeAt(i + 1)
            if (next >= 0xdc00 && next <= 0xdfff) {
                bytes += 4
                ++i
            } else {
                bytes += loneSurrogateBytes
            }
        } else if (unit >= 0xdc00 && unit <= 0xdfff) {
            bytes += loneSurrogateBytes
        } else {
            bytes += 3
        }
    }
    return bytes
}

function responseFits(text, maxResponseSize) {
    return maxResponseSize <= 0 || utf8ByteLength(text) < maxResponseSize
}
