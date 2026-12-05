pragma ComponentBehavior: Bound
import QtQuick

Canvas {
    id: root

    property string scene: "day"
    signal paintedScene(string scene)
    onSceneChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    function gradient(ctx, stops) {
        const fill = ctx.createLinearGradient(0, 0, 0, height)
        for (const stop of stops)
            fill.addColorStop(stop[0], stop[1])
        ctx.fillStyle = fill
        ctx.fillRect(0, 0, width, height)
    }

    function glow(ctx, x, y, size, color, transparent) {
        const px = x * width, py = y * height
        const fill = ctx.createRadialGradient(px, py, 0, px, py, size * height)
        fill.addColorStop(0, color)
        fill.addColorStop(1, transparent)
        ctx.fillStyle = fill
        ctx.fillRect(0, 0, width, height)
    }

    function ridge(ctx, color, y, peaks) {
        ctx.fillStyle = color
        ctx.beginPath()
        ctx.moveTo(0, height)
        for (let i = 0; i < peaks.length; ++i)
            ctx.lineTo(width * i / (peaks.length - 1), height * (y + peaks[i]))
        ctx.lineTo(width, height)
        ctx.closePath()
        ctx.fill()
    }

    function wave(ctx, color, y, lift, slope) {
        ctx.fillStyle = color
        ctx.beginPath()
        ctx.moveTo(0, height * y)
        ctx.bezierCurveTo(width * 0.42, height * (y - lift), width * 0.72,
            height * (y + lift + slope), width, height * (y + slope))
        ctx.lineTo(width, height)
        ctx.lineTo(0, height)
        ctx.closePath()
        ctx.fill()
    }

    function stars(ctx) {
        for (let i = 0; i < 125; ++i) {
            const x = ((i * 491) % 1021) / 1021 * width
            const y = ((i * i * 31 + i * 119) % 1019) / 1019 * height * 0.72
            ctx.fillStyle = i % 9 === 0 ? "#b9d0ec" : "#557497"
            ctx.beginPath()
            ctx.arc(x, y, i % 9 === 0 ? 1.15 : 0.65, 0, 2 * Math.PI)
            ctx.fill()
        }
    }

    onPaint: {
        const ctx = getContext("2d")
        switch (scene) {
        case "night":
            gradient(ctx, [[0, "#101a35"], [0.54, "#243e60"], [1, "#465778"]])
            glow(ctx, 0.19, 0.38, 0.62, "#385e78", "#00385e78")
            stars(ctx)
            ridge(ctx, "#2b4461", 0.64, [0.05, 0.02, -0.04, -0.01, -0.09, -0.05, 0.03, 0.06, 0])
            ridge(ctx, "#1b304a", 0.77, [0.01, -0.04, -0.10, -0.06, -0.07, -0.02, 0.02, -0.01, -0.06])
            wave(ctx, "#101f35", 0.85, 0.15, 0.05)
            break
        case "sunset":
            gradient(ctx, [[0, "#5f618a"], [0.36, "#b1879c"], [0.68, "#efaa89"], [1, "#f9d4a1"]])
            glow(ctx, 0.66, 0.65, 0.30, "#ffe8ac", "#00ffe8ac")
            ridge(ctx, "#98778d", 0.73, [0.01, 0.03, -0.01, 0.035, -0.01, 0.03, 0.02, 0.03, -0.015])
            wave(ctx, "#695770", 0.80, 0.13, -0.035)
            wave(ctx, "#46465f", 0.92, 0.08, -0.055)
            break
        case "sand":
            gradient(ctx, [[0, "#b9d9df"], [0.47, "#f6e8ce"], [1, "#fcf1d9"]])
            wave(ctx, "#e9cda4", 0.56, 0.24, 0.07)
            wave(ctx, "#f1dcb8", 0.66, 0.22, 0.12)
            wave(ctx, "#d8b68c", 0.94, 0.13, -0.23)
            wave(ctx, "#e9cfa7", 0.97, 0.13, -0.22)
            break
        case "ocean":
            gradient(ctx, [[0, "#336c91"], [0.43, "#286381"], [1, "#112c49"]])
            glow(ctx, 0.15, 0.12, 0.72, "#438397", "#00438397")
            wave(ctx, "#306c84", 0.38, 0.22, 0.11)
            wave(ctx, "#245776", 0.56, 0.18, 0.025)
            wave(ctx, "#1a4564", 0.76, 0.25, -0.04)
            wave(ctx, "#15344f", 0.90, 0.16, -0.07)
            break
        case "stripes": {
            const stripes = ["#d1dcdb", "#b8caca", "#799fa5", "#9cb8bb", "#c0cfce", "#e1e5d9", "#f4ebd2", "#e1c999"]
            for (let x = 0; x < width; x += 13) {
                ctx.fillStyle = stripes[(x / 13) % stripes.length]
                ctx.fillRect(x, 0, 13, height)
            }
            break
        }
        default:
            gradient(ctx, [[0, "#81afd5"], [0.55, "#c9e0ed"], [1, "#f9eedb"]])
            glow(ctx, 0.84, 0.30, 0.55, "#fff3d7", "#00fff3d7")
            ridge(ctx, "#a9c9d5", 0.71, [-0.04, 0.015, -0.09, -0.015, -0.11, -0.045, 0.025, -0.015, -0.095, -0.05])
            ridge(ctx, "#729aa9", 0.82, [-0.045, 0.01, -0.06, -0.11, -0.04, -0.025, 0.03, -0.015, -0.075])
            wave(ctx, "#527e84", 0.86, 0.14, 0.08)
            wave(ctx, "#436a74", 0.96, 0.08, -0.04)
        }
        paintedScene(scene)
    }
}
