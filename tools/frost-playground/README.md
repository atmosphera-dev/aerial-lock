# Frosted clock playground

From the checkout root, run:

```sh
bash tools/frost-playground/run
```

Requires Quickshell, `qt6-glassqml >= 0.1.0`, and Qt 5 Compatibility Graphical
Effects (`qt6-5compat` on Arch). Install Qt Multimedia and its playback backend
(`qt6-multimedia` and `qt6-multimedia-ffmpeg` on Arch) for the video preview.
The launcher does not build or start the lock screen. To use a local glassqml
build made with the same Qt version as Quickshell, point `QML_IMPORT_PATH` at
the directory containing `GlassQml/`, not at `GlassQml/` itself:

```sh
QML_IMPORT_PATH=/absolute/path/to/glassqml/build-dev bash tools/frost-playground/run
```

The left pane renders the bundled lock theme selected under **Lock theme**.
Switch **Password status** between idle, authenticating, and wrong password.
The time and login name are sample data; the playground never starts PAM
or locks the session. Macintosh shows the clock and digit glass controls.
Windows 7 shows a **Taskbar glass** blur slider (24 px by default; 0 px
keeps the tint without blur). **Copy values** copies the taskbar radius
and backdrop, and **Reset to product values** restores the default.
Clockwork shows **Clockwork glass and shadow** sliders for the time's glass
tint and the soft shadow's radius, vertical offset, and opacity. **Copy values**
includes all four and the backdrop.

Use the backdrop arrows (or Left/Right) to cycle through silent looping
videos from the local Aerial cache, images in `~/Documents/wallpapers` and
`~/Documents/atmosphera/wallpapers` (including subfolders), images from a folder
you choose, and built-in scenery. Test stripes are last. Aerial titles come from the cache
index when available. Pause a video to compare settings on the same frame.
The light/dark reading is the average relative luminance of the visible
backdrop, before applying the clock; 35% and above reads as light.

The clock starts with Bebas Neue Regular. Open **Clock font** to browse the
16 bundled families. Up and Down or a
click on a row change the preview immediately without closing the list.
The slider snaps to the selected family's available weights from 100 to
900. Each row samples `0123456789:` at the requested weight or its nearest
available weight. Single-weight families have a fixed slider.
See [font sources and zero checks](fonts/SOURCES.md). Orbitron is an
comparison font and has a marked zero. The resolved family, style, and
weight of the clock appear below the picker.

In **OpenType features**, enter tags such as `zero=0, ss01=1`. These settings
apply immediately to the clock and all the digit samples. The checkboxes
disable the `zero` feature or enable tabular digits (`tnum=1`). Clear tags
to restore the font's defaults. Not every font supports these features;
`zero=0` does not remove a mark drawn into a font's default glyph. Inter
Variable is a useful comparison: `zero=1` slashes its normally plain zero.
**Copy values** includes the selected family, weight, style, variation axes,
and active OpenType features.
Changing these controls does not change Macintosh or any other theme.

**Reset to product values** restores Macintosh's glass, adaptive shadow,
and size defaults without
changing the backdrop or font. The 10/20/30% presets set
**tint alpha** (10% alpha lets 90% of the backdrop through). The historical
78% preset approximates the old FastBlur renderer with the current shaders.

**Load Mac Aerial preset** offers plain 60% white text without a date, or
the usual glass with either a fixed or a luminance-adaptive black drop shadow.
All three start with Bebas Neue Regular and a 3 px radius, 2 px downward
offset, and 60% peak shadow opacity. Uncheck **Glass** to use just the tint as
the glyph fill. Uncheck **Drop shadow** to use the original halo in Shadow
and Edge + Shadow modes. The shadow sliders and both toggles are included in
**Copy values**.

Choose an **Adaptive mode** to compare how the clock handles bright scenery:

| Mode | What changes over bright pixels |
| --- | --- |
| Off | Nothing. |
| Edge | A darker, slightly wider inner rim. The glass stays light. |
| Shadow | A soft shadow outside the letters and digits. This is Macintosh's default. |
| Vibrancy | The glass takes on the backdrop's hue at a darker, more saturated tone. The rim stays light. |
| Edge + Shadow | A subtler rim and shadow together. |
| Darken fill | The original comparison mode, which darkens both tint and edge pigments. |

Each mode remembers its own **Strength**. **Use preset** restores the active
mode's starting strength and the shared **Luma pivot** without changing the
rest of the material. Lower the pivot to start adapting on dimmer scenery.
The shader uses the blurred backdrop at each pixel, not the whole-preview
Light/Dark reading. Choose **Off** to compare without resetting your settings.
**Copy values** includes the mode, all strengths and the pivot alongside the
other material and clock properties, and prints the same block to the terminal.

On Arch, run the playground tests from the checkout root with
`/usr/lib/qt6/bin/qmltestrunner -import "$PWD" -input tools/frost-playground/tests`.
