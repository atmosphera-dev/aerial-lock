import QtQuick
import QtTest
import "../Modules/Lock" as LockModule

Rectangle {
    id: root
    width: 320
    height: 240
    color: "black"

    Item { id: sceneryItem; anchors.fill: parent }

    Component {
        id: flatBackdrop
        Rectangle { anchors.fill: parent }
    }

    Component {
        id: frostComponent
        LockModule.FrostedText { text: "10:26" }
    }

    Component {
        id: macintoshComponent
        LockModule.MacintoshFrostedText { text: "10:26" }
    }

    Component {
        id: surfaceComponent
        LockModule.FrostedSurface {
            width: 112
            height: 48
            radius: height / 2
            Rectangle { objectName: "surfaceTestContent"; width: 4; height: 4; color: "red" }
        }
    }

    Component {
        id: movingParent
        Item {
            property alias shiftX: shift.x
            transform: Translate { id: shift }
        }
    }

    TestCase {
        name: "FrostedText"
        when: windowShown

        function test_defaultMaterial() {
            const frost = createTemporaryObject(frostComponent, root)
            verify(frost !== null)
            compare(frost.blurRadius, 8)
            compare(frost.padding, frost.blurRadius)
            compare(Qt.alpha(frost.tintColor, 1), Qt.rgba(1, 1, 1, 1))
            fuzzyCompare(frost.tintColor.a, 0.25, 0.001)
            compare(frost.fallbackColor, frost.tintColor)
            compare(Qt.alpha(frost.frostEdgeColor, 1), Qt.rgba(1, 1, 1, 1))
            fuzzyCompare(frost.frostEdgeColor.a, 0.40, 0.001)
            compare(frost.adaptiveMode, "off")
            compare(frost.adaptivePivot, 0.55)
            verify(frost.glassEnabled)
            verify(!frost.dropShadowEnabled)
            compare(frost.shadowRadius, 12)
        }

        function test_backdropCropFollowsAncestor_data() {
            return [{tag: "text", component: frostComponent, backdropProperty: "scenery"},
                    {tag: "surface", component: surfaceComponent, backdropProperty: "backdrop"}]
        }

        function test_backdropCropFollowsAncestor(data) {
            const carrier = createTemporaryObject(movingParent, root, {x: 20, y: 18})
            verify(carrier !== null)
            const frost = createTemporaryObject(data.component, carrier, {x: 30, y: 25, width: 112, height: 48})
            verify(frost !== null)
            frost[data.backdropProperty] = sceneryItem
            const sample = findChild(frost, "frostedBackdropSample")
            verify(sample !== null)
            compare(sample.sourceItem, sceneryItem)
            const initial = Qt.rect(42, 35, frost.width + 16, frost.height + 16)
            tryCompare(sample, "sourceRect", initial)

            // Enfield's failed-auth shake uses Translate on the auth column.
            // Neither this transform nor its reset changes the child's x/y.
            carrier.shiftX = 9
            tryCompare(sample, "sourceRect", Qt.rect(51, 35, initial.width, initial.height))
            carrier.shiftX = 0
            tryCompare(sample, "sourceRect", initial)
            carrier.y += 13
            tryCompare(sample, "sourceRect", Qt.rect(42, 48, initial.width, initial.height))

            frost[data.backdropProperty] = null
            compare(sample.sourceRect, Qt.rect(0, 0, 0, 0))
            verify(!sample.live)
        }

        function test_surfaceRoundedMaskAndForeground() {
            const scenery = createTemporaryObject(flatBackdrop, root, {color: "#808080"})
            const surface = createTemporaryObject(surfaceComponent, root, {x: 24, y: 24, backdrop: scenery})
            verify(surface !== null)
            const content = findChild(surface, "surfaceTestContent")
            verify(content !== null)
            compare(content.parent, surface.contentItem)
            verify(waitForRendering(surface))
            const frame = grabImage(root)
            function px(x) { return Math.floor((surface.x + x) * frame.width / root.width) }
            function py(y) { return Math.floor((surface.y + y) * frame.height / root.height) }
            const farCorner = px(surface.width - 2)
            compare(frame.red(farCorner, py(2)), 128)
            compare(frame.red(px(2), py(2)), 255)
            compare(frame.green(px(2), py(2)), 0)
            const middle = px(surface.width / 2)
            const fill = frame.red(middle, py(surface.height / 2))
            // Gray is unchanged by the saturation lift; only the native path
            // adds the brightness lift before compositing 25% white over it.
            const lift = surface.materialActive ? 0.035 * 255 : 0
            fuzzyCompare(fill, Math.round(0.25 * 255 + 0.75 * (128 + lift)), 2)
            if (surface.materialActive) {
                const edge = Math.max(frame.red(middle, py(0)), frame.red(middle, py(1)))
                verify(edge > fill + 5, "rounded mask must have an inner rim")
            }
        }

        function test_squareSurfaceRimWithoutBlur() {
            const scenery = createTemporaryObject(flatBackdrop, root, {color: "#808080"})
            const surface = createTemporaryObject(surfaceComponent, root, {
                x: 24, y: 24, radius: 0, backdrop: scenery, frostBlurRadius: 0
            })
            if (!surface.materialActive)
                skip("Requires the native frost shader")
            verify(waitForRendering(surface))
            const frame = grabImage(root)
            const dpr = frame.width / root.width
            const x = Math.round((surface.x + surface.width / 2) * dpr)
            const y = Math.round(surface.y * dpr)
            const fill = frame.red(x, y + Math.round(surface.height * dpr / 2))
            verify(frame.red(x, y) > fill + 5, "zero blur still leaves an inner rim")
        }

        function test_macintoshMaterial() {
            const frost = createTemporaryObject(macintoshComponent, root, { scenery: sceneryItem })
            verify(frost !== null)
            verify(frost.glassEnabled)
            compare(frost.frostPigment, Qt.rgba(1, 1, 1, 1))
            compare(frost.frostOpacity, 0.25)
            compare(frost.frostBlurRadius, 8)
            compare(frost.frostEdgePigment, Qt.rgba(1, 1, 1, 1))
            compare(frost.frostEdgeOpacity, 0.40)
            compare(frost.frostEdgeWidth, 1)
            compare(frost.frostSaturationLift, 0.12)
            compare(frost.frostBrightnessLift, 0.035)
            compare(frost.tintShadeFactor, 1)
            compare(frost.fontFamily, "")
            verify(frost.fontBold)
            verify(!frost.dropShadowEnabled)
            compare(frost.adaptiveMode, "shadow")
            compare(frost.adaptiveShadowStrength, 0.60)
            compare(frost.adaptivePivot, 0.55)
            compare(frost.shadowActive, frost.materialActive)
        }

        function test_dropShadowGeometry() {
            const frost = createTemporaryObject(frostComponent, root, { glassEnabled: false,
                scenery: sceneryItem, shadowRadius: 3, shadowOffsetY: 2, dropShadowEnabled: true })
            verify(frost !== null)
            compare(frost.shadowPadding(), 6)
            compare(frost.renderPadding, frost.materialActive ? 6 : 0)
            verify(!frost.blurActive)
            verify(!frost.sampleScenery)
            compare(frost.shadowOffsetUv(8), Qt.vector2d(0, 0.25))
            frost.shadowOffsetY = -3
            compare(frost.shadowPadding(), 7)
            compare(frost.shadowOffsetUv(0), Qt.vector2d(0, -3))
            frost.dropShadowEnabled = false
            compare(frost.shadowPadding(), 4)
            verify(!frost.materialActive)
            frost.dropShadowEnabled = true
            frost.adaptiveMode = "shadow"
            verify(frost.sampleScenery)
            frost.adaptiveShadowStrength = 0
            verify(!frost.sampleScenery)
            verify(!frost.shadowActive)
        }

        function test_adaptationWeights_data() {
            return [
                {tag: "off", mode: "off", weights: Qt.vector4d(0, 0, 0, 0)},
                {tag: "edge", mode: "edge", weights: Qt.vector4d(0.4, 0, 0, 0)},
                {tag: "shadow", mode: "shadow", weights: Qt.vector4d(0, 0.5, 0, 0)},
                {tag: "vibrancy", mode: "vibrancy", weights: Qt.vector4d(0, 0, 0.7, 0)},
                {tag: "combined", mode: "edge-shadow", weights: Qt.vector4d(0.48, 0.36, 0, 0)},
                {tag: "darken fill", mode: "darken-fill", weights: Qt.vector4d(0, 0, 0, 0.9)},
                {tag: "unknown", mode: "invalid", weights: Qt.vector4d(0, 0, 0, 0)}
            ]
        }

        function test_adaptationWeights(data) {
            const frost = createTemporaryObject(frostComponent, root, {
                adaptiveMode: data.mode, adaptiveEdgeStrength: 0.4, adaptiveShadowStrength: 0.5,
                adaptiveVibrancyStrength: 0.7, adaptiveEdgeShadowStrength: 0.6, adaptiveDarkenStrength: 0.9
            })
            verify(frost !== null)
            const weights = frost.adaptationWeights()
            fuzzyCompare(weights.x, data.weights.x, 0.000001)
            fuzzyCompare(weights.y, data.weights.y, 0.000001)
            fuzzyCompare(weights.z, data.weights.z, 0.000001)
            fuzzyCompare(weights.w, data.weights.w, 0.000001)
        }

        function test_edgeSampleStep_data() {
            return [
                {tag: "non-square crop", width: 320, height: 160, x: 1 / 320, y: 1 / 160},
                {tag: "resized crop", width: 160, height: 80, x: 1 / 160, y: 1 / 80},
                {tag: "empty crop", width: 0, height: 0, x: 0, y: 0}
            ]
        }

        function test_edgeSampleStep(data) {
            const frost = createTemporaryObject(frostComponent, root)
            verify(frost !== null)
            const step = frost.edgeSampleStep(data.width, data.height)
            fuzzyCompare(step.x, data.x, 0.000001)
            fuzzyCompare(step.y, data.y, 0.000001)
        }

        function test_innerEdgeCoverage() {
            // The offscreen software backend cannot run the fragment shader.
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")

            const frost = createTemporaryObject(frostComponent, root, {
                text: "O", fontPixelSize: 120, x: 24, y: 24
            })
            verify(frost !== null)
            verify(frost.materialActive)
            verify(waitForRendering(frost))
            const frame = grabImage(root)
            const y = Math.floor((frost.y + frost.height / 2) * frame.height / root.height)
            // Scan across both sides of O: two narrow bright rims per stroke,
            // unaltered 25% fill between them, and no spill into the counter.
            let strokes = []
            let stroke = []
            for (let x = 0; x < frame.width; ++x) {
                const value = frame.red(x, y)
                if (value > 0) {
                    stroke.push(value)
                } else if (stroke.length > 0) {
                    strokes.push(stroke)
                    stroke = []
                }
            }
            compare(strokes.length, 2)
            for (const run of strokes) {
                verify(run.length > 6)
                fuzzyCompare(run[Math.floor(run.length / 2)], 64, 1)
                verify(Math.max(...run.slice(0, 3)) > 72)
                verify(Math.max(...run.slice(-3)) > 72)
            }
        }

        function scanAcrossGlyph(frost) {
            verify(waitForRendering(frost))
            const image = grabImage(root)
            const y = Math.floor((frost.y + frost.height / 2) * image.height / root.height)
            const pixels = []
            for (let x = 0; x < image.width; ++x)
                pixels.push(image.red(x, y))
            return pixels
        }

        function test_plainFillAndDownwardShadow() {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")
            const scenery = createTemporaryObject(flatBackdrop, root, { color: "#808080" })
            const frost = createTemporaryObject(frostComponent, root, { scenery, text: "O", fontPixelSize: 120,
                x: 24, y: 24, glassEnabled: false, frostOpacity: 0.60, dropShadowEnabled: true,
                shadowRadius: 3, shadowOffsetY: 2, shadowOpacity: 0 })
            fuzzyCompare(Math.max(...scanAcrossGlyph(frost)), 204, 1)
            const plain = grabImage(root)
            frost.shadowOpacity = 0.60
            fuzzyCompare(Math.max(...scanAcrossGlyph(frost)), 204, 1)
            const withShadow = grabImage(root)
            let top = plain.height, bottom = -1
            const bands = Array(plain.height).fill(0)
            for (let y = 0; y < plain.height; ++y) {
                for (let x = 0; x < plain.width; ++x) {
                    const value = plain.red(x, y)
                    if (value > 128) {
                        top = Math.min(top, y)
                        bottom = Math.max(bottom, y)
                    } else {
                        bands[y] += Math.max(0, value - withShadow.red(x, y))
                    }
                }
            }
            const sum = (total, value) => total + value
            const below = bands.slice(bottom + 1).reduce(sum, 0)
            const above = bands.slice(0, top).reduce(sum, 0)
            verify(below > 0)
            verify(below > 2 * above)
        }

        function test_dropShadowAdaptation() {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")
            const scenery = createTemporaryObject(flatBackdrop, root, { color: "#dddddd" })
            const frost = createTemporaryObject(frostComponent, root, { scenery, text: "O", fontPixelSize: 120,
                x: 24, y: 24, dropShadowEnabled: true, shadowRadius: 3, shadowOffsetY: 2,
                adaptiveShadowStrength: 1 })
            const brightFixed = scanAcrossGlyph(frost)
            verify(Math.min(...brightFixed) < brightFixed[0] - 15)
            frost.adaptiveMode = "shadow"
            compare(scanAcrossGlyph(frost), brightFixed)
            scenery.color = "#263447"
            const darkAdaptive = scanAcrossGlyph(frost)
            frost.adaptiveMode = "off"
            const darkFixed = scanAcrossGlyph(frost)
            verify(Math.min(...darkFixed) < darkFixed[0] - 5)
            frost.shadowOpacity = 0
            compare(scanAcrossGlyph(frost), darkAdaptive)
        }

        function test_dateReturnsAfterSwitchingMaterials() {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")
            const dateText = "OOOOOO"
            const frost = createTemporaryObject(frostComponent, root, {
                text: "O", dateText, fontPixelSize: 120, dateFontPixelSize: 48, x: 24, y: 24
            })
            // The date is wider than the clock. Its right side is outside both
            // placements of the clock and must repaint when the date returns.
            const date = findChild(frost, "frostedDate")
            verify(date !== null)
            const corner = date.mapToItem(root, date.width * 0.75, 0)
            const hasDateInk = () => {
                const frame = grabImage(root)
                const x = Math.floor(corner.x * frame.width / root.width)
                const y = Math.floor(corner.y * frame.height / root.height)
                for (let row = y; row < y + 50 * frame.height / root.height; ++row) {
                    for (let col = x; col < x + 30 * frame.width / root.width; ++col) {
                        if (frame.red(col, row) > 0)
                            return true
                    }
                }
                return false
            }
            tryVerify(hasDateInk)
            frost.glassEnabled = false
            frost.dropShadowEnabled = true
            frost.dateText = ""
            tryVerify(() => !hasDateInk())
            frost.glassEnabled = true
            frost.dropShadowEnabled = false
            frost.dateText = dateText
            tryVerify(hasDateInk)
        }

        function test_adaptiveMaterial_data() {
            return [
                {tag: "no scenery", gray: -1, result: "same"},
                {tag: "dark scenery", gray: 0.16, result: "same"},
                {tag: "bright scenery", gray: 0.70, result: "darker"}
            ]
        }

        function test_adaptiveMaterial(data) {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")

            const scenery = data.gray < 0 ? null : createTemporaryObject(flatBackdrop, root, {
                color: Qt.rgba(data.gray, data.gray, data.gray, 1)
            })
            const frost = createTemporaryObject(frostComponent, root, {
                scenery: scenery, text: "O", fontPixelSize: 120, x: 24, y: 24
            })
            const original = scanAcrossGlyph(frost)
            frost.adaptiveDarkenStrength = 1
            frost.adaptiveMode = "darken-fill"
            const adapted = scanAcrossGlyph(frost)
            if (data.result === "same") {
                compare(adapted, original)
                return
            }

            // Find the first stroke in the adapted glyph; its outline should be
            // darker than its own fill, which should be darker than the backdrop.
            const ambient = original[0]
            const start = adapted.findIndex(value => value < ambient - 2)
            verify(start > 0)
            const end = adapted.findIndex((value, x) => x > start && value === ambient)
            verify(end > start + 6)
            const center = Math.floor((start + end) / 2)
            verify(original[center] > ambient)
            verify(adapted[center] < ambient)
            const darkening = original[center] - adapted[center]
            verify(darkening >= 60, `expected at least 60/255 less red in the fill, got ${darkening}/255`)
            verify(Math.min(...adapted.slice(start, start + 3)) < adapted[center])

            frost.adaptivePivot = 1
            const raisedPivot = scanAcrossGlyph(frost)
            verify(raisedPivot[center] > adapted[center])
            frost.adaptiveDarkenStrength = 0
            compare(scanAcrossGlyph(frost), original)
        }

        function test_adaptiveContrastZones_data() {
            return [
                {tag: "edge", mode: "edge", rim: true, halo: false, fill: false},
                {tag: "shadow", mode: "shadow", rim: false, halo: true, fill: false},
                {tag: "vibrancy", mode: "vibrancy", rim: false, halo: false, fill: true},
                {tag: "edge and shadow", mode: "edge-shadow", rim: true, halo: true, fill: false}
            ]
        }

        function test_adaptiveContrastZones(data) {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")

            const scenery = createTemporaryObject(flatBackdrop, root, { color: "#d1c2ab" })
            const frost = createTemporaryObject(frostComponent, root, {
                scenery: scenery, text: "O", fontPixelSize: 120, x: 24, y: 24,
                frostBlurRadius: 0 // The shadow must fit its crop even without backdrop blur.
            })
            const off = scanAcrossGlyph(frost)
            const ambient = off[0]
            const first = off.findIndex(value => value > ambient)
            const end = off.findIndex((value, x) => x > first && value === ambient)
            verify(first > 12 && end > first + 6)
            const middle = Math.floor((first + end) / 2)
            frost.adaptiveMode = data.mode
            const adapted = scanAcrossGlyph(frost)

            compare(adapted[middle] < off[middle] - 5, data.fill)
            if (data.fill) {
                const image = grabImage(root)
                const y = Math.floor((frost.y + frost.height / 2) * image.height / root.height)
                const red = image.red(middle, y)
                const green = image.green(middle, y)
                const blue = image.blue(middle, y)
                verify(red > green && green > blue)
                verify(red - blue > image.red(0, y) - image.blue(0, y))
                verify((red + blue) / 2 >= 0.52 * 255)
            } else {
                compare(adapted[middle], off[middle])
            }
            // The rim and the extent of the halo are in logical pixels. Near
            // the contour the first device pixel can have very little ink.
            const dpr = root.Screen.devicePixelRatio
            const px = logical => Math.round(logical * dpr)
            if (data.rim) {
                const darkRim = adapted.slice(first, first + px(2)).filter(value => value < ambient - 5)
                verify(darkRim.length >= px(1))
            } else if (!data.fill) {
                compare(adapted[first + 1], off[first + 1])
            }
            if (data.halo) {
                verify(adapted[first - px(2)] < adapted[first - px(5)])
                verify(adapted[first - px(5)] < ambient)
            } else {
                compare(adapted.slice(0, first), off.slice(0, first))
            }
            compare(adapted[first - px(13)], ambient)

            scenery.color = "#263447"
            const darkAdapted = scanAcrossGlyph(frost)
            frost.adaptiveMode = "off"
            compare(darkAdapted, scanAcrossGlyph(frost))
        }

        function test_tintPreservesPigmentHue() {
            const frost = createTemporaryObject(frostComponent, root)
            verify(frost !== null)
            compare(Qt.alpha(frost.tintColor, 1), frost.frostPigment)
            compare(Qt.alpha(frost.fallbackColor, 1), frost.frostPigment)
            frost.tintShadeFactor = 1.40
            const shade = frost.shadeTint(Qt.alpha(frost.frostPigment, frost.frostOpacity))
            verify(shade.b < frost.frostPigment.b)
            fuzzyCompare(shade.a, 0.25, 0.001)
            fuzzyCompare(shade.r / shade.b, frost.frostPigment.r / frost.frostPigment.b, 0.01)
            fuzzyCompare(shade.g / shade.b, frost.frostPigment.g / frost.frostPigment.b, 0.01)
            compare(frost.fallbackColor, shade)
        }

        function test_sharedCropAndSolidFallback() {
            const frost = createTemporaryObject(frostComponent, root, {
                x: 20, y: 25, dateText: "Thursday, December 3", dateFontPixelSize: 14,
                fontPixelSize: 38, lineSpacing: 6, fallbackColor: "#33746592"
            })
            verify(frost !== null)
            const date = findChild(frost, "frostedDate")
            const clock = findChild(frost, "frostedClock")
            const source = findChild(frost, "frostedBackdropSample")
            verify(date !== null && clock !== null && source !== null)
            const glyphColor = frost.materialActive ? Qt.rgba(1, 1, 1, 1) : frost.fallbackColor
            compare(date.color, glyphColor)
            compare(clock.color, glyphColor)
            if (frost.materialActive) {
                const material = findChild(frost, "frostedMaterial")
                verify(material !== null)
                compare(material.tint, frost.fallbackColor)
                compare(material.hasScenery, 0)
            }
            verify(!source.live)
            verify(!frost.blurActive)
            compare(source.sourceRect, Qt.rect(0, 0, 0, 0))
            compare(date.y + date.height + frost.lineSpacing, clock.y)
            // Qt snaps each horizontalCenter anchor to the pixel grid independently.
            fuzzyCompare(date.x + date.width / 2, clock.x + clock.width / 2, 1)
            frost.scenery = sceneryItem
            verify(source.live)
            verify(frost.blurActive)
            compare(source.sourceItem, sceneryItem)
            compare(source.sourceRect, Qt.rect(frost.x - frost.padding, frost.y - frost.padding,
                frost.width + 2 * frost.padding, frost.height + 2 * frost.padding))
            frost.x += 17
            compare(source.sourceRect.x, frost.x - frost.padding)
            frost.dateText = ""
            tryCompare(clock, "y", 0)
            fuzzyCompare(source.sourceRect.height, clock.height + 2 * frost.padding, 0.001)
            frost.blurRadius = 0
            verify(source.live)
            verify(!frost.blurActive)
            frost.scenery = null
            verify(!source.live)
            compare(source.sourceItem, null)
            compare(clock.color, glyphColor)
        }
    }
}
