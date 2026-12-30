# Changelog

Notable user-facing changes are recorded here, following
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [0.6.0] - 2026-12-30

[Compare v0.5.4 and v0.6.0](https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.4...v0.6.0)

### Added

- **Lock screen > Turn off monitors while locked** lets Aerial play for a time
  you choose and then puts the monitors to sleep, on niri, Hyprland and Sway.
  It is off by default. If swayidle, hypridle, Atmosphera, Noctalia,
  DankMaterialShell or Caelestia already turns your monitors off, the setting
  is unavailable and names the tool.

### Fixed

- Wake the monitors after Esc turned them off on Hyprland and Sway. With their
  default settings the screen stayed black. Any key, click, touch or pointer
  movement now wakes them, and so does unlocking without input, for example
  with a fingerprint.
- Close the wide gap before "AM" and "PM" in the lock screen clock.
- Settings warns before overwriting a change that was made elsewhere while a
  save was being retried.
- Activity closes a source's connection problem once the source answers, even
  when the cache is full.

## [0.5.4] - 2026-12-26

[Compare v0.5.3 and v0.5.4](https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.3...v0.5.4)

### Added

- **Lock screen > Message** shows your own text on the lock screen, such as
  "Authorized users only" or a password hint. Choose whether it shows always,
  with the password box, while typing or after a wrong password. Each bundled
  theme places it differently. Edited copies and custom themes need to add the
  new `LockMessage` component to show it.
- Custom themes can use `clock.monthDay`, a date without the weekday.
- Activity has a **Retry** button after its history could not be read.

### Changed

- Clockwork shows the weekday once instead of repeating it in the date.
- Long dates no longer include the word for "year" in languages that add one,
  such as Russian, Ukrainian and Latvian.
- Overview names the unit of used storage when it differs from the limit's.
- The clock font picker is shown only for themes that draw a clock, including
  custom ones.
- The README now focuses on using Aerial. Technical details moved to
  `docs/reference.md`.

### Fixed

- Draw nothing while the monitor is off. The lock kept drawing about one frame
  per second, which kept the GPU awake. The key that wakes the monitor is
  still part of the password.
- Turn off the monitors with Esc on Hyprland with a Lua configuration.
- Keep a confirmed unlock when the compositor exits right after it, and reject
  an unlock report that is followed by other data.
- `aerial-locker` keeps asking a supervisor that does not answer, no longer
  fails a request whose launch is only unconfirmed, and never applies a late
  launch result to a newer request.
- Video stills on battery stay for their whole segment, and video continues
  from the picture on screen when power returns.
- Repair a damaged activity log instead of blocking the whole history. Keep the
  activity of every finished job, in the order the jobs ended, and report
  read errors in the app and in `aerialctl activity`.
- Wait for enough free space for a whole cache operation before retrying it,
  and clear a source's connection failure once the source answers.
- Restarting the content service no longer fails now and then because a stuck
  helper process still holds the profile.
- Resetting a theme keeps your copy if it changed after the question was asked.
- Keep room to type in tall Minimal password fields.
- Settings: name the storage and speed rulers for screen readers and save their
  steps, open the window for tray actions that lead to a page, and point the
  links in About at the current repository.
- Lock from an installation path that contains a colon.

## [0.5.3] - 2026-12-18

[Compare v0.5.2 and v0.5.3](https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.2...v0.5.3)

### Added

- Enable `aerial-locker.service` to use Aerial as Atmosphera's locker.
  It implements `app.atmosphera.Locker1` v2 so Atmosphera can confirm the
  lock before suspend and observe an authenticated unlock.
- The bundled **Minimal** theme shows only the background and optional video
  details until you type. The password field hides again when empty.
- **Lock screen > Background > Show video stills on battery** replaces
  continuous video playback with one still per timed caption segment, or
  one still for the whole clip if it has no timed captions.

### Fixed

- Respect the free-space reserve during cache publication and retry deferred
  poster, still, and brightness backfill once space is available.
- Keep loaded Activity pages current as history changes. Preserve color
  drafts when Settings cannot save, and keep concurrent edits to other
  settings intact.
- Preserve Wayland environment values in detached lock launches and cover
  smaller password limits in authentication and emergency-lock tests.
- Keep `aerialctl` and the content service on the same API version, and prefer
  caption positions with enough room for a full line.

### Changed

- Failed `vm-acceptance` slices can be rerun without rerunning the passing
  slices.

## [0.5.2] - 2026-12-16

[Compare v0.5.1 and v0.5.2](https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.1...v0.5.2)

