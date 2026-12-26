# Theming

Aerial's lock surface is a full-surface QML theme. Six ship in the bundle;
users may drop their own into `~/.config/aerial-lock/themes/`.

## Selecting a theme

```json
{ "theme": "Macintosh.qml" }
```

The `theme` config key is a **plain QML filename** — not a path or URL.
Lookup order:

1. `~/.config/aerial-lock/themes/<name>` (or `$XDG_CONFIG_HOME/...`) — user
2. `/usr/share/aerial-lock/Themes/<name>` (the bundle)

A user file with the same name wins over the bundled one. A broken user
override does **not** fall through to the bundled same-name file; the
built-in panel is shown and the log names the path and reason. The setting
is read **once per lock**: no live theme replacement, and editing files
mid-lock can never reload away a partially entered response (the shell's
`watchFiles` is off).

With `"randomTheme": true`, Aerial draws uniformly from installed built-in
themes and user theme files. A same-name user copy takes the built-in's place
in the draw, not an extra slot. All outputs and normal locker retries use
the chosen name as long as it is still available. A broken theme falls back
to the built-in panel, just as in fixed mode. The saved fixed theme and
per-theme clock font preferences remain intact.

The lock first shows its opaque background. After the compositor confirms
coverage, the theme has 10 seconds to load and prepare its editor. A known failure
or an expired grace period shows the built-in panel for the rest of that lock.
The editor that appears takes over the shared draft from the surface's invisible
input sink without restarting PAM. The sink keeps in-progress IME composition
until it finishes naturally.
Hidden candidates must not force focus or perform other global actions.

Bundled themes:

| Theme | Look | Topic preference |
|---|---|---|
| `Macintosh.qml` (default) | Centered date + large frosted clock top; name/field bottom, over video | none |
| `Windows7.qml` | Faithful qylock `windows_7` adaptation: centered glass-framed square avatar, field + attached arrow, clock and power footer | none |
| `MaterialYou.qml` | qylock `material-you` light-variant composition: stacked clock + date pill, QUICK SETTINGS grid, notification-style auth card. The tonal palette follows the video's sensed accent hue (static lavender when unsensed) | none |
| `Enfield.qml` | qylock `enfield`: Orbitron clock top-left, line-dot divider, password pill with star mask + glowing star caret, footer. The sakura accent tier follows the video's sensed accent hue | `mountain`, `mountains` |
| `Clockwork.qml` | qylock `orbital`: two numbered minute/second scales cropped at the left edge, reading pill + hour + date, top-right actions, right-aligned auth. Brighter grays and text shadows improve contrast over video | none |
| `Minimal.qml` | Background and optional video details at idle; a bottom-centered password pill appears while typing or composing and hides when the draft is empty | none |

