import QtQuick
import QtTest
import Quickshell as QS
import "../Services" as Services
import "../Modules/Lock" as LockModule

Item {
    id: root
    width: 640
    height: 480
    readonly property var shell: QS.Quickshell

    Component {
        id: contextComponent
        Services.LockContext {}
    }

    Component {
        id: hostComponent
        LockModule.ThemeHost {
            width: 640
            height: 480
            // Keep the fallback editor from claiming our synthetic writer.
            visible: false
            configDir: "/profile"
            effectiveTheme: "Enfield.qml"
            localFileUrl: path => { throw new Error("URL conversion is outside the handoff fixture") }
            logger: Services.Logger
            promptGraceClock: Timer { interval: 60000 }
        }
    }

    Component {
        id: spyComponent
        SignalSpy {}
    }

    Component {
        id: sceneryComponent
        Item {}
    }

    Component {
        id: manualClockComponent
        Timer { interval: 60000 }
    }

    TestCase {
        name: "ThemeHostEpisodeSelection"
        when: windowShown

        function test_probe_path_data() {
            return [
                {tag: "bundled-name", name: "Enfield.qml", path: "/profile/themes/Enfield.qml"},
                {tag: "user-only-name", name: "Custom.qml", path: "/profile/themes/Custom.qml"}
            ]
        }

        function test_probe_path(data) {
            failOnWarning(/.*/)
            const ctx = contextComponent.createObject(root) as Services.LockContext
            const host = hostComponent.createObject(root, {context: ctx, effectiveTheme: data.name}) as LockModule.ThemeHost
            try {
                root.shell.testFilePaths = []
                host.allowLoading = true
                compare(host.activeThemePath, data.path)
                compare(root.shell.testFilePaths, [data.path])
                const secondOutput = createTemporaryObject(sceneryComponent, root)
                host.attachTo(root, null)
                host.attachTo(secondOutput, null)
                compare(host.activeThemePath, data.path)
                compare(root.shell.testFilePaths, [data.path])
            } finally {
                host.destroy()
                wait(0)
                ctx.destroy()
                root.shell.testFilePaths = null
                wait(0)
            }
        }
    }

    TestCase {
        name: "ThemeHostFirstFrame"
        when: windowShown

        function test_prompt_presentation_data() {
            return [{tag: "ready"}, {tag: "expired"}, {tag: "error"}]
        }

        function test_prompt_presentation(data) {
            failOnWarning(/.*/)
            const ctx = contextComponent.createObject(root) as Services.LockContext
            const clock = manualClockComponent.createObject(root) as Timer
            const host = hostComponent.createObject(root, {context: ctx, visible: true}) as LockModule.ThemeHost
            try {
                const status = findChild(host, "statusText")
                verify(status)
                verify(!status.visible, "the first frame must not show the built-in prompt")
                host.promptGraceClock = clock
                const shown = createTemporaryObject(spyComponent, root,
                    {target: status, signalName: "visibleChanged"})
                const ready = createTemporaryObject(spyComponent, root,
                    {target: host, signalName: "ready"})
                const lifecycle = findChild(host, "themeLifecycle")
                const loader = findChild(host, "themeCandidateLoader")

                verify(!clock.running, "the clock waits for compositor confirmation")
                lifecycle.phase = "candidate" // bypass filesystem I/O, not Loader/handoff
                host.allowLoading = true
                verify(clock.running)
                verify(!status.visible)
                switch (data.tag) {
                case "ready":
                    loader.setSource(Qt.resolvedUrl("fixtures/HandoffAuthTheme.qml"), {context: ctx})
                    tryCompare(host, "settled", true)
                    verify(loader.visible)
                    compare(ctx.auth.input.activeWriter, loader.item.authWriterToken)
                    verify(!clock.running)
                    clock.triggered() // stale timeout cannot replace the winner
                    compare(shown.count, 0)
                    break
                case "expired":
                    ignoreWarning(/ThemeHost: theme .* failed: loading deadline reached - using built-in panel/)
                    clock.triggered()
                    verify(status.visible)
                    verify(!loader.active)
                    compare(shown.count, 1)
                    break
                case "error":
                    ignoreWarning(/ThemeHost: theme .* failed: test load error - using built-in panel/)
                    host.failSelected("test load error")
                    verify(status.visible, "known failure must not wait for the clock")
                    verify(!clock.running)
                    compare(shown.count, 1)
                    break
                }
                compare(ready.count, 1)
            } finally {
                host.destroy()
                wait(0)
                ctx.destroy()
                clock.destroy()
                wait(0)
            }
        }
    }

    TestCase {
        name: "ThemeHostZeroOutput"
        when: windowShown

        function test_candidate_is_the_nominated_writer_without_initial_surface() {
            failOnWarning(/.*/)
            const ctx = contextComponent.createObject(root) as Services.LockContext
            const host = hostComponent.createObject(root, { context: ctx }) as LockModule.ThemeHost
            try {
                const lifecycle = findChild(host, "themeLifecycle")
                const loader = findChild(host, "themeCandidateLoader")
                lifecycle.phase = "candidate"
                host.allowLoading = true
                loader.setSource(Qt.resolvedUrl("fixtures/HandoffAuthTheme.qml"), { context: ctx })
                tryCompare(host, "settled", true)
                verify(!host.usingFallback)
                compare(ctx.auth.input.themeWriter, loader.item.authWriterToken,
                        "only the prepared candidate may own the theme draft")
                host.attachTo(root, null)
                host.visible = true
                const field = findChild(loader.item, "candidateAuthField")
                field.focusField()
                tryCompare(field, "hasActiveFocus", true)
                keyClick(Qt.Key_A)
                compare(ctx.auth.input.text, "a")
            } finally {
                host.destroy()
                wait(0)
                ctx.destroy()
                wait(0)
            }
        }
    }

    TestCase {
        name: "ThemeHostHandoff"
        when: windowShown

        property var ctx: null
        property var model: null
        property var host: null
        property var candidate: null
        property var candidateLoader: null
        property var fallbackSpy: null
        property var readySpy: null
        property int writer: -1

        function init() {
            ctx = contextComponent.createObject(root)
            model = ctx.auth.input
            writer = model.registerWriter()
            verify(model.claimWriter(writer))
            model.applyEdit(writer, model.revision, "synthetic-draft", 3, 1)
            host = createTemporaryObject(hostComponent, root, { "context": ctx })
            // The synthetic writer stands in for the outgoing fallback.
            // Its real, inactive AuthField must not compete for the claim.
            var fallbackField = findChild(host, "authField")
            verify(fallbackField !== null)
            fallbackField._releasedForHandoff = true
            fallbackSpy = createTemporaryObject(spyComponent, root,
                { "target": host, "signalName": "fallbackRequested" })
            readySpy = createTemporaryObject(spyComponent, root,
                { "target": host, "signalName": "ready" })
        }

        function cleanup() {
            // Keep the context alive until all consumer bindings are gone.
            host.destroy()
            wait(0)
            ctx.destroy()
            wait(0)
        }

        function loadCandidate(filename) {
            // Isolate the real Loader.onLoaded handoff path from config and
            // filesystem probing (covered by the nested-shell camera gate).
            var lifecycle = findChild(host, "themeLifecycle")
            var loader = findChild(host, "themeCandidateLoader")
            verify(lifecycle !== null)
            verify(loader !== null)
            candidateLoader = loader
            lifecycle.phase = "candidate"
            host.allowLoading = true
            loader.setSource(Qt.resolvedUrl("fixtures/" + (filename || "HandoffTheme.qml")), { "context": ctx })
            tryVerify(function () { return loader.item !== null }, 1000)
            candidate = loader.item
            tryVerify(function () { return model.handoffState !== "" }, 1000)
        }

        function expectClaimFailure() {
            ignoreWarning(/ThemeHost: theme .* failed: theme editor did not claim the shared draft - using built-in panel/)
        }

        function test_optional_backdrop_tracks_surface_attachment() {
            const first = createTemporaryObject(sceneryComponent, root)
            const second = createTemporaryObject(sceneryComponent, root)
            model.setActivity(writer, true, false)
            host.attachTo(root, first)
            loadCandidate("HandoffBackdropTheme.qml")
            compare(candidate.backdrop, first)
            host.attachTo(root, second)
            compare(candidate.backdrop, second)
            host.attachTo(null, null)
            compare(candidate.backdrop, null)
            host.attachTo(root, first)
            compare(candidate.backdrop, first)
            model.setActivity(writer, false, false)
            verify(model.releaseWriter(writer))
            verify(candidate.claim())
            verify(!host.usingFallback)
            compare(candidate.backdrop, first)
        }

        function test_composition_release_then_claim_promotes() {
            model.setActivity(writer, true, false)
            loadCandidate()
            compare(model.handoffState, "releasing")
            verify(!host.settled, "a candidate does not promote while composition is active")
            compare(fallbackSpy.count, 0)
            compare(readySpy.count, 0)
            compare(model.activeWriter, writer)
            verify(model.compositionActive)
            model.setActivity(writer, false, false)
            verify(model.releaseWriter(writer))
            compare(model.handoffState, "awaitingClaim")
            verify(candidate.claim())
            verify(host.settled)
            verify(!host.usingFallback)
            compare(model.activeWriter, candidate.writerToken)
            compare(candidate.draft, "synthetic-draft")
            compare(model.cursorPosition, 3)
            compare(model.anchorPosition, 1)
            compare(readySpy.count, 1)
            verify(!host.promptGraceClock.running)
        }

        function test_deferred_release_without_claim_times_out() {
            model.setActivity(writer, true, false)
            loadCandidate()
            verify(!host.settled)
            model.setActivity(writer, false, false)
            expectClaimFailure()
            verify(model.releaseWriter(writer))
            compare(model.handoffState, "awaitingClaim")
            verify(!host.settled, "release without a claim does not settle presentation")
            host.promptGraceClock.triggered()
            verify(host.settled)
            verify(host.usingFallback)
            compare(fallbackSpy.count, 1)
            compare(readySpy.count, 1)
            compare(model.handoffState, "")
            compare(model.text, "synthetic-draft")
            tryCompare(candidateLoader, "item", null)
            verify(!candidateLoader.active, "failed candidates must not keep incubating")
        }

        function test_immediate_awaiting_claim_times_out() {
            verify(model.releaseWriter(writer))
            expectClaimFailure()
            loadCandidate()
            compare(model.handoffState, "awaitingClaim")
            verify(!host.settled)
            host.promptGraceClock.triggered()
            verify(host.settled)
            verify(host.usingFallback)
            compare(fallbackSpy.count, 1)
            tryCompare(candidateLoader, "item", null)
            verify(!candidateLoader.active)
        }

        function test_pinned_fallback_releases_prepared_candidate() {
            model.setActivity(writer, true, false)
            loadCandidate()
            host.fallbackPinned = true
            verify(host.settled)
            verify(host.usingFallback)
            compare(model.handoffState, "")
            compare(model.text, "synthetic-draft")
            tryCompare(candidateLoader, "item", null)
            verify(!candidateLoader.active)
        }

        function test_deadline_releases_candidate_during_handoff() {
            model.setActivity(writer, true, false)
            loadCandidate()
            expectClaimFailure()
            host.promptGraceClock.triggered()
            verify(host.settled)
            verify(host.usingFallback)
            compare(model.handoffState, "")
            tryCompare(candidateLoader, "item", null)
            verify(!candidateLoader.active)
        }

        function test_unrelated_handoff_does_not_arm_host_grace() {
            // No candidate has prepared and this host owns no handoff.
            verify(model.releaseWriter(writer))
            var unrelated = model.registerWriter()
            model.requestHandoff(unrelated)
            compare(model.handoffState, "awaitingClaim")
            verify(!host.promptGraceClock.running)
            verify(!host.settled)
            compare(fallbackSpy.count, 0)
            model.abortHandoff()
        }
        function test_custom_theme_activation_selects_its_writer_data() {
            return [
                { tag: "cross-window", crossWindow: true },
                { tag: "same-window", crossWindow: false }
            ]
        }

        function test_custom_theme_activation_selects_its_writer(data) {
            // This fixture implements the writer contract without AuthField.
            model.setActivity(writer, true, false)
            loadCandidate()
            model.setActivity(writer, false, false)
            verify(model.releaseWriter(writer))
            verify(candidate.claim())
            var sink = model.registerWriter(false)
            model.transferFocus(sink)
            compare(model.activeWriter, sink)
            host.windowActive = false
            model.setWindowActive(sink, !data.crossWindow)
            model.setActivity(sink, true, false)
            var generation = model.generation
            host.visible = true
            host.windowActive = true
            if (!data.crossWindow) {
                wait(0)
                compare(model.activeWriter, sink, "same-window custom callback waits for composition")
                compare(model.generation, generation)
                model.setActivity(sink, false, false)
            } else {
                compare(model.activeWriter, candidate.writerToken, "cross-window custom writer activates immediately")
            }
            tryCompare(model, "activeWriter", candidate.writerToken)
            compare(model.text, "synthetic-draft")
            verify(!host.usingFallback)
        }
    }
}
