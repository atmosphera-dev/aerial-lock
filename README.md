<p align="center"><img src="settings/assets/icons/256.png" width="128" alt="Aerial icon"></p>

# Aerial

**The Aerial screensaver experience. On your Wayland lock screen.**

![Aerial's Macintosh theme with a frosted clock and password field over city lights seen from space at night](docs/aerial-lock-screen.png)

Watch cities, mountains and oceans drift by whenever you lock your screen.
Aerial automatically downloads and rotates Apple TV aerial videos. You can
also add community collections or play videos from your own library.

## Make it yours

Pick one of six built-in themes. Prefer a clear view of the scenery?
Minimal hides the password box until you type.

Click **Edit** on any built-in theme and Aerial puts the theme's QML file
in **your home folder**. Open it in your favorite editor and save to see
your changes live in Aerial. No `sudo`, no files to copy back.
You can [return to the original](docs/theming.md#editing-and-previewing-in-the-aerial-app)
whenever you like.

You control how much storage and bandwidth Aerial uses. On battery, you can
show stills from your videos instead.

## Installation

Aerial has been tested on **niri** and **Hyprland**. It doesn't work on
GNOME or KDE Plasma. [Check other Wayland desktops](docs/reference.md#compositor-support).

On Arch Linux, install [aerial-lock from the AUR](https://aur.archlinux.org/packages/aerial-lock).
On other distributions, [build from source](docs/reference.md#installation).

Open **Aerial** from your app launcher to choose a theme and video sources.
By default, automatic downloads start when you open Aerial or at your next
login, and keep up to 10 GB of videos. You can change the limit or pause
downloads in **Downloads**.
Without systemd, [set Aerial to start with your compositor](docs/setup.md#content-companion-startup).

Run `aerial-lock` to try it. Once you've unlocked with your password,
[set up a keyboard shortcut or automatic locking](docs/setup.md).

## Known limitations

Before switching lockers, review [known limitations](docs/reference.md#known-limitations)
and [recovery options for your desktop](docs/reference.md#recovery-last-resort).

## Documentation

[Settings](docs/reference.md#the-aerial-settings-app) |
[Configuration](docs/config.reference.md) |
[Theming](docs/theming.md) |
[Development](docs/reference.md#development) |
[Testing](Tests/README.md)

## Credits and license

Inspired by [Aerial for macOS](https://aerialscreensaver.github.io/).
Apple TV videos download directly from Apple. They aren't bundled with Aerial.
This project is independent of Apple. [Footage and credits](docs/reference.md#apple-footage-and-credits).

Aerial is free and open source under the [GPL-3.0-or-later](LICENSE).