### Added

- On niri, Hyprland and Sway, press and release Esc with an empty password
  field to put the monitors to sleep. Esc still cancels a power confirmation
  or clears typed password text first.

### Fixed

- Preserve lock requests across suspend and use the same UTF-8 byte limit
  in the password field and PAM helper.
- Use the system font for the Macintosh theme's date and clarify service
  and download messages on Overview.
- Keep color drafts when closing Settings to the tray, refresh edited theme
  previews, and preserve custom idle durations.
- Check the configured free-space reserve before writing download previews
  and report cleanup failures. Clear stale download speed readings and keep
  loaded Activity pages when newer entries arrive.

## [0.5.1] - 2026-12-13

[Compare v0.5.0 and v0.5.1](https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.0...v0.5.1)

### Added

- Settings shows live previews of user themes alongside built-in themes. Edit
  a built-in theme by making a user copy, or reset an edited copy to the original.
  Random theme selection includes user themes and keeps your fixed selection.
- The background color picker offers a color plane and hue strip, Hex and RGB
  input, a live preview, dark tones, and recent colors.
- **Lock screen > Background** lets you turn video off, keep it off on
  battery, and choose the first picture to try. Settings explains which steps
  it skips. Managed downloads get full-size video stills, including older clips
  as the service backfills them.

### Changed

- The picture chain tries Video still, Desktop wallpaper, Image, and Color in
  order, starting at the selected step. If desktop wallpaper is unavailable,
  Aerial tries your chosen image before falling back to color. Saving a color
  no longer changes the starting step.

## [0.5.0] - 2026-12-12

