import QtQuick
import QtQuick.Window
import QtTest
import AerialLock.SettingsTest

TestCase {
    id: test
    name: "SettingsHarness"
    when: windowShown
    width: 320
    height: 200

    Component {
        id: windowFixture
        Window {
            width: 320
            height: 200
            property int keyCount: 0
            Item {
                anchors.fill: parent
                focus: true
                Keys.onPressed: event => { ++keyCount; event.accepted = true; }
            }
        }
    }
    Component { id: detachedFixture; Item {} }

    function cleanup() { verify(Harness.focusSurface(test)); }

    function test_focusSurfaceTargetsExactWindow() {
        const first = createTemporaryObject(windowFixture, test, {title: "Harness first", visible: true});
        const second = createTemporaryObject(windowFixture, test, {title: "Harness second", visible: true});
        verify(first && second);
        verify(Harness.focusSurface(first.contentItem));
        keyClick(Qt.Key_A);
        compare(first.keyCount, 1);
        compare(second.keyCount, 0);
        verify(Harness.focusSurface(second.contentItem));
        keyClick(Qt.Key_B);
        compare(first.keyCount, 1);
        compare(second.keyCount, 1);
        second.hide();
        verify(!Harness.focusSurface(second.contentItem, 0));
        verify(!Harness.focusSurface(null, 0));
        const detached = createTemporaryObject(detachedFixture, null);
        verify(detached);
        verify(!Harness.focusSurface(detached, 0));
    }

    function test_framebufferColorEqualRoundsExpectedOnly() {
        const expected = Qt.rgba(.06, .343, .74, .501);
        const sample = Qt.rgba(15 / 255, 87 / 255, 189 / 255, 128 / 255);
        verify(!Qt.colorEqual(sample, expected));
        verify(Harness.framebufferColorEqual(sample, expected));
        verify(!Harness.framebufferColorEqual(expected, expected), "readback must already be 8-bit");
        for (const wrong of [Qt.rgba(16 / 255, sample.g, sample.b, sample.a),
                            Qt.rgba(sample.r, 88 / 255, sample.b, sample.a),
                            Qt.rgba(sample.r, sample.g, 190 / 255, sample.a),
                            Qt.rgba(sample.r, sample.g, sample.b, 129 / 255)]) {
            verify(!Harness.framebufferColorEqual(wrong, expected), "one channel step must fail");
        }
    }

    function test_resizeSurfaceSettlesRequestedGeometry() {
        const window = createTemporaryObject(windowFixture, test, {title: "Harness resize", visible: true});
        verify(window);
        verify(Harness.focusSurface(window.contentItem));
        for (const size of [{width: 640, height: 480}, {width: 920, height: 760}]) {
            verify(Harness.resizeSurface(window.contentItem, size.width, size.height));
            compare(window.contentItem.width, size.width);
            compare(window.contentItem.height, size.height);
            compare(window.contentItem.children[0].width, size.width);
            compare(window.contentItem.children[0].height, size.height);
        }
        Harness.releaseSurface(window.contentItem);
    }
}
