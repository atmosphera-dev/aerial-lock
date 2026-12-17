pragma ComponentBehavior: Bound
import QtQuick
import AerialLock.Services as Services
import "DetailsPlacement.js" as Placement

// One slot above the theme. A theme opts in with detailsOccupied; an older
// custom theme can continue to own its own VideoDetails with no extra layer.
Item {
    id: root
    objectName: "detailsLayer"

    required property Services.LockContext context
    property var theme: null
    property bool showingVideoOrStill: context?.video.hasVideo ?? false

    readonly property var reservations: theme?.detailsOccupied ?? null
    readonly property var centerAnchor: theme?.detailsCenterAnchor ?? null
    readonly property var style: theme?.detailsStyle ?? ({})
    readonly property real pixelSize: Math.max(12, style.pixelSize ?? 14)
    readonly property real padding: Math.ceil(pixelSize / 2)
    readonly property var surface: ({width, height, inset: Math.ceil(pixelSize), gap: padding})
    readonly property var blocks: context ? Placement.detailsBlocks({
        enabled: reservations !== null && context.details.enabled && showingVideoOrStill,
        name: {show: context.details.showName && !!context.video.name, position: context.details.namePosition},
        caption: {show: context.details.showCaptions && !!context.poi.text, position: context.details.captionPosition}
    }) : []
    readonly property var reserved: occupiedRects()

    // The list of transforms is not bindable. Discover its stable membership
    // outside the geometry binding, then observe the transforms' live values.
    property var reservationTracks: []
    onReservationsChanged: refreshTracks()
    Component.onCompleted: refreshTracks()

    function refreshTracks(): void {
        const tracks = []
        const items = reservations ?? []
        for (let i = 0; i < items.length; ++i) {
            const item = items[i]
            if (!item) continue
            const nodes = []
            const transforms = []
            for (let node = item; node && node !== root.parent; node = node.parent) {
                nodes.push(node)
                const list = node.transform
                for (let j = 0; j < list.length; ++j) transforms.push(list[j])
            }
            tracks.push({item, nodes, transforms})
        }
        reservationTracks = tracks
    }

    function finiteTransform(transform): bool {
        if (transform instanceof Translate)
            return Number.isFinite(transform.x) && Number.isFinite(transform.y)
        if (transform instanceof Scale)
            return [transform.origin.x, transform.origin.y, transform.xScale, transform.yScale, transform.zScale].every(Number.isFinite)
        if (transform instanceof Rotation)
            return [transform.origin.x, transform.origin.y, transform.axis.x, transform.axis.y, transform.axis.z, transform.angle].every(Number.isFinite)
        if (transform instanceof Matrix4x4) {
            const m = transform.matrix
            return [m.m11, m.m12, m.m13, m.m14, m.m21, m.m22, m.m23, m.m24,
                m.m31, m.m32, m.m33, m.m34, m.m41, m.m42, m.m43, m.m44].every(Number.isFinite)
        }
        return true
    }

    function occupiedRects(): var {
        const rects = []
        if (!blocks.length)
            return rects
        for (const track of reservationTracks) {
            const rect = mappedRect(track)
            if (rect) rects.push(rect)
        }
        return rects
    }

    function mappedRect(track: var): var {
        const item = track?.item
        if (!item || !item.visible || !(item.width > 0 && item.height > 0))
            return null
        // mapToItem isn't a live binding by itself. Track the full geometry
        // chain, including auth shakes and Clockwork's orbital scale.
        if (!track.nodes.every(node => node && [node.x, node.y, node.width, node.height,
            node.scale, node.rotation, node.transformOrigin].every(Number.isFinite))
            || !track.transforms.every(transform => transform && root.finiteTransform(transform))) return null
        return item.mapToItem(root, 0, 0, item.width, item.height)
    }

    function mappedAnchor(anchor: var): var {
        // Both items of the theme's optional anchor are reservations.
        if (!anchor) return null
        const edge = mappedRect(reservationTracks.find(track => track.item === anchor.item))
        const width = mappedRect(reservationTracks.find(track => track.item === anchor.widthItem))
        return edge && width ? {x: edge.x, y: edge.y, height: edge.height, widthX: width.x, width: width.width} : null
    }

    PositionedDetails {
        id: primary
        objectName: "detailsViewport"
        block: root.blocks[0] ?? null
        occupied: root.reserved
    }

    PositionedDetails {
        objectName: "detailsViewportSecondary"
        block: root.blocks[1] ?? null
        occupied: primary.visible ? root.reserved.concat(primary.viewportRect) : root.reserved
    }

    component PositionedDetails: Flickable {
        id: viewport
        required property var block
        required property var occupied
        readonly property string placement: block?.position ?? "bottom-left"
        readonly property var anchor: block && placement === "center" ? root.centerAnchor : null
        readonly property var anchorRect: root.mappedAnchor(anchor)
        readonly property var anchorZone: anchorRect ? placeAtAnchor(Infinity) : null
        readonly property real minLineHeight: Math.ceil(lineMetrics.height) + root.padding * 2
        readonly property bool useAnchor: Placement.fitsAnchoredDetails(anchorZone, minLineHeight, root.padding)
        readonly property bool flushLeft: useAnchor && anchor.align === "left"
        readonly property var zone: useAnchor ? anchorZone : Placement.detailsZone(root.surface, occupied, placement, blockSize())
        readonly property var viewportRect: useAnchor ? placeAtAnchor(contentHeight)
            : Placement.placeDetails(root.surface, zone, placement, contentHeight)
        readonly property bool overflowing: visible && contentHeight > height

        function placeAtAnchor(height: real): var {
            return Placement.anchoredDetails(anchorRect, anchor.side, anchor.align, height, root.surface, occupied)
        }

        function blockSize(): var {
            if (!block || !details.hasContent) return {width: 0, height: 0}
            const preferred = Math.min(Math.ceil(details.naturalWidth), root.pixelSize * 36) + root.padding * 2
            return {width: preferred, minWidth: Math.min(preferred, root.pixelSize * 12 + root.padding * 2), minLineHeight,
                height: root.pixelSize * (details.clipName && details.caption ? 3.6 : 2.4) + root.padding * 2}
        }

        function resetScroll(): void {
            cancelFlick()
            contentY = 0
        }

        x: viewportRect.x
        y: viewportRect.y
        width: viewportRect.width
        height: viewportRect.height
        visible: !!block && details.hasContent && zone.width > 0 && zone.height > 0
        focus: false
        focusPolicy: Qt.NoFocus
        interactive: overflowing
        flickableDirection: Flickable.VerticalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        contentWidth: width
        contentHeight: Math.ceil(details.implicitHeight) + root.padding * 2
        onOverflowingChanged: if (!overflowing) resetScroll()

        FontMetrics {
            id: lineMetrics
            font.family: details.family
            font.pixelSize: details.pixelSize
            font.weight: details.clipName ? Font.DemiBold : Font.Normal
        }

        VideoDetails {
            id: details
            context: root.context
            includeSource: false
            includeName: viewport.block?.name ?? false
            includeCaption: viewport.block?.caption ?? false
            // A left anchor defines the text edge, not a padded outer edge.
            // Keep the existing wrap width and the trailing room for scrolling.
            anchors.left: parent.left
            anchors.leftMargin: viewport.flushLeft ? 0 : root.padding
            y: root.padding
            width: Math.max(0, viewport.width - root.padding * 2)
            LayoutMirroring.enabled: false
            alignment: viewport.flushLeft ? Text.AlignLeft
                : viewport.placement === "center" ? Text.AlignHCenter
                : viewport.placement === "top-right" || viewport.placement === "bottom-right" ? Text.AlignRight : Text.AlignLeft
            pixelSize: root.pixelSize
            family: root.style.family ?? "sans-serif"
            ink: root.style.ink ?? "white"
            shadowStyle: root.style.shadowStyle ?? Text.Raised
            shadowColor: root.style.shadowColor ?? "#a0000000"
            onClipNameChanged: viewport.resetScroll()
            onCaptionChanged: viewport.resetScroll()
        }

        // Parent to the viewport rather than its scrolling contentItem.
        Rectangle {
            parent: viewport
            anchors.fill: parent
            z: -1
            visible: viewport.overflowing
            color: root.style.overflowFill ?? "#e51c2025"
            radius: root.padding
        }

        Rectangle {
            parent: viewport
            anchors.right: parent.right
            anchors.rightMargin: (root.padding - width) / 2
            y: inset + viewport.visibleArea.yPosition * track
            readonly property real inset: Math.min(root.padding, viewport.height / 4)
            readonly property real track: Math.max(0, viewport.height - inset * 2)
            height: viewport.visibleArea.heightRatio * track
            width: 2
            radius: width / 2
            color: details.ink
            opacity: 0.65
            visible: viewport.overflowing
        }
    }
}
