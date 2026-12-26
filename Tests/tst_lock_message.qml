import QtQuick
import QtTest
import "../Services" as Services
import "../Modules/Lock" as LockModule

Item {
    id: root
    width: 1280
    height: 800

    Component { id: contextComponent; Services.LockContext { clockActive: false } }
    Component {
        id: messageComponent
        LockModule.LockMessage { maximumWidth: 240; font.pixelSize: 16 }
    }
    Component { id: literalTextComponent; Text { textFormat: Text.PlainText } }
    Component { id: fallbackComponent; LockModule.LockContent { width: 1280; height: 800 } }

    TestCase {
        name: "LockMessage"
        when: windowShown
        property var ctx
        property var consumer

        function init() {
            ctx = contextComponent.createObject(root)
            consumer = null
        }
        function cleanup() {
            if (consumer) consumer.destroy()
            wait(0)
            ctx.destroy()
            wait(0)
        }
        function test_modes_data() {
            return ["off", "always", "with-field", "typing", "after-failure"].map(show => ({tag: show, show}))
        }
        function test_modes(data) {
            ctx.message.text = "Contact\nOwner"
            ctx.message.show = data.show
            consumer = messageComponent.createObject(root, {context: ctx, fieldVisible: false})
            verify(consumer !== null)
            compare(consumer.visible, data.show !== "off")
            compare(consumer.opacity, data.show === "always" ? 1 : 0)
            const height = consumer.height
            const width = consumer.width
            consumer.fieldVisible = true
            ctx.auth.input._publish("sample", 6, 6)
            ctx.auth.passwordRejected = true
            tryCompare(consumer, "opacity", data.show === "off" ? 0 : 1)
            compare(consumer.height, height)
            compare(consumer.width, width)
            compare(consumer.Accessible.ignored, data.show === "off")
            ctx.auth.input._publish("", 0, 0)
            if (data.show === "typing") {
                tryCompare(consumer, "opacity", 0)
                ctx.auth.input.compositionActive = true
                tryCompare(consumer, "opacity", 1)
            }
        }
        function test_text_clamps_and_stays_literal_data() {
            return [
                {tag: "wrapped", text: "A long instruction for the owner. ".repeat(80).trim()},
                {tag: "explicit", text: "One\nTwo\nThree\nFour\nFive\nSix"},
                {tag: "markup", text: "<b>Contact</b> &amp; <i>Owner</i>"}
            ]
        }
        function test_text_clamps_and_stays_literal(data) {
            ctx.message.text = data.text + " \n\n"
            consumer = messageComponent.createObject(root, {context: ctx})
            verify(consumer !== null)
            tryCompare(consumer, "text", data.text)
            compare(consumer.textFormat, Text.PlainText)
            compare(consumer.maximumLineCount, 4)
            compare(consumer.elide, Text.ElideRight)
            verify(consumer.width <= 240)
            if (data.tag !== "markup") {
                tryCompare(consumer, "lineCount", 4)
                verify(consumer.truncated)
            } else {
                const literal = createTemporaryObject(literalTextComponent, root, {
                    text: data.text, font: consumer.font, width: consumer.width,
                    wrapMode: consumer.wrapMode, elide: consumer.elide,
                    maximumLineCount: consumer.maximumLineCount
                })
                verify(literal !== null)
                tryCompare(consumer, "contentWidth", literal.contentWidth)
                compare(consumer.contentHeight, literal.contentHeight)
            }
        }
        function test_fallback_reservation() {
            consumer = fallbackComponent.createObject(root, {context: ctx})
            verify(consumer !== null)
            const message = findChild(consumer, "lockMessage")
            const field = findChild(consumer, "authField")
            verify(message !== null && field !== null)
            verify(!message.visible)
            verify(waitForPolish(root.Window.window))
            const empty = field.mapToItem(consumer, 0, 0)
            ctx.message.text = "Contact\nOwner"
            ctx.message.show = "after-failure"
            tryCompare(message, "visible", true)
            verify(waitForPolish(root.Window.window))
            const reserved = field.mapToItem(consumer, 0, 0)
            compare(message.opacity, 0)
            ctx.auth.passwordRejected = true
            tryCompare(message, "opacity", 1)
            compare(field.mapToItem(consumer, 0, 0), reserved)
            verify(message.mapToItem(consumer, 0, 0).y >= reserved.y + field.height)
            ctx.message.text = " \n"
            tryCompare(message, "visible", false)
            verify(waitForPolish(root.Window.window))
            tryCompare(field, "height", ctx.panel.fieldHeight)
            compare(field.mapToItem(consumer, 0, 0), empty)
        }
    }
}
