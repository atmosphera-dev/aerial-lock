# Testing aerial-lock

Build and test in a disposable VM with the runtime/build dependencies from the
[technical reference](../docs/reference.md#installation), including installed **qt6-mpvqml >= 0.2.0** and
**qt6-glassqml >= 0.1.0**. Use a disk-backed workspace
and temporary directory. The commands below run inside that guest from the
repository root:

```sh
mkdir -p "$HOME/aerial-test/tmp"
export TMPDIR="$HOME/aerial-test/tmp"
export LIBGL_ALWAYS_SOFTWARE=1 QSG_RHI_BACKEND=opengl
make DEBUG_DISMISS=0 DEBUG_VERBOSE=0
```

## Portable checks

Full settings tests require coherent Qt >= 6.12.0 with SVG and ShaderTools.
`AERIAL_BUILD_SETTINGS` defaults ON. On Qt 6.11 use both `make BUILD_SETTINGS=0`
and `cmake -S Tests -B build/tests-core -DAERIAL_BUILD_SETTINGS=OFF`: this retains
all non-settings cases and registers no settings/InterActive tests.

With Settings enabled, ordinary CTest also runs the four vendored units:
`interactive.color-edit-state`, `interactive.color-plane-surface`,
`interactive.appearance`, and `interactive.trace`. `interactive-unit-inventory`
checks this exact `interactive.` inventory using CTest's generated JSON, so
missing units or accidentally enabled quick/performance/playground suites fail.
Production Settings keeps `AERIAL_INTERACTIVE_UNIT_TESTS` OFF; the root Tests
project enables it through the deployment adapter. The vendor's
`INTERACTIVE_UNIT_TESTS_ONLY` option defaults OFF for standalone upstream builds.
`build-config-paths` checks both defaults against configured build inventories.

`interactive-vendor` proves complete signed-tag refresh and refusal/no-op cases.
`interactive-metadata` compares tooling-only `settings/lint` descriptors with
the actual built native metadata and references the original vendor QML, never
copied implementations. The `qmldir` projection omits runtime directives,
including the `export 1.0` line added by Qt 6.12.1. Type declarations, source
references, and `.qmltypes` metadata still have to match. To refresh after a
deliberate vendor update, run
`python3 Tests/interactive-metadata.py . <test-build> --write` inside the VM,
then inspect and deliver the descriptors. Normal hooks only lint, without a
build or descriptor rewrite. Unknown properties still fail source lint.
`interactive-runtime` renders and clicks a real three-module consumer, then
repeats from the staged private layout with exact source/build roots hidden,
without import/library-path environment assistance. It also checks origin-relative
RUNPATH and resolved dependencies. `build-config-*` retains its path/flags/LTO
assertions and adds vendor-only rebuild and private-root override coverage.

The settings tests link the production shared client, controller and QML types.
Settings fixture helpers use Python 3.9 APIs (`Path.is_relative_to`), not a
Python 3.11 exception-API requirement. Cleanup preserves the original exception
and prints retirement diagnostics when native exception notes are unavailable.
`settings-model` checks Downloads transactions against a real private-bus service
and CLI, including custom values, stale revisions and malformed-file recovery.
It also checks the shared status/notices projections, semantic actions and pending
intent parity. `settings-appearance` injects portal Settings peers, fences late
snapshot replies and replaced owners, validates independent palette fallbacks,
and measures live IA content/progress pixels without recreating controls. Native
`controls` repeats that appearance proof on the real compositor.
`settings-single-instance` exercises `org.freedesktop.Application` from separate
processes, including profile isolation. `settings-qml` uses its own QuickTest
runner and `settings/tests/` input, not the generic locker QML runner. Its wrapper
rejects warnings from the complete construction-to-teardown log.

`RevampOverview` within that runner exercises the staged revamp compositions
against the production controller and private service, without replacing the
shipped Main before cutover. It checks operation/CLI readback, error navigation,
unknown/over-cap projections, open-select synchronization and outer popup bounds,
shared geometry and decoded-pixel edge bounds at reference/minimum sizes and
top/middle/end. Pixel classification matches the approved mock's one-pixel
antialias-fringe check; it does not ignore real edge content. Native tests float
and synchronize their own test window before observing geometry/pixels. Set
`AERIAL_REVAMP_CAPTURES` to an owned guest results directory for full working
frames and named geometry sidecars. Final user screenshots remain a separate
reviewed delivery.

The same suite also renders deterministic mock-equivalent Overview frames,
separately from its real-service operation frames. Native pixel probes require
actual artwork in sidebar, notice, status and button icon slots, including a
compiled qrc SVG. Capturing visual evidence refuses the software scene graph,
which cannot render the library's ShaderEffect tint. Offscreen tests remain
layout/behavior checks, not icon-rendering proof. Banner actions keep their full
natural width and descriptions wrap. Model tests translate service reasons and
states to ordinary text, retain distinct job identities and dedupe repeated
identities. Full-frame mock comparison precedes the per-region review.

`interactive-vendor` also tests declared downstream source patches alongside
the pinned signed archive. Patch hashes are recorded in VENDOR.md; unexpected
vendor edits or changes to an already-recorded patch remain refusals. The
upstream tag and other checkouts are not rewritten for an Aerial correction.

For native settings checks, `Tests/settings-vm.py` accepts `--root`, `--vm-record`,
`--host-receipt` (prepare only), and `--case` with `prepare`, `cold-load`,
`controls`, `failure-recovery`, `portals`, `tray`, `units`, `install` or `visuals`.
After delivery and test-build configuration, run `python3 Tests/settings-build.py
<guest-workspace>` inside the owned guest with its disk-backed TMPDIR. The builder
checks the source freeze before and after compiling and records output hashes in
`run/settings-build.json`. Prepare verifies that existing build receipt; refreshing
the source freeze without rebuilding cannot relabel stale binaries. It then
binds source hashes, binaries and the actual niri session to the fork receipt;
it never creates PAM fixtures. Cold-load and visuals use a private service
profile, confirm a single actual window and token-assisted focus from another
owned window, compare a CLI-edited frame, and close naturally while the service
stays alive. Controls and failure-recovery drive production QML/controllers in test
harnesses with service/CLI readback; portals, tray and units exercise their real
desktop consumers or user manager. Visuals also renders the production window
with deterministic injected dark/light palettes in a test-only harness. This
proves build-tree behavior; installed-payload qualification is separate. All run
inside the owned VM with
TMPDIR on its disk-backed workspace, never on a physical host.

The `install` case builds a labelled exact-tree package using the retained AUR
recipe with the full-app Qt 6.12 dependency floor and SVG/ShaderTools plus
CMake/Ninja declared in the test-only copy. The release recipe remains unchanged
and is retained separately. It validates the scalable icons, theme
previews, desktop/D-Bus/unit payload and actual installed preview reads. A
disposable account has empty sources before its user manager starts. Installed
desktop activation uses one window; install/reinstall starts no tray/idle,
preserves user enablement and does not restart the content service. It never
unmasks the desktop account's content service.

The `Checks` GitHub workflow runs on pushes and PRs to master, using Blacksmith
`blacksmith-8vcpu-ubuntu-2404` x64 VMs (8 vCPU, 32 GB RAM, 160 GB disk).
The image-build and test container caps remain 4 GB RAM and two CPUs;
runner capacity does not override those limits. Its separate
`build-and-test` job uses the same Arch `.devcontainer/Dockerfile` as lint:
it builds the production targets with `make`, builds `Tests/CMakeLists.txt`,
runs the portable CTest/Python cases offscreen, the Node suites, and every
`tst_*.qml` suite with the whole-log zero-QWARN gate below. The container has
no network and bounded memory, processes, CPU and run time. The checkout is
read-only; `.devcontainer/test.sh` copies it to the container's writable layer.

The image keeps Arch's Qt packages and QML plugins on a coherent full upgrade;
do not pin an individual Qt package against rolling dependencies. The lint job
checks the exact `qmllint` version before scanning so the tool cannot change
silently. To bump `QMLLINT_EXPECTED_VERSION` in `qmllint.yml`, first run the
whole-tree lint and test gates with the proposed Qt version in a disposable
VM, then update the expected version and run Checks on the bump PR.

Production `make`, test configuration and test compilation share one 15-minute
deadline, independent of the existing test execution deadlines. In 17 Checks
attempts on November 24, 2026, the 16 completed test builds took 134-197 seconds
from Ninja's first to last step. The combined build's completed-run p95 was
5m22s, but the interrupted release run had already spent 9m12s across all three
commands when the old five-minute Ninja cap cut it off. Use the elapsed build
line in future Checks logs to recalibrate after major build graph changes.

### Real-lock CI smoke

The same job then runs `.devcontainer/lock-smoke.sh` in a fresh offline container
with the same resource caps and a 20-minute container deadline. It gets nine
minutes to build and install the production targets (debug dismiss and verbose
logging off), over twice the roughly 4m13s spent on the portable production
build and test configuration in the slow release run. It starts Sway with its
headless backend/pixman renderer and launches the real installed `aerial-lock`
as a new unprivileged throwaway user on a private D-Bus session. No KVM, privileged
container, host display socket or graphics device is needed.
The image removes Arch Sway's scheduler file capability; the smoke uses the
container engine's default capabilities, not an expanded privilege set.

`ci-lock-smoke.py` reuses the remediation driver's filtered process observer.
Like that driver's Sway setup, it keeps a virtual keyboard alive and checks the
headless seat's keyboard readiness before starting the locker.
It requires the actual session-lock protocol confirmation, injects one wrong
password with wtype, observes `lock-state: auth ... -> failed` while the same
locker retains the lock, then enters the generated correct password through
the same native keyboard path and real `pam_unix`. It requires auth success,
`unlock_and_destroy`, confirmed release, natural locker exit 0 and supervisor
exit 0 with no respawn, and no warnings from the unlock request through process
exit (including QML context and deferred-call teardown warnings). The warning
check reads the complete drained log, not a timed observation or recent-line
buffer. Every wait/subprocess is bounded. The fixture password
is generated per container, passed only on stdin and never written to a file
or printed; protocol keyboard/IME traffic is discarded before persistence.
The image builds checksum-pinned wtype v0.4 with the same TMPDIR-only tempfile
patch described below, so its keymap files stay on the container's writable
disk, not a shared temporary directory. Failure never uses debug dismiss or
an external release to turn a failed authentication cycle into a pass.

`ci-emergency-smoke.py` then creates a separate unprivileged PAM fixture and
fresh Sway session for each installed-supervisor recovery case: missing runner
and three confirmed normal-locker crashes. Both must render the actual C client,
reject a wrong answer without replacing it, authenticate through pam_unix,
confirm unlock/sync and exit naturally. A desktop witness receives no injected
F11 keys during crash gaps and receives F12 after authentication. No test-only
product auth override or debug dismissal is used.

These are short platform smokes, not niri/Hyprland acceptance, media playback,
physical display, multi-output, IME or suspend coverage. The full VM drivers
remain separate. To reproduce, use the exact image build and smoke container
commands from `.github/workflows/qmllint.yml` inside a disposable test VM.

`test-unlock-recovery.py` starts a private headless Sway compositor and checks
the installed recovery tool with a live supervisor-confirmed locker, a live
unreported locker and a dead locker. It checks SIGUSR1 release, forced takeover
without respawn, and that a decoy with lock-like arguments is never suggested
or stopped. Run with `dbus-run-session` and a disk-backed TMPDIR as an
unprivileged user in the disposable VM.

CI still excludes `media-fallback-render` (needs a video-rendering
platform), `owned-instance` (requires an operator-prepared VM manifest), and
the real-session drivers below: remediation, staged/nested launch, surface
input, and Quickshell lifecycle/password-limit/release/startup fixtures.
Those need real session-lock/PAM, niri/Hyprland, native input, display hotplug,
or an owned VM session; offscreen tests do not prove those outcomes.

```sh
bash Scripts/dev/qmllint.sh .
node --test Tests/*.test.cjs
```

The playback-fallback Node suite executes SourceCache's actual selection methods
with only local availability/recency I/O faked. `companion-snapshot` verifies the
native reader's last-played mapping and surviving siblings after file loss.
The owned-VM driver `companion-vm.py --case fallback` exercises the installed
locker: a corrupt theme-preferred file falls back to last played, then another
cached object after that file is removed, then solid with no completed files.
Each real lock must authenticate and restore desktop input; no network owner is
running during these three episodes.

`i18n.test.cjs` executes ConfigStore's actual presentation methods with a fake FileView
boundary. It checks per-key user/bundle/English precedence, partial overrides,
user-only languages, and one-warning fallback for missing or broken user files.
Invalid or blank leaves cannot erase usable lower-layer labels.

### QML suites

`tst_compositor.qml` checks that niri uses the ready no-backend/default-output
path, including when a stale Hyprland environment variable is also present.
No niri QML module or IPC connection is needed.

```sh
mkdir -p "$TMPDIR/qml-gate"
log="$TMPDIR/qml-gate/qmltestrunner.log"
status=0
QT_QPA_PLATFORM=offscreen QSG_RHI_BACKEND=opengl LIBGL_ALWAYS_SOFTWARE=1 \
  /usr/lib/qt6/bin/qmltestrunner -import "$PWD" -import Tests/imports -input Tests >"$log" 2>&1 || status=$?
cat "$log"
qwarnings=$(awk '/^QWARN[[:space:]]*:/ { count++ } END { print count+0 }' "$log")
printf 'Whole-log QWARN count: %s\n' "$qwarnings"
test "$status" -eq 0 && test "$qwarnings" -eq 0
```

The gate requires both a successful test exit and **zero QWARNs in the whole
log**, for every suite. Keep the same log check when selecting a single suite:
construction and teardown warnings occur outside test functions and can escape
`failOnWarning()`. Every `Connections` declares its target at construction; bind
to a nullable context while it is unavailable instead of relying on the implicit
parent target or assigning `target` later in `init()`.

`tst_macintosh_glass.qml` checks the clock material and backdrop contract.
`tst_theme_fidelity.qml` checks the bundled font, clock geometry, and themed
glass consumers. The rendered glyph-rim, shader and mask tests live in
[glassqml's native suite](https://github.com/alexindigo/glassqml/tree/v0.1.0/tests/qml/native).

Locate component internals by a unique, component-scoped `objectName` (using
QtTest's `findChild` or a name-only traversal when counting instances). Assert
visibility, geometry, text and interface properties only after selecting the
named object; those mutable properties must not decide which object is tested.

`fixtures/PanelParkingRig.qml` assembles one lock surface around the real theme
host, input sink and details layer, with the monitor's power as a property.
`tst_surface_input.qml` uses it to check that a parked panel keeps the draft and
the waking key, `tst_theme_fidelity.qml` that it draws no frames. The rig repeats
`Lock.qml`'s wiring; only a real lock proves that file.

Use `-input Tests/tst_theme_host.qml` to select just one suite. The test-only
`imports/Quickshell` modules let standalone QtTest load ThemeHost's types
without Quickshell's executable-linked plugins. They supply only its inactive
I/O boundary; file access and unscripted environment access throw. The handoff suite loads
the actual ThemeHost, Loader, timers, AuthInputState and candidate QML, while
driving a synthetic writer's composition and explicit release. Real native
IME handling belongs to the native input probe; real theme discovery and
Quickshell loading belong to the nested-shell camera gate.

The accent-sampler suite writes its frame files into `TMPDIR`; point it at a
disposable directory. Auth-input tests fail on warnings, and destroy consumers
before their context. Theme fidelity includes a markup-bearing PAM message on
all six themes and the fallback; glyph layout must match plain-text rendering.
Minimal coverage checks that typing or composition reveals the pill, ignored
leading spaces and an empty draft keep it hidden, and video details stay put
across edits. The native input probe covers composing, committing, and
cancelling with an initially empty draft.

Response-limit coverage spans `tst_auth_input.qml` (typing and exact-fit
replacement), `native-input-probe` (whole-edit paste/IME rejection, exact-fit
paste and safe submission), and `lock-lifecycle-shell.qml` (the actual status
projection, clearing and PAM precedence). The editor reserves one native input
unit beyond the build-derived cap only to detect overflow; that edit is restored
before publication. Unknown PAM limits leave Qt's default widget ceiling alone
and never produce a response-limit hint.
`lock-password-limit-shell.qml` additionally drives native typing, navigation
and Backspace through the actual editor/controller, checking the projected hint
and its clearing. Like the lifecycle fixture, run it through the real Quickshell
runner in the disposable VM, with its shell-root loader and bundled imports.

### Native tests

`power-actions` runs the actual native service against an independent login1
peer on a caller-created private session bus, selected only through the C++
constructor seam. It covers strict capability mapping, confirmation and
retirement, inhibitors, wire flags/noninteractive headers, failures, service
replacement and lifecycle ordering. No portable test sends a real OS action.
`tst_power_actions.qml` drives all four actual themes at wide/narrow sizes,
including Cancel-first keyboard flow, hidden controls, literal error text,
progress and measured geometry. The i18n Node tests execute ConfigStore's shipped
presentation methods. Settings coverage lives in `companion-config`, using the
production shared reader, repository and QML-constructed `LocalConfig` facade.
`companion-api` uses generated bindings against the actual service on a private
bus. It checks uint64 byte properties, job objects/signals, profile isolation,
no-reply hints and revision conflicts. Neither suite contacts remote providers.

`companion-transfer` exercises the actual serialized queue, HTTP transport,
isolated decoder, persisted jobs/retries and injected weekly clock. It checks
known-size-first acquisition, per-source manual limits, cancellation during
resume hashing, policy pause/manual bypass, owner restart and reader-protected
weekly replacement. `companion-cache` includes safe reclamation after lowering
the cap below existing usage, retaining the last verified fallback. Such
reclamation atomically publishes a smaller index before removing media; its
temporary bookkeeping and any remaining overage stay included in reported usage.

Live checkpoint tests inject a monotonic millisecond clock independently of
completion timestamps. The byte row freezes age below two seconds and crosses
8 MiB with a final single byte; the age row advances through two seconds with a small
payload. Both read durable metadata before ending HTTP and verify age resets.

The transfer, policy and control CTests share one Qt probe, but the discovered
test functions have disjoint suite ownership: `serviceCli*` and the compatibility
frontend run in control, `policy*` in policy, and the remaining functions in
transfer. `run-companion-suite.py` discovers the complete function set each run,
so adding a test does not require updating a second selection list. No policy or
CLI matrix is also rerun inside transfer. CLI fixture waits observe process
completion signals; the resume-hashing cancellation fixture uses four 64 KiB
chunks rather than a large payload. Planner cadence/backoff still use injected
clocks, and real media decoding and every case assertion remain enabled.

The cache writer journals publication/reclamation before renaming or unlinking
media. Its durable committed inventory repairs a damaged public pointer or
generation without treating arbitrary media filenames as completed content.
`companion-cache` exits child writers at ten actual transaction boundaries and
checks restart recovery through `ContentSnapshot`. It also covers a reader that
pins an old generation after a writer crash, safe stale-manifest/partial cleanup,
and hard-link refusal without changing the linked personal file.

`companion-disk-probe <fixture-mount>` is a separate VM-only acceptance target,
not a portable CTest: pass an empty dedicated loop-mounted ext4 filesystem of at
most 32 MiB, owned by the guest test user, never the normal workspace filesystem.
It fills that filesystem between the production space check and kernel write.
Three actual ENOSPC writes exercise append, precommit publication and public
pointer publication. It requires unchanged prior bytes, a retained resumable
partial, and the repaired completed inventory observed by `ContentSnapshot`.
Unmount the fixture after the command and retain its JSON result. This fixture
size bounds the test's disk filling; it is not a product cache limit.

`companion-queue` launches the real headless binary on a private session bus and
uses a loopback HTTP fixture. It observes decoded completed media in the local
index, first-smallest order, restart without media re-fetch, explicit empty
sources, and a zero-cap profile beginning acquisition after an external settings
replacement. These fixtures do not establish installed activation, real system
NetworkManager/UPower observations, next-lock rendered video or Apple acceptance.

`companion-policy` connects the production PolicyMonitor to read-only NM/UPower
peers on a private bus and drives the real TransferQueue, HTTP transport and
isolated probe. Each connection/power toggle, automatic enable, resolution
allowance, offline state and VPN underlying metering blocks automatic requests;
manual acquisition still publishes decoded content, and reallowing policy fills
the remaining clip. Mid-transfer metering retains partial bytes and resumes with
Range. A delayed stale snapshot, property invalidation and observer name-owner
replacement exercise the subscription-before-snapshot path. These are injected
observations, not mutations or end-to-end proofs of the guest's real NM/UPower.

`companion-control` repeats the policy matrix through the real service and
`aerialctl` on a private bus. The actual CLI sets each toggle, observes a defer,
manually acquires decoded media, then permits automatic fill. It covers sparse
set/reset, profile mismatch, terminal jobs after service restart, cancellation
with retained partial bytes, killing a waiting CLI, explicit source bands versus
manual automatic-quality bypass, refresh/prune, nested JSON job details and
token exclusion from ordinary status/logs. `companion-owner` checks independent
private-bus ownership conflicts, fresh zero-cap status, bus-loss retirement and
honest storage-error/unknown-usage reporting without adopting foreign files.
`UsageKnown=false` means byte totals are unavailable, not an empty managed cache.
These checks do not replace installed activation or rendered-lock acceptance.

Source enablement coverage includes all four source types and sparse defaults
in `companion-config`, provider/planner/snapshot filtering, and automatic/manual
queue invalidation during queued, manifest, sizing and transfer work. Disabled
IDs cannot force a fetch/refresh; partials and completed objects survive for
reenabling. `companion-source-cache.py` cold-loads the actual selection owner
with managed, all-disabled, mixed and reenabled inventories. The installed
`companion-vm.py --case locker --backend niri` also observes decoded personal
and managed frames, unchanged running episodes after disablement, and solid
all-disabled/exhausted fallback episodes, with ordinary PAM unlock each time.

Presentation-contract tests cover structured parse locations, diagnostic
permission transitions without byte/revision changes, external recovery and
bundled descriptors independent of effective sources. Root CI permission probes
drop only their own DAC bypass capabilities (including inheritance across their
service child), never change accounts or file ownership. `companion-api` checks
the actual diagnostic property signal as well as generated proxy reads.
Queue tests retain names/counts across downloading restart and disabled-source
invalidation, distinguish downloaded from already-ready clips, and test 404 then
successful retry within the same clock tick. Injected-clock planner tests retain
terminal jobs for seven days without discarding active jobs or refreshing the
actual check timestamp on prune/history cleanup.

`settings-client` links the production QtCore/QtDBus-only `aerial-client`
archive, shared with `aerialctl`. Separate-process private peers exercise dirty
bootstrap resampling, invalidated properties, duplicate and early job signals,
expired jobs, nested uint64 values, failed reads, owner/profile replacement
during reads, profile checks and mutations, timeout without replay, and bus loss.
The actual service proves revisioned writes, stale conflicts, external edits and
durable job reconnection. A harmless private activation marker proves custom
profiles never activate and only the ordinary installed profile may do so.
No generated synchronous property getter or nested event loop is used by the
asynchronous connection; blocking helpers are reserved for CLI boundaries.

### Installed companion acceptance

`companion-package.py` consumes a current `companion-vm.py --case prepare`
manifest in the owned VM. It retains the unchanged release recipe, makes a
labelled exact-tree source archive and test-only recipe, builds with normal
makepkg options, checks package dependencies/payload/notices, and installs only
inside that guest. Pacman installation must leave the current companion stopped;
reinstallation must preserve its running PID and invocation. The recipe's
release version, URL and checksum are never updated by this test.

After refreshing prepare against the package-built installed/staged bytes:

```sh
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case activation
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case policy
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case cache --backend niri
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case locker --backend hyprland
```

Activation uses a task-created account with a configured loopback source before
its first login, then observes vendor startup before any CLI call. It also checks
masking and the installed broker/systemd and conventional Exec backup routes.
Another fresh account has no application config; a task-only user-unit
environment selects private offline policy observations before login. The
installed service must inherit the unchanged Apple descriptor, defer offline,
and leave the application config absent. This does not replace the separate
bounded real-Apple acquisition test.
The policy case starts the installed companion/CLI with NM/UPower peers on a
separate private bus via the standard `DBUS_SYSTEM_BUS_ADDRESS` environment.
It checks each connection/power toggle, metered VPN, offline state, pause and quality allowance
at the actual planner, manual completed acquisition while disallowed, then
automatic fill after allowing it. It never impersonates peers on the system bus.

Cache and locker are the same composite real-lock acceptance, on the selected
nested compositor. They use the installed supervisor, package bundle and native
plugins, hold the smallest fixture payload during the first lock, complete it
while a password draft remains, and require first-episode solid/next-episode
rendered-frame recency plus real PAM unlock and desktop input. They also exercise
reader-pinned pruning/cap reduction across service restart, reclamation after
unlock with the last fallback retained, cached rendering with a stalled/absent/
crashed companion, and explicit empty-source suppression. No locker is killed
for cleanup. A failed ordinary unlock retains the existing BLOCKED latch.

The explicitly authorized real-provider case is separate, never registered in
portable CTest or invoked implicitly:

```sh
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case apple-one --backend niri
```

It uses a fresh isolated paused profile with the shipped Apple descriptor and
an explicit 1080 source ceiling, manually fetches exactly one clip, then verifies
its key and length against all eligible candidates sized by the production
selector/HEAD-range implementation. This second sizing pass downloads no clip
bodies. It requires next-lock rendered-frame recency, ordinary PAM unlock and
cached playback with no companion/activation available. The fixture automatic
test and controlled inherited-default tests prove autonomous/default behavior;
the real-provider test deliberately does not permit unattended catalogue fill.
Full lock-window captures use the VM's unlocked outer niri session, since a
locked compositor may prohibit screencopy. All working captures stay under
`$ROOT/results`; final reviewed full screenshots are delivered separately.

Inside the owned VM's Wayland session, after building the tests:

```sh
python3 Tests/test-power-controller.py --build "$ROOT/build/debug/aerial-tests"
```

This cold-loads the real Quickshell controller/context and native service using
a test-only QML plugin whose constructor selects the private peer bus. Only PAM
and the compositor boundary are synthetic; no native lock is acquired. It
checks abort-before-synchronous-success, retained draft/selection, blocked
submission, literal inhibitor projection, hibernate dispatch/status/resume and
external Release retiring an unsent transaction. It is not real-logind policy,
multi-output or physical sleep/shutdown proof.

`power-actions-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --backend niri
--case <case>` adds installed-lock and real-login1 acceptance. Launch it through
the recorded active graphical session's spawn path, not an SSH/root subject.
Cases are `themes`, `controller`, `outputs`, `policy`, `inhibited`, `error` and
`supported-{suspend,hibernate,reboot,poweroff}`. The theme wrapper observes the
public context and measured named controls; it never replaces the system bus.
Secure coverage, absence of power-triggered release, and ordinary independent
PAM cleanup are recorded in filtered logs. It does not capture lock surfaces.
Visual evidence is a separate normal-window render of actual themes with a
scripted context, not a capture of the live lock.

Prepare the operator manifest and a TMPDIR-only workspace-local wtype at
`$ROOT/tools/bin/wtype`, then prepare credentials inside that disposable guest:

```sh
sudo python3 Tests/power-actions-vm-fixtures.py --root "$ROOT" --vm-record "$VM_RECORD" prepare
python3 Tests/power-actions-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --backend niri --prepare
```

The root fixture helper validates the recorded DMI UUID and caller/workspace,
saves the original account line root-only, and owns only its temporary PAM,
other-user session and tester/action-scoped policy files. Policy checks include
systemd's `set-reboot-*` implication paths; the original installed policy is
never edited. `policy restore` removes those fixtures; after all lanes, run
the helper's `restore` operation to restore the original account line exactly
and remove the credential file. Never copy credentials into evidence.

Terminal cells publish pre-dispatch records before the OS can terminate the
driver. An external UUID-bound VM operator must independently attest changed
boot ID, shut off, or kernel PM entry/exit with the same boot/lock after resume.
SSH loss alone is not success. Unsupported hibernate is `UNAVAILABLE`. Masked
targets may make Can* refuse before dispatch: that is unavailable/denied, not
a passed real dispatch-error cell. Persistent live-lock failures use BLOCKED;
there is no automatic locker kill or external Release to manufacture success.

`auth-helper` runs the actual exec worker against a test-only PAM module in a
private config directory. It covers batched info/error/hidden/visible prompts,
empty and newline responses, rejection, max tries, errors, abort/EOF, malformed
and oversized input, crashes and killing a stalled module without account edits.
`auth-context` drives the production native owner against a process fixture:
fragmented/malformed/truncated/extra output, success followed by crash, prompt
and echo state, abort/restart, byte limits (including UTF-8), exec failure and
child reaping. Neither test substitutes for real pam_unix and installed-locker
acceptance. See `native/auth-protocol.md` for the transport and security boundary.

`auth-timezone-shell.qml` is the real-session old/new deadlock comparison, not
a portable/offscreen test. In the owned VM, prepare an auth-only pam_unix service
named `aerial-auth-timezone` without account lockout, and load the fixture through
the production runner (the same shell-root Loader pattern as `test-lock-state.py`).
Preload the test build's `libauth-timezone-hammer.so`. Its four threads hammer
`localtime_r` only in qs, never in the exec helper. Set
`AERIAL_TEST_AUTH_BACKEND=old` for PamContext, or `exec` for AuthContext;
`AERIAL_TEST_AUTH_ITERATIONS` defaults to 100. A rejection must reach QML within
10 seconds. The fixture aborts its own conversation and exits 3 on a stall;
all timely rejections exit 0. Preserve the old red run and every new latency,
then restore the operator's authentication fixture. No lock is acquired.

`python3 Tests/test-lock-state.py` runs the real Quickshell Lock controller
with synthetic PAM in an owned VM's Wayland session, without engaging a lock.
Build with `make` first and set `TMPDIR` to the disk-backed workspace. It checks
the exact prompt/failure/success transition sequence and absence of synthetic
passwords from the complete output, with verbose logging both off and on.
Like the lifecycle fixture, this is separate from the portable offscreen gate;
real PAM and compositor release still need a real-lock cycle.

`python3 Tests/test-lock-release-state.py` loads the actual production shell and
Lock controller with an injected native-state boundary. No native lock is
acquired. Zero, one and duplicate release notifications must each yield one
unlocked event and natural exit 0. Late state-only release must complete on the
backstop's direct observation. A still-locked or still-secure boundary must emit
no unlocked event and exit 1 through the request-armed backstop. The fixture uses
the guest's login service only for startup validation; it never starts a PAM
conversation. It also requires the Lock's context to remain live until the
release call returns, and warning-free release/exit for each notification mode;
the unconfirmed cases still require the backstop's operational warning.

`python3 Tests/test-shell-startup.py` uses the same real-Quickshell production
shell loader with a synthetic native lock endpoint. Missing/malformed bundled
schema must exit 72 without locking; malformed user configuration must retain
the normal defaults/release path, and intentional PAM-probe refusal must exit 0.
The separate `emergency-integration.py --root "$ROOT" --vm-record "$VM_RECORD"
--backend niri --case startup-schema` lane copies the installed bundle and damages
only its schema. It requires production exit 72, immediate emergency engagement,
wrong-answer rejection, real PAM release and restored desktop input. Both drivers
run only in the prepared owned VM; neither has been added to portable CTest.

`auth-handoff-vm.py` exercises the staged production supervisor/runner on the
owned guest's actual two-output niri DRM session, using the normal pam_unix
fixture and workspace-local TMPDIR-only wtype. Run both daemon modes:

```sh
python3 Tests/auth-handoff-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --ime none
# Start the guest's native Wayland fcitx5 daemon, then:
python3 Tests/auth-handoff-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --ime fcitx5
```

It covers zero-output startup/return/flap, wrong-then-right, immediate/waited
entry, focused-output removal while typing, zero outputs and flapping mid-draft,
and a theme file edit while locked (live reload remains disabled). Password
halves must join into the exact correct password and authenticate on the first
correct submission, with no extra PAM prompt, retry or external release. Each
case observes compositor release, natural supervisor exit and desktop input.
A failed case remains failed even if explicit supervisor Release cleans it up.
The observer wraps the actual Macintosh theme and waits for its nominated editor
to regain native window/input focus after remapping. An output-on IPC reply alone
does not mean the lock window can receive keys. A parked observation precedes
return, and no credential contents or lengths enter those readiness markers.
Portable model/ThemeHost tests additionally reject competing/stale nominations
and submissions whose writer generation changed during or after flushing.
`tst_auth_recovery.qml` requires typed submission after rejected promotion,
promoted-candidate teardown, fallback pinning and claim timeout. Elective theme
replacement cannot globally block an otherwise usable active editor. The native
`native-authority-handoff` case reproduces an unfocused TextInput retaining an
empty-preedit composition flag, then submits the existing draft without an extra
repair edit. It checks the native flag was not committed/reset during transfer.
`native-authority-same-writer-recovery` keeps a real preedit active while
recovering the already-selected fallback: context submission must remain blocked
until natural completion, then consume the exact committed response.
`test-auth-handoff-driver.py` verifies failure-safe cleanup and result persistence
with synthetic log content, including credential-check and cleanup errors.

One layout serves these tests and the VM drivers below: a workspace `$ROOT`
with the tree under test at `$ROOT/src/aerial-lock` and the test build at
`$ROOT/build/debug/aerial-tests`.

```sh
make -C "$ROOT/src/aerial-lock"
cmake -S "$ROOT/src/aerial-lock/Tests" -B "$ROOT/build/debug/aerial-tests" -G Ninja \
  -DAERIAL_LOCK_SOURCE="$ROOT/src/aerial-lock"
cmake --build "$ROOT/build/debug/aerial-tests"
ctest --test-dir "$ROOT/build/debug/aerial-tests" --output-on-failure
```

`supervisor-hyprland` runs the actual supervisor with a fake hyprctl and stub
locker on a private bus. It covers Lua/legacy provider selection (including old
versions without status), exit-0 semantic rejection, malformed status/read-back,
wrong effective values, failed cleanup and re-ensuring after failure or reload.
No compositor, authentication or unlock request is used. Real crash/relock and
PAM acceptance still require the owned Hyprland VM lanes.

`make` comes first: `supervisor-session` uses the built supervisor. The portable
set covers native input and editor migration, the BLOCKED latch, supervisor
session scoping and engagement-confirmed duplicates (waiting while engaging, a
dead locker's lost confirmation, ignored foreign reports, never-engaging and
failing supervisors, and `dbus-test-tool` name owners that do not answer or
answer malformed; it also uses `busctl`), pre-engagement/monitor/mixed and
engaged-then-abnormal supervisor outcomes, literal shell
operands, incremental build configuration, driver wait ordering, media-failure
fallback (an injected core failure; `media-fallback-render` needs a platform
that renders video, e.g. inside a nested compositor: it is reported as skipped
only on the `offscreen`/`minimal` Qt platforms or a non-OpenGL Qt Quick
backend, and fails anywhere else if video does not start) and output-selection
policy. `-DAERIAL_LOCK_VM_RECORD=<manifest>` adds the `owned-instance`
regression for a prepared VM (below).

`build-config-paths`, `build-config-dev`, `build-config-flags`,
`build-config-install` and `build-config-lto` run the original incremental sequence
as focused CTest cases. They share one owned workspace through chained fixtures,
retaining objects rather than repeating setup builds. CTest adds prerequisites
and `build-config-cleanup` even when selecting a
middle case, for example `ctest --test-dir "$ROOT/build/debug/aerial-tests"
--output-on-failure --timeout 300 -R '^build-config-dev$'`. Cleanup runs after
failed setup too. Each make and phase prints its duration and build/codegen work.
`python3 Tests/test-build-config.py .` still runs the entire sequence standalone
and removes its private workspace on exit.

`build-config-flags` changes flags once across all native targets and checks every
object was rebuilt. The subsequent compiler/launcher permutations target only
`settings/aerial-settings` and its shared-client dependency: these check the
Make-to-CMake flag bridge by inspecting recorded compiler flags in both artifacts,
and assert that unrelated native objects were not rebuilt and that InterActive's
compile commands did not change. A test-only CMake project include pins the flags
and launcher only for the vendored InterActive subproject. The settings app still
links the real libraries; the paths, install and LTO phases use the normal vendor
build configuration.

`build-config-lto` rebuilds every native target with LTO. On Arch it sources
`CFLAGS`, `CXXFLAGS`, `LDFLAGS` and `LTOFLAGS` from `/etc/makepkg.conf`; elsewhere
it uses a minimal optimized LTO build. This exercises Qt's protected-data-symbol
contract at final link, as well as compilation, and checks the rebuilt idle
executable's effective config. Existing path-change, no-op and compiler-flag
invalidation checks still run first. The linked auth consumer must select the
checkout helper for `make dev`, remain unchanged on another dev build, then
rebuild with the installed helper path on `make install`. This also exercises
a checkout path containing spaces; only the copied dev launcher is stubbed in
the portable fixture. Staged installs check the unit generated
from `systemd/aerial-idle.service.in` with the default prefix, `/usr/local`,
and an explicit `BINDIR` override: `ExecStart` must name the installed binary
without `DESTDIR`, the unit must have mode 644, and uninstall must remove the
payload in each layout.

`supervisor-release` uses a private bus and stub direct-child runners to
observe exactly `release\n`, pending engagement, D-Bus/SIGUSR1 parity,
idempotence, no respawn after clean or abnormal release, a waiting duplicate's
SIGUSR1 immunity (exit 0/4 unchanged), and the child's unblocked SIGUSR1 mask.
Its terminal probe pumps the production Supervisor after normal episode
completion, without entering `app.exec()`, to check the actual
`org.aeriallock.Supervisor.Error.NotLocked` reply for ended/failed states;
there is no product test switch. Offscreen `tst_engagement_report.qml` checks
the exact command and one-warning policy at the inactive transport boundary.

`supervisor-output` uses a private bus and command-synchronized child to check
stdout and stderr visibility while the child is alive, direct file-descriptor
inheritance and supervisor RSS after finite output volumes. The child waits for
the next command after acknowledging each completed write; neither liveness nor
the memory assertion depends on a timed output burst. Both checks also run
through a Python interpreter symlink whose path contains spaces, exercising
the fixture wrapper's argument quoting.

`idle-config` compares the idle reader's `--print-config` output with the
actual native `LocalConfig` facade for shared fixtures: missing,
partial, full and invalid objects/fields, extra keys and timeout bounds.
Both idle fixtures set `AERIAL_LOCK_SHELL` to the source tree, so no installed
`/usr/share/aerial-lock` is needed. This variable selects both the supervisor's
shell directory and aerial-idle's bundled `Config/defaults.json`; unset or empty
uses the compiled `DATADIR`. `idle-shell-dir` builds with a private compiled
bundle, observes a different timeout from a scratch shell override, checks unset
and empty fallback, reads the source bundle and rejects an unavailable override.
`idle-logind` uses private system/session buses, fake login1/systemd peers and
the real supervisor with a stub runner. It checks lock deduplication, unlock
forwarding, real inhibitor-FD lifetime through confirmation/deadline/resume,
login1 replacement (including replacement without an old resume and failed
state snapshots), bypass-started locks, typed transient-unit arguments and
detached process ancestry. A controllable State peer holds replies until actual
inhibitor closure or a resume-acknowledging Inhibit call; deadline, zero-budget
and resume cases require one eventual launch and no duplicate on the next sleep.
The fake systemd merges its explicit manager
environment with the unit's `Environment`, then applies `UnsetEnvironment`
after parsing all properties. A stale manager shell override is replaced by a
nonempty daemon override or removed when the daemon's override is unset/empty,
and a stale `WAYLAND_SOCKET` never reaches the lock;
the unset property must have D-Bus type `as`. Divergent manager cases also check
present/empty/absent XDG roots and PAM overrides through the launched child's
production config-path and emergency-auth readers. Unrelated manager variables
remain private to unit launches; detached launches retain their own inherited
variables, including non-text bytes. Both launch paths
check the shell override seen by the launched process and the supervisor's
actual shell operand, including unset/empty compiled fallback without `/usr`.
Relative `.` and paths containing `..` are resolved against the daemon's cwd
once, then reach both child launch paths as the same absolute, cleaned path.
The relative-bundle print-config probe observes its distinct timeout, and a
direct supervisor caller also checks relative operand normalization.
Daemon termination must leave the independent
lock alive. Each policy switch and compositor-disconnect exit are covered.
Private runtime sockets use a shared short namespace under `TMPDIR`, with
encoded-path length preflight before launching a fixture.

Cross-process file receipts and runner markers use `fixture_files.publish`:
write and close a dot-prefixed temporary file beside the target, then rename.
Existence and marker globs therefore expose only complete snapshots. Journal
appends serialize replacement snapshots with a separate lock, preserving every
record even if runner generations overlap. Empty control markers carry no payload;
streaming logs are read for content, never treated as complete on existence.
The C++ idle peer uses flushed newline events, not file receipts. The native
BLOCKED probe already publishes its JSON with `QSaveFile::commit()`.
`fixture-publication` pauses the actual generated idle runner after open and
before write, observes target absence, then verifies exact release bytes. It
also checks journal replacement visibility and failed-publication preservation.

## Real-session integration drivers

The [KVM CI platform](vm/README.md) rebuilds a pinned official Arch cloud image
with niri. `VM niri smoke` keeps its short manual groups and optional
master image publication. The separate `VM acceptance` workflow freezes and
runs master's four software-capable niri group slices (12 cells), then requires exact coverage in one
combined result. Dispatch it on demand or with `purpose=before-release` on the
candidate before tagging. It uses configurable QEMU/SSH identities and the owned
manifest below, not Ark-specific settings. Native niri writer-handoff, panel and
power groups, plus all Hyprland acceptance, remain manual pre-release runs in
GPU-backed Ark VMs. CI is not their proof; see its matrix and manual procedure.

Stock wtype 0.4 writes its keymap to a hardcoded shared temporary path, ignoring
`TMPDIR`. For disk-backed-only guest testing, put a workspace-local build with
the TMPDIR-only tempfile patch first in `PATH`; preserve its source, patch and
binary hash with the operator evidence. No system wtype replacement is needed.

`run-remediation.sh` (→ `remediation-driver.py`), `launch-integration.py` and
`nested-launch-integration.py` run real locks with real PAM inside owned nested
compositors (or a recorded native DRM session) of a disposable test VM. They
never run on a desktop session. Every run takes `--root <workspace>` and
`--vm-record <manifest>`.

Workspace layout under the root: `src/aerial-lock` (the tree under test),
`build/debug/aerial-tests` (built exactly as in "Native tests" above), `stage`
(`make -C "$ROOT/src/aerial-lock" install DESTDIR="$ROOT/stage"`), `run`,
`results`, `media`. `ROOT` below names that disk-backed guest workspace and
`VM_RECORD` its operator-produced manifest.

```sh
bash Tests/run-remediation.sh --root "$ROOT" --lane debug --vm-record "$VM_RECORD" \
  --backend niri --case unlock --cycles 50
```

Cases: `cold-load-and-media-fallback`, `prompt-state`, `negative-auth` (run it
once; it counts against the account's lockout), `unlock`, `early-unlock`,
`screenshot-overlap`, `connection-loss` (`--exit-budget-ms 250`),
`sampling-scale` (`--resolutions 240,1080,2160 --transitions 100
--sample-seconds 5`), `sampling-soak`, `panel-failover` (Hyprland,
`--outputs 3 --hyprland-virtual-outputs`) and, on `--backend niri-drm`,
`desktop-input-control` and `panel-zero-outputs`.

The Hyprland virtual-output lane uses stock render-backed headless outputs; it
proves lock behavior on virtual outputs, not physical-display presentation.
`virtual-pointer-probe` uses the version-2 wlr protocol in `virtual-pointer.xml`
(upstream MIT notice retained). Native input is distinct from Qt synthetic
events and from real platform IME composition. Passwords reach the locker only
through stdin of the input tool; protocol traffic is filtered before anything
is written to disk.

Stock Fcitx visible-echo candidate popups and nested Hyprland synthetic input
remain [known limitations](../docs/reference.md#known-limitations). A portable native-input probe exercises injected
Qt IME events, not a real platform candidate popup. Do not conflate those results.

A failed locker that is still running is never killed: the driver writes a
`run/BLOCKED.json` / `run/blocked-qs-*.json` latch, keeps its compositor and
refuses later runs until someone inspects it. `--recover-owned-failures` allows
recovery only when the manifest also carries a matching
`recovery_authorization`; a failed attempt stays failed.

`connection-loss` runs the guard cases through a byte-preserving relay that
cuts only the locker's first Wayland connection: blocked-GUI, logger,
video, retirement and exit-trap cases must exit 70 within 250 ms; arming and
monitor fault injections exit 72 and 71 respectively. The supervisor's
`supervisor-failures` regression checks pre-engagement, monitor and mixed
attempt outcomes and every pre-exec runner failure (exit 72): exhausted guard
failures exit 3 and never claim a screen state the supervisor cannot know. All fault hooks live in test-only
preload libraries; the product has no fault or debug-exit setting.

`sampling-scale` checks the original budgets (RSS ≤ 1 GiB, FDs < 75 % of the
limit, MemAvailable ≥ 25 %), that the private frame directory never holds more
files than there are outputs, and that the shared `/tmp` is unchanged.

`launch-integration.py --root "$ROOT" --vm-record "$VM_RECORD"` checks the
staged installed supervisor, same-PID runner, real-PAM unlock and failed starts
(missing runner/plugin, arming and monitor faults). A duplicate supervisor for
the same session runs beside each on a private bus: beside the real lock it
must report waiting while engaging and exit 0 only after the locker's
confirmation; beside each failed start it must exit 4. `--stage` can select a second
install prefix inside the workspace. `nested-launch-integration.py` checks the
development template with `--backend niri --vm-key` (emulated guest keyboard)
or `--backend hyprland --ipc-control` (compositor spawn path, not native keys).

`surface-input-integration.py --root "$ROOT" --vm-record "$VM_RECORD" --case <case>`
requires a recorded native niri DRM session with two mapped outputs. Niri's
nested winit backend has only one output and cannot reproduce output hotplug.
Run each of `non-panel`, `hotplug`, `fast` and `compose`. These cover ordinary
non-panel input, output removal/re-addition, native typing across at least ten
focus transfers and stock Fcitx inline dead-key composition at focus-out. The
inline engine avoids the documented unsupported CJK candidate-popup path. Each case observes
the pinned panel's exact synthetic draft before stopping diagnostics, then real
PAM unlock on the non-panel surface, natural exit 0 and desktop input. The QML surface
suite covers selection, masking, consume/clear, busy/limit/tuning behavior,
immediate first-key authority, gesture cancellation, rapid focus roundtrips and
both theme-handoff orders; the native-input probe adds two real QQuickWindows
and the native commit-before-focus-in ordering, including a key delivered
before native focus-in. `surface-input-filter` separately checks scope, FIFO,
exactly-once replay, key metadata, the 64-event/250-ms bounds, count-only logging,
destruction cleanup and non-interception of input-method events. Real platform composition and
fast cross-output input are exercised in the real-session driver.

`native-authority-natural`, `native-authority-empty-state`,
`native-authority-same-window` and `native-authority-focus-out` exercise the
actual editor-to-shared-draft path
with two QQuickWindows. They cover normal focus-out commit, the empty residual
composing state from the stock Mozc type/Escape reduction, immediate incoming
authority and exactly-once first-key publication, and same-window replacement
waiting for natural completion. The focus-out case observes current activity
before an incoming editor exists, while leaving Qt's residual flag untouched.
These are public Qt event surrogates, not real
platform-IME proof.

`native-input-sink-panel` injects public `QInputMethodEvent` preedit/commit
events into the actual editor. It attaches the panel to a composing sink's
native window and checks retained native focus, writer/generation and preedit,
continued composition, no submission on composing Return, one commit revision,
then panel authority. The QML suites check fallback/theme declarative focus,
pending-focus cancellation, writer retirement and commit-with-new-preedit ordering. These are synthetic Qt
editor-contract checks. Real Fcitx/Mozc sink-to-panel composition is the IME
experiment's M3 regression after rebasing onto this fix; master cannot provide
that proof while its stock candidate-popup limitation remains.

The staged launch driver also cold-loads a real locker for each D-Bus
`Release()` and documented `pkill -USR1 -f '^aerial-lock-supervisor'` route:
it observes `unlock_and_destroy`, supervisor exit 0 without respawn and desktop
input afterwards. `lock-release-shell.qml` adds a real QML lock with a
synthetic in-flight PAM endpoint: release must abort PAM before synchronous
completion, clear pending state, emit `unlocked()` once and destroy the Loader
tree through the normal path. This is the Lock.release() QML regression;
offscreen shims do not substitute for the real session-lock lifecycle.

The same staged driver exercises five-second inactivity locking and a real
visible-surface idle inhibitor: no lock for 15 seconds while inhibited, then
lock within 10 seconds after the probe exits. Each leg uses an independent
owned compositor cycle, observes real lock confirmation, authenticates through
PAM, observes clean exit and checks desktop input afterwards. These nested
checks do not replace real-session service restart, logind or suspend checks
in the disposable guest's own graphical session.

Prepare authentication fixtures only in the disposable guest. Save original
credentials root-only before changing them, pass fixture secrets through stdin,
and restore the original credentials byte-for-byte afterwards. Do not persist
passwords or unfiltered protocol traces in evidence. Capture full screenshots
from the nested compositor into the guest's disk-backed artifact directory.

## Owned manifest

A mode-0600 JSON file under `<root>/run/`, owned by the caller, written by the
operator who prepared the VM. `owned_instance.py` validates it before any
launch or control and refuses every mismatch; there is no fallback.

| # | Field | Content |
|---|---|---|
| 1 | `version` | `1` |
| 2 | `host`, `domain`, `base_domain` | VM host, the disposable test domain, and the prepared base it was cloned from (which is refused as a target) |
| 3 | `uuid`, `mac` | Domain UUID and MAC; the MAC must be present in the guest |
| 4 | `host_identity` | `{uuid, mac}` as observed from the host's hypervisor |
| 5 | `guest` | `{user, uid, boot_id}` of the current boot |
| 6 | `paths` | Absolute `root`, `source`, `build`, `stage`, `run`, `results`, `media`, all inside `root`, caller-owned, no symlinks |
| 7 | `ownership` | `{task_created: [root, …], pre_existing: []}` |
| 8 | `source_freeze_identity` | SHA-256 identifying the delivered source snapshot |
| 9 | `source_files` | `{relative path: {sha256, mode}}` of the tree under `paths.source` |
| 10 | `current_source_identity` | SHA-256 of `json.dumps(source_files, sort_keys=True)` |
| 11 | `binary_hashes`, `binary_source_identity` | SHA-256 of each built/staged binary the drivers execute, and the source identity they were built from |
| 12 | `session` | The outer compositor: `process {pid, uid, starttime, executable}`, `backend`, `runtime`, `wayland` and `ipc` listener identities (from `owned_instance.session_identity`) |
| 13 | `environment` | `XDG_RUNTIME_DIR`, `WAYLAND_DISPLAY`, `NIRI_SOCKET` of that session |
| 14 | `initial_outputs` | Mapped output names at preparation time |
| 15 | `pam_fixture` | `{prepared, uuid, uid, operator_session, service, secret_file}`; the service file is exactly `auth required pam_unix.so`, the secret is `<run>/pam-fixture-secret` (0600) |
| 16 | `recovery_authorization` | `null`, or `{uuid, mode: "recover-owned-failures", user_approval_reference}` |

Any source transfer invalidates the binary hashes: rebuild and re-record them
before a product run.
# Companion locker notifications

`companion-hint` exercises the actual native one-way client, with a nonreplying
private-bus peer and direct libdbus inspection of NO_REPLY_EXPECTED/NO_AUTO_START.
The common profile predicate excludes each changed XDG root or dev bundle from
activation. `companion-owner` also supplies an activatable marker executable and
requires a custom-profile CLI invocation not to launch it.

`serviceCliRestart` replaces the actual service while a waiting CLI is stopped.
The same-profile row requires its resumed durable job result; a different-bundle
owner sharing that job store must instead produce ProfileMismatch. CLI job and
status observations use the verified unique owner, not an unchecked well-known
name after replacement.

After the identity-bound prepare step, this incremental installed gate proves
cached managed playback, a post-engagement output-height hint, local decoded-frame
recency and the service's matching recency update, plus ordinary PAM unlock:

```sh
# Inside your owned test VM on ark, ROOT/TMPDIR/VM_RECORD as above.
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case playback --backend niri
```

This is not the held-transfer/next-episode locker acceptance. Recency reuses the
existing selected background's decoded-frame observation; it is not inferred
from a playlist filename or `hasVideo`. Failure/retired screenshot transactions
cannot emit that observation, and reports never activate an absent companion.

## Companion installation and activation

`companion-install` stages the current build without changing its configuration,
checks the dbus unit/description and relative vendor wants link, then activates
the actual companion through a conventional private dbus-daemon. The private
descriptor remaps only Exec to the built executable. It uses explicit empty
sources and verifies that the owner retires on bus loss. `build-config-install` repeats
the layout assertions for the default prefix, `/usr/local`, BINDIR override and
Arch LIBEXECDIR, including staged uninstall.

The installed identity-bound gate is separate:

```sh
# Inside your owned test VM on ark, with disk-backed ROOT/TMPDIR and current record.
python3 Tests/companion-vm.py --root "$ROOT" --vm-record "$VM_RECORD" --case activation
```

It creates one task-only account with a loopback source before its first login,
opens an actual machinectl login and observes the vendor-started unit before any
activatable CLI call. The installed service must acquire the smaller of two
reordered fixture clips first and then fill both. A new masked manager must not
start it; after unmasking, the CLI must activate the installed dbus-broker/systemd
route, and explicit start-now must work. The unmodified installed descriptor is
also exercised on a standalone private daemon. The account, sessions and manager
are retired by the fixture helper; tester's desktop and linger setting are not
changed. This is not no-config Apple inheritance or installed-package no-start
proof: those remain separate acceptance cases.

`companion-http` uses a real loopback HTTPS server and throwaway test CA/leaf
certificates. The actual HttpOperation runs with an injected DNS/TCP transport;
Qt still validates the original hostname and request-local chain. It proves
normal trust first, scoped Apple fallback, hostname rejection, custom-host
rejection, no fallback leakage over redirects, same-host revalidation, downgrade
rejection and the redirect bound. Production requests do not reuse pooled TLS
state, so failed normal trust cannot poison the explicit fallback attempt.
Each wire attempt owns a fresh manager/connection pool, including redirects and
trust retries. The fixture verifies distinct attempt identities; negative cache
expiry does not isolate pools on Qt before 6.12. Certificates are generated for
each test run. Neither this fixture nor default-source acquisition changes
system trust/DNS.

### Bounded December TLS investigation

Run only inside the assigned project VM, with `TMPDIR` on its disk-backed
workspace and the default-profile `aerial.service` masked. `december-tls-probe`
links the production `HttpOperation` and `HttpTransport`; its factory replaces
only DNS/TCP routing with loopback, retaining hostname and chain verification.
No external requests, system trust changes or `ignoreSslErrors` are used.

The named driver checks cycle through normal downloads, scoped Apple CA retry,
same-host redirects with renewed CA retry, custom-host CA rejection, and a real
Digest/MD5 challenge rejected by the service's noninteractive HTTP policy.
Each batch creates and destroys its operations/transports,
requires the exact body/error and attempt count, verifies unchanged default
trust, and drains deferred deletion to require zero managers and replies. Two
concurrent Qt hash workers exercise SHA-256, MD5 and authenticator construction.
Each probe process alternates serial and concurrent batches, including in a
duration-bounded run. Optional repeats also cover fresh processes. The duration
stops admission at a completed batch; the outer watchdog allows cleanup and
bounds a stuck investigation, not acceptable response speed.

After the normal guest build (`B` is its test build directory):

```sh
QT_QPA_PLATFORM=offscreen ctest --test-dir "$B" --output-on-failure -R '^december-tls-'
QT_LOGGING_RULES='qt.network.ssl.warning=false' \
  python3 Tests/december-tls.py --binary "$B/december-tls-probe" \
  --output "$ROOT/results/tls-current" --seconds 1800
```

Retain every sample log and the driver exit status. `TLS_RESULT valid=1` means
all admitted batches completed with expected outcomes and no surviving
managers/replies. `TLS_WATCHDOG`/exit 124 means an incomplete
sample; only earlier complete batches in its `TLS_PROGRESS` lines are counted.
Failures or signals are not successful samples. Never infer absence of a race
from this bounded run. Preserve a matching core plus all-thread backtraces and
loaded build IDs before any fix; a clean libcurl control does not clear Qt.

For a version comparison, build this target separately against a coherent
archived Qt toolchain and its matching OpenSSL backend in a private guest
prefix, without downgrading the guest desktop. Record `TLS_LANE`, ELF build IDs,
`ldd` and actual process mappings; reject a lane if it loads the wrong Qt/TLS
backend. Record unavailable lanes and unrelated transitive libraries explicitly.
The original incident was Qt 6.12.0-3 / OpenSSL 3.6.5-1. Qt 6.12.1 contains
QTBUG-148575, but a clean patched lane alone cannot show it fixes this incident.

`inheritedDefaultAcquisition` uses the unmodified shipped descriptor and no user
config, injects only loopback routing, then observes small-before-large payloads,
probe-validated indexed objects and no config seeding. `compatibilityFrontend`
runs the actual shell frontend, CLI and service, with paused automation: it
checks per-source limits, ready-file reuse, no config writes and exits 0/1/2.
These portable gates do not replace fresh installed login or rendered next-lock
acceptance.