[Compare v0.4.2 and v0.5.0](https://github.com/atmosphera-dev/aerial-lock/compare/v0.4.2...v0.5.0)

### Added

- Lock screen video and accent sampling pause per output when DRM reports it
  powered off, and resume when it wakes. Unknown power state leaves playback
  unchanged.
- The locker logs the decoder in use. Settings warns when the last playback
  used software decoding; dismissing the banner holds until the result changes.
- Settings has six redesigned pages. Downloads shows progress and speed and
  offers storage limits up to 1 TB as well as a Custom limit. Overview has the
  tray switch, Settings folder, Restart service and Formats (region, clock and
  storage units).
- Ready downloads have poster thumbnails. Existing managed clips are backfilled
  after a service restart. `aerialctl content clips` lists ready clips and
  `aerialctl activity` shows or clears the saved history.
- Activity groups entries by day, separates completed work from problems that
  need action, combines recurring unresolved problems, and omits routine waits.
- Choose a clock font per theme and preview the real bundled themes with a live
  or frozen clock. Place the video name and timed caption independently: the
  defaults are bottom left for the name and bottom right for the caption.
  Center placement follows the login card in Material You and the date in
  Clockwork. An optional source label can accompany the details. Apple titles
  and captions use the configured language when available.
- Close Settings with the rail button, Ctrl+W, or Esc. Esc closes an open
  drawer or dialog first.
- Ready managed clips report sampled brightness as day, night, mixed or unknown
  in `aerialctl content clips`. Older clips are classified when the service is
  idle, without replacing existing posters or taking space from the video cap.
- The Lock screen page can match videos to desktop light or dark mode. If no
  matching video is ready, other enabled videos can still play.
- **Random theme for each lock** picks one bundled theme for all monitors and
  keeps it across locker retries. Previewing a theme does not change the saved
  fixed theme.

### Changed

- The app has a new icon. The tray uses that full-colour icon, with overlays
  for states such as downloading, paused and needs attention. Clicking the icon
  opens Settings.
  On Wayland, focusing an already-open window is up to the compositor.
- When no video is ready, the default is desktop wallpaper, falling back to
  the background color if no supported wallpaper is found. Explicit choices stay unchanged.
- Automatic and manual video downloads default to 5 MiB/s. Change the limit in
  Downloads or with `aerialctl config set acquisition.downloadSpeedLimit`;
  `0` means Unlimited. Download progress is published less frequently, and the
  systemd service has a CPU quota of 25% of one core.

### Fixed

- Locking shows the background first, without flashing the built-in prompt
  before a ready theme. A slow or failed theme still gets the built-in prompt.
- `aerialctl status` reports the installed package version.

## [0.4.2] - 2026-12-05

### Added

- **When no video is ready** can show a chosen image or Atmosphera's
  wallpaper on each monitor. Solid color remains the default and last fallback.
- One random opening video is shared by all monitors during each lock.
- A source-only frost playground previews the shipped themes and compares
  glass settings and 16 OFL typefaces without locking the session.

### Changed

- Macintosh uses a larger, bundled Bebas Neue clock with smooth frosted glass
  edges and a shadow that adapts to the backdrop.
- Windows 7 has a softer, more strongly blurred taskbar; Enfield has a frosted
  password field. Clockwork uses glass for its time and wheels, with soft
  shadows and white date and login text.

### Fixed

- Password feedback is a small, consistent caption, and changing standard
  authentication states no longer moves the field. Windows 7 uses its
  **Locked** line, and Material You and Clockwork show the idle prompt once.
- Aerial settings stay available during service outages and preserve source
  edits during recovery. Opening Aerial from the tray uses a fresh activation
  token for that action.
- Recent activity shows published clip titles and keeps supporting details
  separate from the title and cache status.
- Automatic downloads wait when the cache cannot fit a clip, and cleanup
  retries after disk space recovers without dropping cache recovery state.

## [0.4.1] - 2026-11-24

### Added

- Optional **Ignore leading spaces** setting for the lock-screen password, so
  pressing Space to wake the display does not add password characters.

## [0.4.0] - 2026-11-24

### Added

- **Aerial**, a desktop-themed settings app (`aerial-settings`) with an Overview
  of download status and activity, and pages for sources, downloads, storage
  and locking. Changes save through the `aerial` service; closing the window
  never stops downloads or a lock.
- An optional tray icon with download status, Fetch now/Stop, Pause/Resume and
  Open Aerial. It is off until turned on in About.
- Video sources can be switched off without removing them or their cache.

### Changed

- The settings app needs Qt 6.12 or newer. The lock, the `aerial` service and
  `aerialctl` still build on Qt 6.11 with `make BUILD_SETTINGS=0`.

### Fixed

- Pressing Enter on an empty password field no longer starts an
  authentication attempt or shows the raw PAM prompt as feedback.
- `aerial-unlock` lists and stops only processes that really hold the lock,
  never unrelated programs whose command line mentions it.

## [0.3.0] - 2026-11-19

### Added

- Aerial videos work out of the box through the new `aerial` background service.
  Automatic downloads start at the next user-manager startup, default to up to
  1080p, avoid metered connections and use a configurable 10 GB cache. The new
  `aerialctl` command controls settings, downloads and cache management. Until a
  video completes, locks use solid colour; new videos play from the next lock.

## [0.2.1] - 2026-11-19

### Fixed

- After the monitor turned off and came back while locked, the typed password could be submitted empty, showing "Password:" instead of unlocking.

### Changed

- On niri the password panel now appears on the default monitor; the optional qt6-niriqml dependency is gone.

## [0.2.0] - 2026-11-17

### Added

- A minimal native password locker takes over when the normal locker cannot
  start or exhausts its crash retries. It uses the configured PAM helper, keeps
  the session locked on errors and needs no Qt, video, GPU or font stack.

## [0.1.6] - 2026-11-16

### Fixed

- The lock screen's power buttons did nothing. Sleep, restart and shut down now
  work, with an inline "Are you sure?" for restart and shut down, and a message
  naming the application when one blocks the action. Only actions the system
  allows are shown, and controls with nothing behind them (Session, Switch User)
  are no longer drawn.

## [0.1.5] - 2026-11-16

### Fixed

- On Hyprland with a Lua config (the only format since 0.57), a crashed locker could not be replaced, leaving the session on Hyprland's crash screen.

## [0.1.4] - 2026-11-15

### Fixed

- A wrong password could leave the lock on "Authenticating..." for about a minute.

## [0.1.3] - 2026-11-14

### Added

- Per-key user translation overrides in `$XDG_CONFIG_HOME/aerial-lock/i18n/`,
  falling back to the bundled language and then English.
- A setup guide, `docs/setup.md`: keybinds for niri, Hyprland and sway, and
  setup for Atmosphera, Noctalia v5 and Omarchy.

### Fixed

- Unlocking no longer prints QML context and deferred-call warnings to the
  locker output or journal during release and exit.
- The README's hypridle example now sets `inhibit_sleep = 3`. Without it,
  hypridle could let the system suspend before aerial-lock had locked.

## [0.1.2] - 2026-11-14

### Added

- Always-on `lock-state:` logs for lock, authentication, unlock and exit
  transitions, with reasons and supervisor retry/release details, without
  password material.

### Changed

- Locker stdout and stderr reach the supervisor's output and journal directly
  instead of accumulating in unread memory buffers for the lifetime of a lock.

### Fixed

- With Quickshell 0.3.2, the locker now exits after unlocking and the next lock
  works normally. Release completion uses native state rather than depending
  on one notification; an unconfirmed release exits abnormally on the backstop.

## [0.1.1] - 2026-11-13

### Fixed

- `aerial-idle` reads bundled defaults from the lock's shell directory and
  forwards overrides as absolute paths. Locks started through systemd no longer
  inherit a stale shell directory when no override is set.
- Password input works on every lock surface, including after reconnecting a
  monitor. Switching between monitors no longer drops keys.
- The lock now says when the password reaches the PAM length limit instead of
  silently ignoring further input.
- Replacing the input editor no longer forces an input-method composition to
  commit; the replacement waits for composition to finish naturally.
- Keys typed before the lock surface gains focus keep their original order.

## [0.1.0] — 2026-11-02

### Added

- `aerial-idle`, a native companion for Wayland inactivity, logind suspend and
  session lock/unlock events. Its opt-in user service defaults to locking on
  suspend and forwarding session events, with inactivity locking off until
  configured. A five-minute example config is installed but never read
  automatically. Locks run in independent transient units or detached processes,
  so restarting the daemon cannot terminate them.

### Changed

- Explicit same-user external unlock is supported through the supervisor's
  D-Bus `Release()` method and SIGUSR1. aerial-idle forwards
  `loginctl unlock-session`; these requests release gracefully without PAM and
  disable respawn for the episode. An abnormal locker exit after release gives
  supervisor exit 2 and an unknown screen state. Crash recovery still never
  unlocks automatically.

### Fixed

- Native builds with link-time optimization no longer fail on Qt's protected
  data symbols. The supervisor and aerial-idle retain position-independent code
  through final linking, including builds with Arch's default makepkg flags.

### Security

- A duplicate `aerial-lock` for a session that already has a supervisor no
  longer exits 0 just because that supervisor's name is taken. It asks the
  supervisor on duty for its actual lock state — each locker attempt reports
  the compositor's lock confirmation over a channel only that attempt can use —
  and exits 0 only once the lock is confirmed, waiting up to 10 seconds while
  it is being engaged. Otherwise it exits 4 (lock engagement not confirmed).
  When retries are exhausted with exit 2, the supervisor reports that the
  session stays locked only if an attempt confirmed the lock.

## [0.1.0-alpha.1] — 2026-10-29

First public alpha, covering the project's development from September through
October 2026. This is a standalone Wayland locker; idle/suspend integration,
systemd units and distribution packages are future work.

### Added

Aerial brings local Aerial-style video and full-surface themes to a real
Wayland session lock. Authentication remains independent of scenery and theme
availability, with manual recovery available from another terminal.

- `ext-session-lock-v1` locking with PAM authentication, multi-prompt
  conversations, visible/hidden response modes and a hung-attempt watchdog.
  (`2e48582`, `841c2e6`)
- A supervisor with bounded retries, compositor-death detection and one
  supervisor per protected Wayland session; `aerial-unlock` provides explicit
  last-resort takeover/release from a TTY. (`4fa3a25`, `1d2e0b6`, `1fd4a8d`)
- Looping backgrounds from local files/folders and downloaded Apple/community
  packs. The opt-in `aerial-lock-fetch` command supports resumable downloads,
  resolution bands and a preferred resolution; the locker plays completed local
  clips rather than downloading them. (`c42b08c`, `7f843a9`, `3699942`, `cbccbfc`)
- Five bundled themes: Macintosh, Windows7, MaterialYou, Enfield and Clockwork,
  plus user theme overrides and a built-in fallback panel. A shared editor
  preserves the response and selection through late theme promotion; themes
  can prefer video topics and follow a sampled video accent. (`5bbd3ba`,
  `979f8fe`, `1e8cece`)
- Layered JSON configuration with per-field validation, translated labels and
  focused-output integration for Niri and Hyprland, with a portable output
  fallback. (`d70f6db`, `5314d2d`, `d55f65e`, `edac818`)
- QML, native-input, theme-layout and script regressions, plus isolated
  real-session integration drivers for authentication, connection loss,
  output failover and media resources. (`5bbd3ba`, `979f8fe`, `9ee58cf`,
  `a3726df`)

### Changed

The release uses the current source-list and guarded-launch contracts. Older
development configurations migrate automatically, while installed and
development launches share the same connection protection.

- `sources[]` replaces the legacy `video`, `videoDir` and `apple` configuration
  keys. Existing configurations migrate once; see the configuration reference
  for retaining an older Apple cache. (`3699942`)
- Both the installed supervisor and `Scripts/dev/run.sh` use the guarded runner.
  Bare `qs -p` production-shell launches are refused before engagement.
  Confirmed connection loss exits 70, running-monitor failure 71 and
  pre-engagement failure 72 (including a missing `qs`). Exhausted guard
  failures give supervisor exit 3 and report whether those attempts never
  engaged or their engagement is uncertain, without claiming a screen state
  the supervisor cannot know.
  (`de1957b`, `74511ed`)

### Fixed

Lifecycle hardening keeps failures in video, themes and outputs from disrupting
authentication. Resource work is bounded at its owner, and incremental builds
now follow their effective install paths and flags.

- Missing/empty PAM service files are detected before locking; an empty initial
  submission shows the requested prompt without overwriting it as busy. Normal
  unlock exits deterministically after releasing the lock. The hung-attempt
  watchdog runs only while a PAM call is in flight, so it never cancels a
  prompt that is waiting for the user. (`97cd411`, `c1709b3`, `f681097`,
  `185e3fb`)
- Failed video initialization/rendering leaves solid scenery and usable
  authentication; playback stops for the rest of that lock, so a hidden player
  never keeps decoding and a recovered renderer does not resume it behind the
  solid colour. Output removal moves the same editor to a surviving surface;
  a zero-output interval parks it without losing the draft or restarting PAM.
  (`23d9307`, `80088e0`, `b08b61d`)
- Accent sampling owns one completion-driven transaction, bounds image decode,
  unloads captured URLs, uses private reused runtime files and samples only the
  consumed background. Late video settles before sampling and does not
  repeatedly resample a completed track. (`c77d172`, `37ea15e`)
- Fallback settlement releases the failed theme candidate; hidden custom carets
  stop animating. Local avatars decode at displayed size × output scale.
  (`fea1c10`, `b46799c`)
- Theme prompts remain visible while typing, narrow layouts fit the surface,
  unavailable actions have accessible names, and MaterialYou's clock lane stays
  layout-owned and independent of date/time text width. (`8949997`, `ea5c9a2`,
  `7db8e4f`, `da5e45c`)
- Native builds keep objects inside the build tree, honor standard compiler/linker
  flags and rebuild when install paths or native configuration change.
  (`e0c16d7`, `be37d7f`)

### Security

Release authentication has no automatic recovery-unlock path. External text and
command operands are handled as data at their display and tool boundaries.

- Debug dismiss is build-gated and cannot be enabled by user configuration;
  password lengths are not logged, and input respects the compiled PAM response
  limit. Rate limiting is delegated to the system PAM stack. (`4f3e269`,
  `d21c101`, `daf6855`, `1d67873`)
- The connection guard monitors transport loss independently of the GUI/media
  threads. Supervisor retries never perform an automatic takeover-and-unlock.
  (`de1957b`, `1d2e0b6`)
- PAM messages, session labels and other runtime text render literally across
  all themes and the fallback, including reusable text components.
  (`d299904`)
- Linter roots cannot become `find` expressions; external URLs cannot become
  curl options, and nested output counts cannot become arithmetic expressions.
  (`7349676`)

### Requirements and known limitations

Requires Quickshell, **qt6-mpvqml ≥ 0.2.0**, Qt6's `Qt5Compat.GraphicalEffects`
module and a compositor exposing `ext-session-lock-v1`. Building the native
tools/plugin also requires Qt6 Core/Gui/DBus development files and Wayland
client/protocol development files. GNOME and KDE Plasma are not supported.

Stock Fcitx candidate popups on visible-echo PAM prompts can disconnect the
locker; use the plain keyboard input method for those prompts and leave
password input methods disabled. Continuous video track changes have shown
post-warm-up RSS growth of approximately **19 MB/hour**; attribution is open.
Nested Wayland-backed Hyprland also has synthetic-input limitations, so virtual
output results do not imply physical-display or real platform-IME coverage.

PAM account-management flows (such as expired-password changes) are not
implemented. Editable responses remain QML strings on the JS heap and cannot
be reliably zeroed. See [README](README.md#known-limitations) and the
[configuration reference](docs/config.reference.md#known-limitations) for
details and recovery guidance.

[0.5.4]: https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.3...v0.5.4
[0.5.3]: https://github.com/atmosphera-dev/aerial-lock/compare/v0.5.2...v0.5.3
