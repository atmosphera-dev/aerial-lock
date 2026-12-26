import QtQuick
import "../../Services" as Services
import AerialLock.Lock as LockModule
import "MessageSample.js" as MessageSample

Services.LockContext {
    id: root
    property var fixture: ({})
    property var catalogue: []
    readonly property var messageSample: MessageSample.sampleState(root.fixture.message)

    function publishMessageSample(): void {
        const draft = root.messageSample.draft
        root.auth.input._publish(draft, draft.length, draft.length)
    }
    onMessageSampleChanged: publishMessageSample()
    Component.onCompleted: publishMessageSample()

    _clockTimer.running: false
    // LockContext exposes QtObject aliases whose dynamic members cannot be
    // initialized as grouped properties. These targets stay fixed for life.
    readonly property list<Binding> _projection: [
        Binding { target: root.clock; property: "animate"; value: false },
        Binding { target: root.clock; property: "now"; value: root.fixture.clock?.now ?? new Date(0) },
        Binding { target: root.clock; property: "use12Hour"; value: root.fixture.clock?.use12Hour ?? false },
        Binding { target: root.clock; property: "hours"; value: root.fixture.clock?.hours ?? "" },
        Binding { target: root.clock; property: "minutes"; value: root.fixture.clock?.minutes ?? "" },
        Binding { target: root.clock; property: "meridiem"; value: root.fixture.clock?.meridiem ?? "" },
        Binding { target: root.clock; property: "timeText"; value: root.fixture.clock?.timeText ?? "" },
        Binding { target: root.clock; property: "longDate"; value: root.fixture.clock?.longDate ?? "" },
        Binding { target: root.clock; property: "monthDay"; value: root.fixture.clock?.monthDay ?? "" },
        Binding { target: root.clock; property: "weekday"; value: root.fixture.clock?.weekday ?? "" },
        Binding { target: root.clock; property: "fontFamily"; value: LockModule.ClockFontLogic.resolve(root.fixture.clockFonts ?? ({}), root.fixture.theme ?? "", root.catalogue) },
        Binding { target: root.clock; property: "fontCatalogue"; value: root.catalogue },
        Binding { target: root.session; property: "loginName"; value: root.fixture.loginName ?? "Alex" },
        Binding { target: root.power; property: "enabled"; value: root.fixture.powerEnabled ?? false },
        Binding { target: root.power; property: "canReboot"; value: root.fixture.powerEnabled ?? false },
        Binding { target: root.power; property: "canPowerOff"; value: root.fixture.powerEnabled ?? false },
        Binding { target: root.power; property: "canSuspend"; value: root.fixture.powerEnabled ?? false },
        Binding { target: root.video; property: "hasVideo"; value: root.fixture.hasVideo ?? false },
        Binding { target: root.video; property: "name"; value: root.fixture.clipName ?? "" },
        Binding { target: root.video; property: "sourceName"; value: root.fixture.sourceName ?? "" },
        Binding { target: root.message; property: "text"; value: root.fixture.message?.text ?? "" },
        Binding { target: root.message; property: "show"; value: root.fixture.message?.show ?? "always" },
        Binding { target: root.auth; property: "passwordRejected"; value: root.messageSample.passwordRejected },
        Binding { target: root.auth; property: "isError"; value: root.messageSample.passwordRejected },
        Binding { target: root.auth; property: "status"; value: root.messageSample.passwordRejected ? root.labels.authFailed : "" },
        Binding { target: root.details; property: "enabled"; value: root.fixture.details?.enabled ?? true },
        Binding { target: root.details; property: "showName"; value: root.fixture.details?.name?.show ?? true },
        Binding { target: root.details; property: "showCaptions"; value: root.fixture.details?.caption?.show ?? true },
        Binding { target: root.details; property: "showSource"; value: root.fixture.details?.source ?? false },
        Binding { target: root.details; property: "namePosition"; value: root.fixture.details?.name?.position ?? "bottom-left" },
        Binding { target: root.details; property: "captionPosition"; value: root.fixture.details?.caption?.position ?? "bottom-left" },
        Binding { target: root.poi; property: "text"; value: root.fixture.poi?.text ?? "" }
    ]
}
