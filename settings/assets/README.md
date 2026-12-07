# Settings artwork

The app icon is the user-supplied neon-space PNG set. The original sizes
16, 32, 48, 64, 128, 256, 512 and 1024 are kept byte-for-byte. The 24 px PNG
is derived from the 1024 px master with an alpha-preserving Lanczos resize:

```sh
ffmpeg -i icons/1024.png -vf 'format=rgba,scale=24:24:flags=lanczos' -frames:v 1 -pix_fmt rgba icons/24.png
```

Images through 512 px are embedded for the Settings window and installed as
`hicolor/<size>x<size>/apps/org.aeriallock.AerialSettings.png`. The 1024 px
master is a source asset, not an installed file. The tray uses the same full-colour
icon and scales the nearest bundled PNG for each pixmap size. Downloading, paused
and attention states publish pixmaps only, so the tray host keeps the overlay.

Theme previews are solid-background renders of the bundled themes, copied from
the approved mock. They contain no Apple/community footage or private data.
Theme and font notices remain in Themes/ATTRIBUTION.md and Themes/fonts.
The mock's comparison fonts and Noctalia reference crop are not shipped.

The Viewfinder supplies drawn valley and mountain artwork when no downloaded
poster is available. See `settings/qml/Controls/ViewfinderFrame.qml`;
it does not sample footage. Interface glyphs come from Lucide (see
`../qml/icons/LICENSE-lucide.txt`), not from the app icon.