The four qylock-derived themes adapt `Darkkal44/qylock` @ `f6561e2` (GPLv3;
`material-you`'s metadata separately declares MIT) — see
`Themes/ATTRIBUTION.md` for the full notice. Their power controls use
`context.power` in their reference positions, with inline confirmation,
progress and failure states. Unavailable actions and unimplemented user/session
selectors are not drawn; the layout closes up. Login names are plain labels.
Authentication submit controls (arrow/UNLOCK/ENTER KEY) use the shared input core.

### Editing and previewing in the Aerial app

On the **Lock screen** page, click **Edit** on any built-in theme to get
your own copy in `~/.config/aerial-lock/themes/`. Open the QML file in your
favorite editor and save your changes to see them live in Aerial's preview.
Click **Reset** and confirm to delete your copy and return to the original.

The copy keeps the original filename. Aerial doesn't open an editor for you,
and upgrades don't change your copy. Themes you create from scratch under
new names have neither **Edit** nor **Reset**.

The hero and tiles render the actual QML over a still image with a sample
lock context. They do not accept password input or execute power actions.
Turn off **Lock screen preview** to freeze time; settings and file edits still
update the image. If a file fails to load or reports an error, its preview
shows the theme name and first error line. Save a correction and the preview
reloads. The old `themes/previews/*.png` sidecars are no longer read.

Selecting a tile in random mode changes only which theme to preview and,
for themes with a clock, which font to edit. It leaves the next lock's
random draw unchanged. The Clock font panel is hidden in both modes for a
theme that never uses the lock's clock, such as Minimal, and appears once
your copy adds one.

## Writing a theme

A theme is a QML file whose root is a `FocusScope` taking the lock context:

```qml
import QtQuick
import AerialLock.Services
import AerialLock.Lock as LockModule

FocusScope {
    id: root
    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null      // optional — scenery, see below

    // Optional: playlist topic preference (whole words, OR semantics)
    readonly property var preferredTopics: ["mountain"]

    // Optional: called when the session lock becomes secure — aim the
    // input focus. With AuthField: field.focusField().
    function focusInput() { field.focusField() }

    // The theme owns the field's decoration; AuthField draws nothing.
    Rectangle {
        anchors.centerIn: parent
        width: 280
        height: root.context.panel.fieldHeight
        radius: root.context.panel.fieldRadius
        color: root.context.colors.fieldFill
        border.width: 1
        border.color: field.hasActiveFocus
            ? root.context.colors.fieldBorderFocused
            : root.context.colors.fieldBorder

        LockModule.AuthField {
            id: field
            anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
            context: root.context
        }
    }
}
```

- **`context`** (required) is injected at creation time — available before
  your bindings and `Component.onCompleted` run.
- **`authWriterToken`** (required): expose the editor's public `writerToken`.
  The host nominates this exact editor before promotion. Registration alone
  never permits a hidden fallback or another candidate to claim the handoff.
  A theme without a valid token stays on the trusted fallback; add the property
  above when updating an older custom theme. Do not search child Items for it.
- **`backdrop`** (optional): declare it and the host binds the
  surface-local scenery item (the video background) into it — for
  sampling by glassqml. It may be `null` (no video); handle that.
  It is scenery only — there is no player API. It is never the lock
  surface itself (sampling that would be a feedback loop).
- **`preferredTopics`** (optional): an array of strings. Wrong types warn
  and become "no preference". See "Topic preference" below.
- **`focusInput()`** (optional): the host calls it when the lock is fully
  engaged. Without it, the host force-focuses the theme root — fine when
  your field has `focus: true` inside a scope.

Use the named theme modules so the same file works in both Aerial and the
Quickshell locker. The built-ins use those imports and module-relative bundle
assets, so a copy needs no import or asset changes. Existing
`root:/Services` and `root:/Modules/Lock` imports still work. Keep theme QML
presentation-only: previewing runs it, not a sandbox. Install only themes
you trust and do not perform system, file, or network actions in them.

Shared building blocks from `AerialLock.Lock`:

- **`AuthField`** — the password input core (native editing, IME handling,
  masking, PAM echo visibility, response limit, disabled-while-busy, focus
  recovery, initial-space tunings). It is **decoration-free**: no frame,
  fill, border, radius, height or padding — your theme draws those around
  it (a plain `Rectangle` works, see above) and reads `field.hasActiveFocus`
  for focus styling. Character-presentation inputs (all optional, all
  default-preserving): `textColor`, `selectionColor`, `selectedTextColor`,
  `fontPixelSize`, `maskCharacter` (construction-time; empty keeps Qt's
  platform glyph), and `fontFamily`, `fontWeight`,
  `fontLetterSpacing`, `horizontalAlignment`, `cursorDelegate` (a draw-only
  custom caret; the native editor still positions it). Behavior tunings:
  `initialSpacePolicy`, `initialSpaceScope` (see "Initial-space tunings").
   Public methods: `submit()`, `focusField()`; `hasActiveFocus` and
   `inputMethodComposing` are read-only presentation state.
   A themed submit *button* calls `field.submit()` — the exact path Return
   takes. Never reach into its internal TextInput.
- **`MinimalPolicy.fieldVisible({textLength, composing})`** returns true when
  the shared draft contains text or its active editor is composing. Pass
  `context.auth.input.text.length` and `context.auth.input.compositionActive`.
  Minimal uses this policy for the field's opacity and decoration; keep the
  editor visible to Qt so it can receive focus even when its opacity is zero.
  Its `AuthStatusCaption` omits the idle prompt and still shows checking,
   failures, and PAM prompts, including the translated fallback when PAM
   supplies no prompt text. The details layer always reserves the pill's
   space and reserves the status caption while it is shown.
- **`Avatar`** — local `$HOME/.face` when it loads, drawn
  initials/person fallback otherwise. Inputs: `source`, `loginName`,
  `diameter`, `fallbackFill`, `foreground`, and `cornerRadius` —
  negative (the default) keeps the circle; a value in px rounds the image,
  initials and person fallback identically (used by Windows7's square
  crop).

- **`LockMessage`** displays `context.message.text` as plain text, wrapping to at
  most four lines with right elision. `maximumWidth` bounds its natural width;
  set `width` directly for a fixed column. Pass `fieldVisible` if your theme
  hides its password box (default true). `visible` reserves space whenever text
  is configured and not off; `shown` controls opacity and accessibility without
  moving siblings. Use `topPadding`/`bottomPadding` for gaps that disappear when
  no message is configured. It is independent of the authentication status.
  Older custom themes and edited built-in copies need to add this component:

  ```qml
  LockModule.LockMessage {
      context: root.context
      width: parent.width
      fieldVisible: true
      topPadding: 12
  }
  ```

### Glass

`import GlassQml` to draw a translucent `GlassText`, a custom `GlassMask`,
or a rounded `GlassSurface`. Bind its `backdrop` to the theme's `backdrop`;
without scenery it draws a tint instead. Set material values with `Glass.*`
attached properties. The defaults are 8 px of blur, 25% white tint, a
one-logical-pixel inner edge at 40% white, and an adaptive shadow. Use
`Glass.adaptiveMode: Glass.Off` for an unadapted material. Macintosh uses a
single `GlassMask` for both text runs to share the blur and halo. Set
`Text.CurveRendering` and bind each run's color to the mask's `contentColor`
for an antialiased outline and the correct software fallback. See the
[GlassQml API](https://github.com/alexindigo/glassqml/blob/v0.1.0/docs/API.md).

## The context contract

All authentication flows through `context.auth` — a theme never touches
PAM, mpv, or the config. All strings are `""` and numbers `0`/`-1` when
unknown.

Runtime text is data, not markup: use `textFormat: Text.PlainText` for every
`Text` showing PAM messages, login/session names, video/source metadata, POI,
translated labels or notices. The same applies to reusable text components:
their callers must not be able to turn a string into an HTML image/network
request. Reserve styled text for literal theme-owned markup only.

### `context.auth`

| Property / method | Type | Meaning |
|---|---|---|
| `status` | string | Current status message (prompt, "Authenticating…", failure) |
| `inProgress` | bool | PAM is starting or processing a response; input is disabled. It clears when PAM requests the next response or the attempt ends. |
| `isError` | bool | The last attempt failed / errored |
| `passwordRejected` | bool | A PAM Failed or MaxTries result occurred during this lock. Remains true until unlock; errors, timeouts and start failures do not set it. |
| `awaitingResponse` | bool | PAM is waiting for the user to answer a live prompt, even if the status uses the same text as the idle prompt. |
| `responseVisible` | bool | The active PAM prompt requests visible input. False outside a live response request, including retries after failure or timeout. |
| `maxResponseSize` | int | PAM response limit; cap input at `maxResponseSize - 1` (AuthField does) |
| `dismissAvailable` | bool | Debug dismiss is enabled in this build (build-gated) |
| `submit()` | function | Submits the shared draft held in `auth.input` (zero arguments; a widget never supplies a password). An empty draft does nothing unless PAM is already asking for a response. |
| `dismiss()` | function | Debug dismiss — no-op unless `dismissAvailable` |

### `context.auth.input`

The one authoritative record of the editable response, owned by the context
so that themes can be promoted mid-typing without losing characters. The
shared `AuthField` core edits and renders it for you; read it for display
(e.g. a custom strength meter reads `text.length`), but never write the
properties directly and never log, serialize or transmit them.

| Member | Type | Meaning |
|---|---|---|
| `text` | string | Committed response draft (never display-mask characters) |
| `compositionActive` | bool | The authoritative editor is composing in native focus |
| `cursorPosition`, `anchorPosition` | int | Caret and the selection's fixed end (UTF-16 offsets); `selectionStart`/`selectionEnd` derive the ordered bounds |
| `revision` | int | Bumped on every authoritative change; the coherence signal for the draft record |
| `effectivePolicy`, `effectiveScope` | int | The latched initial-space tuning profile |
| `initialWindowOpen`, `tuningLatched` | bool | Tuning progress (survives view replacement) |

A genuinely custom input (not recommended) must implement the same writer
contract `AuthField` uses: register/claim a writer token, publish coherent
edits with `applyEdit`, respect `revision`, and request submission with
`context.auth.submit()` after synchronizing. `Modules/Lock/AuthEditor.qml`
is the reference implementation (adapted to the context by `AuthField`).
Observe `activeWriter` across surface transfers, flush the active editor on
`focusFlushRequested`, and mirror every authoritative revision even while
inactive. `focusTransferRequested` finishes the outgoing editor before authority
transfer. Report `setWindowActive(token, active)` on registration, attachment and
window activation changes, including deactivation. `transferFocus()` immediately
accepts a compositor grant from an inactive window to an active one, even if the
outgoing editor retains a native composing flag with empty preedit. Replacement
within the same window defers while composition is active; `canFocus(token)`
guards native focus by the same boundary. Report composition activity on native
focus and window activation changes as well as IME events: a composing flag on
an unfocused editor is not a live composition. The pending
editor takes over after the natural commit has published. This is separate from
the elective theme handoff.

Expose its registered token as the theme root's `authWriterToken`. The model's
`requestHandoff(token)` nominates it and advances `handoffGeneration`;
`claimHandoff(token, handoffGeneration)` accepts only that nominated transaction.
An outgoing, competing or stale-generation claim cannot promote a theme.
Window focus may select a registered surface sink or the selected theme editor,
never an unselected theme writer. Keep using `context.auth.submit()` without a
password argument: it snapshots and flushes that writer and the controller
consumes only the same writer generation. A focus/handoff change in between
rejects submission without clearing the draft. File watching remains disabled;
editing a theme mid-lock is not a supported replacement path.

Elective replacement does not veto submission by an otherwise eligible active
writer. Live composition in the actual native focus still defers submission;
an unfocused editor's residual native composition flag does not describe that
writer's activity. A rejected claim or vanished promoted candidate selects the
trusted fallback through the model, preserving the draft and any independently
focused surface writer. Showing a fallback alone is not authority recovery.

### Initial-space tunings

Some setups (e.g. a hotkey-driven lock where Space triggers the lock)
benefit from ignoring an initial accidental Space. The behavior is a
**tuning of the input core**, off by default, owned by the context so a
theme handoff mid-epoch neither double-consumes a key nor restarts the
filtering window. Set on the field; effective values latch at the first
interaction of the epoch and are shown via `auth.input.effectivePolicy`.

| `initialSpacePolicy` | Behavior |
|---|---|
| `AuthInputState policyPreserve` (default) | No suppression |
| `policyIgnoreFirst` | Consume Space only if it is the initial eligible editing key; its autorepeats are consumed until release. A later intentional Space inserts. |
| `policyIgnoreLeading` | Consume initial unmodified Space presses until the first accepted insertion (typing, paste or IME commit). Deleting back to empty does not reopen the window. |

`initialSpaceScope` controls the reset boundary: `scopeLock` (default) keeps
the epoch for the whole lock; `scopeResponse` starts a new epoch for each
consumed response. Paste and IME payloads are never trimmed or rewritten —
only delivered unmodified Space key events are filtered. Opt-in example:

```qml
// Ignore a stray initial Space press, for the whole lock.
LockModule.AuthField {
    id: field
    context: root.context
    initialSpacePolicy: context.auth.input.policyIgnoreFirst
    initialSpaceScope: context.auth.input.scopeLock
}
```

### `context.power`

The native service owns capability, confirmation and execution state, once per
lock episode. Themes only render this facade and invoke its callbacks; never
call D-Bus, launch a power command or use authentication to authorize an action.

| Member | Type | Meaning |
|---|---|---|
| `enabled` | bool | Config permission to show power controls, not OS authorization |
| `canSuspend`, `canHibernate`, `canReboot`, `canPowerOff` | bool | Latest exact-`yes` logind capability, filtered by enabled and secure lock |
| `suspendReason`, `hibernateReason`, `rebootReason`, `powerOffReason` | string | Translated unavailable explanation, empty when available |
| `state` | string | `idle`, `confirming`, `checking`, `executing`, `waiting`, `uncertain` |
| `pendingAction` | string | Current transaction ID: `suspend`, `hibernate`, `reboot`, `powerOff`, or empty |
| `activeAction` | string | Transaction ID retained for inline failure presentation until dismissal |
| `confirmationRequired`, `busy` | bool | Confirmation versus preflight/execution/waiting |
| `interactionActive` | bool | Confirmation or busy: pause authentication input and submission |
| `error`, `status` | string | Translated plain text, separate from PAM's status |
| `blockerWho`, `blockerWhy` | string | Application-provided plain text, bounded to 40/80 Unicode characters including `...` |
| `requestSuspend()`, `requestHibernate()` | callbacks | Immediate preflight and execution, no confirmation or password |
| `requestReboot()`, `requestPowerOff()` | callbacks | Begin confirmation, never execute until confirmed |
| `confirm()`, `cancel()`, `clearError()` | callbacks | Confirm pending action, retire unsent intent, dismiss failure text |

Hide controls with false `can*`; never show inert placeholders. While confirming,
waiting or showing a failure, render only that action's inline state. Cancel
starts focused; Tab/Backtab stay within confirmation, Escape cancels, and a
fresh Enter/Space activates the focused control. `focusInput()` must route an
active confirmation to its public focus method rather than the password field.
`PowerActionControls` is the decoration-free context/intent adapter used by the
bundled themes; `PowerActionButton` shares pointer, keyboard and Accessible
activation. Themes own the actual layout and visual styling.

Capabilities refresh periodically and after logind/session/resume changes.
Only exact `yes` permits an action, checked again before dispatch together with
matching `block`/`block-weak` inhibitors. `challenge`, missing service, unsupported
hardware and other replies never request administrator authorization or display
a polkit prompt. Delay inhibitors remain logind's responsibility. The preflight
is not an atomic reservation; logind remains the final dispatch authority.

Accepted requests keep waiting, never release the lock. Resume restores normal
authentication with the same draft. An uncertain reply means the operation may
still happen; dismissing its text does not cancel it or authorize a retry.
Definite failures restore authentication while retaining the inline error.
Moving or parking the one theme across outputs does not recreate the service.

Use `Text.PlainText` for every label/message, especially application inhibitor
data. The translated `power*` label families live in `context.labels` and follow
the same user/bundle/English fallback as authentication labels. No bundled
theme adds a hibernate control, but custom themes may use its callback when
`canHibernate` is true. Macintosh, Minimal, and the fallback have no power controls.

### `context.clock`

| Property | Type | Meaning |
|---|---|---|
| `now` | date | The wall clock, ticked every second while the panel is presented — derive hours/minutes/rings from this; never your own timer. It stops while the monitor is off and jumps to the current time on wake |
| `time` | string | Formatted time, including a day period when applicable |
| `date` | string | Locale short date |
| `timezone` | string | Abbreviation (e.g. `CEST`) |
| `use12Hour` | bool | Whether the resolved clock uses a 12-hour cycle |
| `hours` / `minutes` | string | Display-ready hour and minute parts |
| `meridiem` | string | Localized day period, empty in 24-hour mode |
| `timeText` | string | Clock face text in the locale's format, including the day period in 12-hour mode |
| `longDate` / `weekday` | string | Display-ready date (which names the weekday) and the weekday alone |
| `monthDay` | string | Display-ready date without the weekday, to show next to `weekday` |
| `fontFamily` | string | Selected override for this theme, or `""` to preserve the theme default |
| `fontCatalogue` | array | Bundled clock font descriptors for resolving an override |

Use either `timeText` for the complete face, or `hours`/`minutes` with `meridiem`
placed separately when it is non-empty. `timeText` and `meridiem` use only spaces
that all bundled clock fonts have. For a bundled-font override, `ClockFontFace` takes
`requestedFamily` and `catalogue`; give it your default family and, if needed,
default font source. Existing user themes can continue using their own styling.

### `context.video`

| Property | Type | Meaning |
|---|---|---|
| `id` | string | Asset id (cache filename stem), else `""` |
| `name` | string | Resolved catalogue title, falling back to the manifest label/title or local filename |
| `secondaryName` | string | Manifest `title`, else `""` |
| `scene` | string | `city` / `nature` / …, else `""` |
| `timeOfDay` | string | `day` / `night` / …, else `""` |
| `sourceName` | string | The `sources[]` entry's name this clip came from |
| `path` | string | Currently playing file |
| `position` / `duration` | real | Seconds |
| `hasVideo` | bool | A frame is on screen |
| `accent` | color | The frame's sensed prominent color, re-derived once per track (hue-bucketed histogram of a downscaled frame grab; saturated mid-tones win). `transparent` when unsensed — no video, gray/dark frame, or grab failure — so themes must keep a static fallback palette. Changes crossfade over 600 ms. |

### `context.poi`

| Property | Type | Meaning |
|---|---|---|
| `text` | string | Caption valid at `video.position`, else `""` |
| `at` | real | That caption's timestamp, or `-1` |
| `map` | object | Caption timestamps (in seconds) mapped to resolved text |

Community packs can carry prose captions. For Apple clips, names and POI
text resolve against the catalogue strings bundle using the configured
language, with fallback when a translation is missing.

### `context.message`

`text` is the user's plain text (default empty). `show` is `off`, `always`
(default), `with-field`, `typing` or `after-failure`. `LockMessage` and
`MessagePolicy` implement the shared reservation and visibility contract; themes
choose only placement and styling. Whitespace at the end is not displayed.
`with-field` follows the component's `fieldVisible`; `typing` follows the shared
draft and active composition; `after-failure` follows `auth.passwordRejected`.
The rejection flag starts fresh if the locker process is restarted.

Bundled placement: Macintosh and Minimal put the message at bottom center in a
separate lane. Minimal keeps it fixed when its pill appears. Windows7 puts it
below the password row; MaterialYou above the field inside the card; Enfield
below the field and status; Clockwork above the login name, right-aligned.
The fallback panel puts it below the field. Configured text reserves its space
even while a mode hides it; empty text and `off` preserve the original layout.

### `context.details`

`enabled`, `showName`, `showCaptions` and `showSource` are boolean presentation
preferences. `namePosition` and `captionPosition` independently use
`top-left`, `top-right`, `bottom-left` (default), `bottom-right` or `center`.

Bundled themes use the surface's shared details slot. A custom theme can opt
in by declaring `readonly property list<Item> detailsOccupied` on its root.
List the items covering the clock, authentication, power controls or taskbar,
or use `[]` for no reservations. Invisible and zero-area items do not reserve
space. Optional `detailsStyle` keys are `family`, `pixelSize`, `ink`,
`shadowStyle`, `shadowColor` and `overflowFill`. The layer stacks the name above
the caption when both request one position. Otherwise it places the name first
and reserves that block before placing the caption. Long text wraps; oversized
text can scroll without taking keyboard focus.

Custom themes already placing `VideoDetails` can keep that layout and the
legacy Source line; do not also opt into the shared slot. When drawing your
own details, check `context.video.hasVideo` and `context.details.enabled`,
then gate and display each nonempty field separately.

Bundled clock faces use `themeClockFace` in `Modules/Lock/ClockFonts.js` for
the effective per-theme face, including the default fallback. Custom themes
can keep using `context.clock.fontFamily` and `ClockFontFace` as before.

### `context.session`

| Property | Type | Meaning |
|---|---|---|
| `loginName` | string | The login being authenticated (the PAM user) |
| `avatarPath` | string | `$HOME/.face` absolute path, or `""` |
| `outputName` | string | Output the panel sits on |
| `layout` | string | Always `""` today (no documented API) |

### Presentation projections

So themes need neither ConfigStore nor Logger:

| Group | Contents |
|---|---|
| `context.panel` | `widthMax`, `fieldHeight`, `radius`, `fieldRadius`, `outerMargin`, `spacing`, `fontSize` |
| `context.colors` | `text`, `textError`, `input`, `panelFill`, `panelBorder`, `fieldFill`, `fieldBorderFocused`, `fieldBorder` |
| `context.labels` | `prompt`, `authenticating`, `authFailed`, `maxTries`, `authError`, `timedOut`, `dismissDebug`, `unlocked` (translated, English fallback) |

## Sampling and output lifetime

The production accent sampler settles a track for 1.5 seconds, then owns one
completion-driven command → image → paint transaction. It retries at most three
times and crossfades the resulting color over 600 ms. Canvas decodes within a
64×40 source-size bound and unloads the captured URL after painting or failure;
each sampler reuses one file (a per-shot URL query keeps the image cache from
serving an earlier frame) in the locker's private runtime directory,
`$XDG_RUNTIME_DIR/aerial-lock/locker-<pid>` (mode 0700, created by the launch
wrapper, which also removes directories of lockers that no longer run). Only
the background whose accent is consumed samples. Without that directory,
sampling is off; frames are never written to a shared temporary directory. Track changes
retire interest without freeing an outstanding command's slot. A command deadline
does not cancel a file write or admit a replacement; real completion or receiver
retirement releases the slot. Video that appears only after the settle restarts
the settle once, never an immediate grab; a sensed, in-flight or exhausted track
is not sampled again when video availability toggles. Scenery failure leaves
authentication independent: if the video core or its renderer fails, playback
stops and that surface keeps the solid background colour for the rest of the
lock (a later renderer recovery does not resume it); the next lock tries
video again.

The theme/editor is one instance per lock, owned by the lock (not by an output)
and attached to the selected output's lock surface. The selected output stays
pinned while its lock surface exists. On removal the theme moves to a surviving
surface; with none left it waits without clearing the draft or restarting
PAM/theme/source inventory. `backdrop` is cleared before the theme crosses
windows and then set to the new surface's scenery, so a theme must tolerate
`backdrop` changing (or being null) during the lock.

Every other lock surface has an invisible editor of the same draft. Compositor
keyboard activation transfers sole edit authority, without moving the panel or
using hover focus. The panel field mirrors committed text and selection while
another surface edits. On cross-window activation, the old owner's composition ends through its ordinary
input-method focus-out path and its pointer gesture is cancelled. Authority
transfers immediately at compositor activation, before the first incoming key.
When the panel arrives on a composing sink's window, that sink stays enabled,
focused and authoritative until composition finishes naturally. Panel focus
requests wait; the panel mirrors only committed text. Declarative focus and
custom theme focus callbacks follow that same authority boundary. This is
separate from theme promotion, and sinks
cannot claim a theme handoff. `AuthEditor` owns the common editing machinery;
`AuthField` adapts the theme context and `AuthInputSink` takes only the draft,
prompt properties and a submission callback.

Qt can deliver the first key to a newly mapped lock window before Qt focus-in.
A separate generic plugin retains only those pre-focus key events on marked
lock-surface windows and replays them once through normal window delivery after
focus-in. Its per-window FIFO holds at most 64 events for at most 250 ms; excess
or expired events are dropped with count-only warnings and destruction clears
the window's queue. It does not intercept input-method events or other windows,
and owns no draft, authentication or theme policy.

Fallback settlement cancels incubation and releases the failed candidate.
Perpetual animations should follow effective visibility, including custom
carets, so hidden or parked content does not keep animating. An unconditional
`running: true` animation can still keep drawing while the monitor is off.

When the selected output's monitor is off, the lock parks the theme: it is
detached from its window, the clock stops and the draft stays with the surface's
invisible editor, which never shows a caret. The panel returns on the first key,
press, touch, scroll or pointer movement, or when the monitor turns on. A key
that wakes the monitor is part of the password. Parking waits for a loaded theme
and for a live composition to finish. An unknown power state never parks.

Avatar imagery is decoded at displayed size × output DPR; reusable image
components should bound external-file decode at their own display boundary.

The input core handles Qt editing/composition events, but that is not a promise
that a platform IME's candidate windows work on lock surfaces. Stock Fcitx has
a known limitation for visible-echo PAM prompts; see
[known limitations](reference.md#known-limitations) before enabling
input methods for password fields.

## Topic preference

A theme's `preferredTopics` biases which configured clips play: the lock
inventories every source once (completed clips only — a remote clip needs
its `.mp4` non-empty and its `.mp4.done` sibling), then matches whole
lowercased words. Remote clips match on manifest label/title/scene; local
clips on their filename. URL tokens, asset ids, POI keys and directory
names never match.

- Any declared topic matching a clip's words is enough (OR).
- Matches loop in original source order; no match or no topics plays the
  full pool.
- Matching is pure word logic (`Services/ThemeSelection.js`), not RAG.

If `lockScreen.matchDesktopAppearance` is enabled and the portal reports light
or dark mode, the locker first narrows the ready pool by appearance, then
applies the theme's topics. If no ready clip matches the appearance, the theme
can match against the full pool. This does not change the theme contract or
which clips the service downloads.

## Trust and the fallback

Theme QML is **trusted executable code** running inside the lock — it is
not sandboxed. On any load failure (invalid filename, missing/unreadable
file, parse/import error, unmet required property, nonvisual root), the
lock shows the built-in panel and logs the path and reason. It never
unlocks, dismisses, quits, or touches PAM state because of a theme.

## Rules for themes

- Take the context in, draw it, keep the draft in `context.auth.input` via
  the shared core, and call `context.auth.submit()`.
- Keep the field disabled while `auth.inProgress`; re-arm focus when it
  clears (AuthField already does).
- Never depend on video/poi/clock content being non-empty.
- Delay nothing: no entrance animation may delay input or auth.
- Never log, serialize, transmit or dump `auth.input` contents (or any
  password material). The draft is plaintext in process memory while
  editing; that is a stated limitation, not an invitation to spread it.
