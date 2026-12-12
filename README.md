<p align="center">
  <img src="images/Sbar.svg" width="260" alt="SketchyBar">
</p>

<h1 align="center">SketchyBar</h1>

<p align="center">A highly configurable macOS status bar, written in C and scripted from the shell.</p>

<p align="center">
  <a href="https://github.com/wiggly-sheets/SketchyBar/releases"><img src="https://img.shields.io/github/v/release/wiggly-sheets/SketchyBar?sort=semver&label=release" alt="Latest release"></a>
  <a href="LICENSE.md"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="License"></a>
  <a href="https://github.com/wiggly-sheets/SketchyBar/actions/workflows/release.yml"><img src="https://img.shields.io/github/actions/workflow/status/wiggly-sheets/SketchyBar/release.yml?label=build" alt="Build status"></a>
  <img src="https://img.shields.io/badge/macOS-11%2B-lightgrey" alt="macOS 11 or later">
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#download">Download</a> ·
  <a href="#installation">Installation</a> ·
  <a href="#configuration">Configuration</a> ·
  <a href="#build-from-source">Build from source</a>
</p>

> [!NOTE]
> This is the **wiggly-sheets fork** of [FelixKratz/SketchyBar](https://github.com/FelixKratz/SketchyBar). It tracks upstream releases and adds a few things this fork needs: ring items, item badges, SF Symbols, image rotation, typographical width, popup grids, better menu-bar item handling, and lower CPU use. It installs from the [wiggly-sheets tap](https://github.com/wiggly-sheets/homebrew-tap) as `sketchybar`, so use the fully qualified target `wiggly-sheets/tap/sketchybar` to get this build rather than the upstream one.

![SketchyBar bar with items](images/example.png)

SketchyBar replaces the macOS menu bar with a bar you define yourself. You write a shell script that adds items and sets their properties, and the bar renders them in the space the system menu bar would use. Items can show text, icons, graphs, sliders, rings and popups. Everything can change at runtime, so the bar reacts to volume, battery, spaces, music, and anything else you can script.

## Features

### Items and layout

- Text, icon, graph, slider and progress bar items, plus a **ring** item for circular gauges.
- Badges on any item, and on rings, with their own font, colour, background and anchor.
- Popups in a grid, so horizontal popups line up instead of drifting with their content.
- **Side and bottom bars**: set `position=bottom`, `left` or `right`. A side bar stacks its items vertically inside the bar's thickness, and brackets group the stack the same way they group a horizontal row.
- **Shapes** on an item: rect, round rectangle, line and circle, either flowing in the item's layout or drawn as an overlay. Use them for separators, highlights, pills and markers without creating extra items.
- **`--display` scoping**: `show_in_fullscreen` and `topmost` can apply to one display, a list of displays, or the main or notched ones, so a laptop and an external monitor can behave differently.
- Hover **tooltips**: set `tooltip="text"` on an item and a small window shows it while the pointer rests on the item.
- Everything is set from a script. Run `sketchybar --reload` to apply changes without restarting.

### Icons and typography

- **SF Symbols** by name, with variable-value rendering for symbols that support it.
- Image rotation, for icons that should follow a value such as a wind direction.
- **Typographical width** for fonts, so a font can use its own advance widths instead of nominal ones.
- Direct OpenType loading, which fixes spacing on fonts that macOS lays out poorly.
- **ANSI colour markup** for icons and labels: set `markup=true` and embed `ESC[38;2;r;g;bm` runs to colour part of a string, or reset with `ESC[0m`.

### Menu bar items

- Alias items that show another application's menu bar items in the bar.
- Source process tracking, so an item knows which application it came from.
- Correct source application resolution on macOS Tahoe (26.x).
- On macOS 27, items are read from the MenuBarAgent accessibility tree, because status items no longer have windows of their own. Clicks are forwarded through the accessibility API, so SketchyBar needs Accessibility permission.

### Reliability and performance

- Item windows are created the first time an item is drawn, not when it is defined. A bar with many items and displays no longer allocates a window and an IOSurface for each one up front.
- The active display is polled at most every 100 ms instead of on every event, which removes a WindowServer round trip from the animation and scroll paths.
- Bars survive display changes: unchanged bars are kept instead of rebuilt, popups stay on the display of the hovered item, and display reconfiguration is handled off the CoreGraphics callback.
- Mouse entered and exited events resolve from item windows, so `mouse.entered.global` and `mouse.exited.global` fire on the way in and out of a bar.
- Space change notifications are coalesced into one update, and `space_change` fires only when a space, a focus or a shown bar actually changed.
- Removing an item cancels the animations that were still targeting it, and a failed display or space query is skipped instead of dereferenced.
- Mach messages time out instead of piling up when a client stops reading.
- Menu item queries release their window list, and scaled application icons sample at high quality.

## Download

Builds for Apple silicon and Intel ship as gzipped binaries on the [releases page](https://github.com/wiggly-sheets/SketchyBar/releases):

| File | Platform |
| --- | --- |
| `sketchybar-<version>-arm64-macos.gz` | Apple silicon |
| `sketchybar-<version>-x86_64-macos.gz` | Intel |
| `checksums.txt` | SHA-256 checksums for both |

The binary is ad-hoc signed, which is all SketchyBar needs. Check the download against `checksums.txt` before you run it:

```sh
shasum -a 256 -c checksums.txt
```

## Installation

### Homebrew

```sh
brew tap wiggly-sheets/homebrew-tap
brew trust wiggly-sheets/homebrew-tap
brew install wiggly-sheets/tap/sketchybar
```

The formula is named `sketchybar`, the same name the upstream tap uses. If you
have the upstream formula installed, uninstall it first, and always install and
upgrade with the fully qualified name so Homebrew picks this tap:

```sh
brew uninstall --formula sketchybar
```

### Manual

1. Download the file for your Mac from the [releases page](https://github.com/wiggly-sheets/SketchyBar/releases).
2. Decompress it. The archive stores no file name, so name the result yourself:

   ```sh
   gunzip -c sketchybar-<version>-arm64-macos.gz > sketchybar
   chmod 0555 sketchybar
   ```

3. Install it somewhere on your `PATH`:

   ```sh
   sudo install -m 0555 sketchybar /usr/local/bin/sketchybar
   ```

4. Confirm the version:

   ```sh
   sketchybar --version
   ```

The output looks like `sketchybar-v2.25.0`.

### Running at login

With the Homebrew formula you can let `brew services` own the login agent:

```sh
brew services start wiggly-sheets/tap/sketchybar
```

Stop it with `brew services stop wiggly-sheets/tap/sketchybar`. A manual install needs its own launch agent; see the `sketchybarrc` notes in your own dotfiles, because the plist path is yours to choose.

## Updating

With Homebrew:

```sh
brew update
brew upgrade wiggly-sheets/tap/sketchybar
```

With a manual install, download the new file and repeat the install steps. The tap follows the latest release, so `brew upgrade` is enough after a new tag.

## Configuration

SketchyBar reads `sketchybarrc` on start. A minimal bar:

```sh
#!/usr/bin/env sh

sketchybar --bar position=top height=30 color=0x33000000

sketchybar --add item clock left \
           --set clock icon=sf.clock label="$(date +%H:%M)" \
           --subscribe clock routine system_woke
```

Reload it after an edit:

```sh
sketchybar --reload
```

### Place the bar

`position` accepts `top`, `bottom`, `left` and `right`. `height` is the bar's
thickness, so on a side bar it is the width of the strip. A side bar stacks its
items down the screen, which means labels have to fit inside that thickness:

```sh
sketchybar --bar position=left height=40 padding_left=8 padding_right=8
sketchybar --add item clock left \
           --set clock label.drawing=off icon=sf.clock \
           --subscribe clock routine system_woke
```

On a side bar `padding_left` and `padding_right` inset the item across the
strip as well as starting the stack, so a `padding_left=8` keeps the icons off
the screen edge. Item windows are widened to hold their shadow, and clipping
follows the stack, so a scrolling label fades along the bar instead of across
it. Tooltips sit beside the strip, and a popup that would run past the screen
edge is moved back inside the display.

`x_offset` and `y_offset` are screen coordinates on every bar: `x_offset` moves
the content horizontally and `y_offset` vertically. On a side bar that means
`y_offset` moves it along the stack.

A bottom bar keeps the horizontal layout, its popups and tooltips open upward
instead of over the bar, and it clears the Dock unless `topmost` is on for that
display. An invalid position is rejected with an error instead of silently
applying the top layout.

On a side bar the items are upright by default, so a label has to fit inside
the thickness. `label_rotation` turns every item by the given number of degrees
so labels run along the strip instead:

```sh
sketchybar --bar position=left height=40 label_rotation=90
```

A positive angle reads bottom to top. Rotation only applies to a side bar, and
each item then takes the stack space its label is long, not its height.

### Bar materials

A bar background is a solid colour by default. Two more materials use the same
`background.` properties:

```sh
# A linear gradient. The angle is in degrees, counter-clockwise from a
# left-to-right gradient, so 90 runs bottom to top.
sketchybar --bar background.gradient=on \
                 background.gradient.color_1=0x30ff9f0a \
                 background.gradient.color_2=0x300a84ff \
                 background.gradient.angle=90

# Glass: a real WindowServer backdrop blur under a translucent fill.
sketchybar --bar blur_radius=25 \
                 background.color=0x30ffffff \
                 background.corner_radius=12 \
                 background.border_width=1 \
                 background.border_color=0x40ffffff
```

`background.gradient` replaces the solid fill and keeps the border drawn on top;
setting either colour turns it on. `blur_radius` is the window backdrop blur the
system uses for its own panels, so a translucent fill over it reads as glass.
Items and popups take their own `blur_radius`. A background image can be turned
with `background.image.rotation=<degrees>`, which animates like any other float.

Add an item that is not part of upstream:

```sh
sketchybar --add item cpu right \
           --set cpu type=ring ring.value=0.35 ring.line_width=4 \
                 ring.color=0xffff9f0a ring.track_color=0x33ffffff \
                 ring.width=20 ring.height=20 \
           --subscribe cpu system_stats
```

Colour part of a label, and draw a separator shape:

```sh
sketchybar --set clock markup=true \
         label="$(printf '\033[38;2;255;159;10m%s\033[0m' "$(date +%H:%M)")"

sketchybar --add item sep center \
           --set sep width=1 shape.sep.type=line shape.sep.color=0x33ffffff \
                 shape.sep.height=-1
```

Scope a property to one display, and show the bar in fullscreen only on the built-in screen:

```sh
sketchybar --display 1 --bar show_in_fullscreen=on
sketchybar --display main --bar topmost=window
```

### Shape options

Option names live under the shape's own sub-domain, for example `shape.sep.width`.

| Option | Description |
| --- | --- |
| `shape.<name>.type` | `rect`, `round_rect`, `line` or `circle`. |
| `shape.<name>.drawing` | Show or hide the shape without deleting it. |
| `shape.<name>.flow` | `on` takes room in the item and pushes the label right, `off` draws over the bar without affecting layout. |
| `shape.<name>.color` | Fill colour, with the usual colour sub-properties. |
| `shape.<name>.x`, `shape.<name>.y` | Position inside the item bounds. |
| `shape.<name>.width`, `shape.<name>.height` | Size, where `-1` means the whole item content width or the bar height. |
| `shape.<name>.radius` | Corner radius for `round_rect`. |
| `shape.<name>.repeat`, `shape.<name>.gap` | Draw the shape repeatedly, with a gap between copies. |
| `shape.<name>.anchor` | `l` content left, `i` icon end, `e` content right. |

### Display options

`--display` goes before `--bar` and takes arrangement indices and the keywords
`all`, `main` and `notched`, separated by commas. The selector applies to
`topmost` and `show_in_fullscreen` for that command. An invalid selector
applies to no display and prints an error. Query output may print `!` disabled
entries (for example `all,!notched`); those are serialize-only and are not
accepted back as a selector.

```sh
sketchybar --display "1,3" --bar topmost=window
sketchybar --display "main,1" --bar show_in_fullscreen=on
```

`popup.chin` raises a popup's content from its top edge, in points.

### Ring options

| Option | Description |
| --- | --- |
| `ring.value` | Fill amount, `0` to `1`. |
| `ring.percentage` | Fill amount in percent, `0` to `100`. |
| `ring.color`, `ring.track_color` | Fill and track colours, with the usual colour sub-properties. |
| `ring.line_width` | Stroke width in points. |
| `ring.width` | Ring diameter. The item height follows from it. |
| `ring.start_angle` | Where the ring starts, in degrees. |
| `ring.clockwise` | Direction of the fill. |
| `ring.cap` | `round`, `butt` or `square`. |
| `ring.marker`, `ring.marker.position` | Icon at the end of the arc, or at `start` or `center`. |
| `ring.marker.<text option>` | Font, colour and the other text options, applied to the marker. |
| `ring.badge`, `ring.badge.<option>` | Badge on the ring, with the full badge sub-domain. |

### Badge options

| Option | Description |
| --- | --- |
| `badge` | Badge value, or `badge.value`. |
| `badge.string` | Text shown in the badge. |
| `badge.drawing` | Show or hide the badge without clearing its value. |
| `badge.font`, `badge.color` | Badge text style. |
| `badge.x_offset`, `badge.y_offset` | Placement relative to the anchor. |
| `badge.width` | Fixed width, or `dynamic`. |
| `badge.align` | Text alignment inside the badge. |
| `badge.anchor` | One of `top_left`, `top_center`, `top_right`, `center_left`, `center`, `center_right`, `bottom_left`, `bottom_center`, `bottom_right`. |
| `badge.background.<option>` | Background colour, corner radius, border and padding. |
| `badge.text.x_offset`, `badge.text.y_offset` | Nudge the text inside the badge. |

### Icons

| Option | Description |
| --- | --- |
| `icon=sf.<name>` | Use an SF Symbol by name, for example `icon=sf.wifi`. |
| `icon.percentage` | Variable value for symbols that support it, `0` to `1` or `0` to `100`. |
| `icon.symbol_color` | Tint colour for the symbol. |
| `icon.symbol_mode` | `automatic`, `color` or `draw`. |
| `icon.rotation` | Rotation in degrees, animatable. |
| `icon.font.typographical_width` | Use the font's typographical advance widths. |

Variable rendering needs macOS 13 or later. On older systems the symbol draws at its default weight.

The full configuration reference lives in the [upstream documentation](https://felixkratz.github.io/SketchyBar/config/bar). Everything documented there works here; this fork only adds options.

## Build from source

You need the Xcode command line tools and macOS 11 or later:

```sh
xcode-select --install
```

Clone the fork and build:

```sh
git clone https://github.com/wiggly-sheets/SketchyBar.git
cd SketchyBar
make
```

`make` builds both architectures and combines them with `lipo` into `bin/sketchybar`. To install that binary:

```sh
make install
```

It goes to `~/.local/bin` by default. Override the directory with `make install INSTALL_DIR=/usr/local/bin`.

Run the tests:

```sh
make test        # changelog shape and the unit tests
make test-asan   # the same tests under ASan and UBSan
```

### Cut a release

The makefile carries the release steps:

```sh
make release VERSION=2.25.0
```

That bumps `CHANGELOG.md`, stamps the version into `src/sketchybar.c`, runs the tests, builds both assets into `release/`, checks the checksums, commits, and creates the tag. It never pushes. Pushing the branch and the tag starts the release workflow. It publishes the assets, writes the release notes from the version's `CHANGELOG.md` section, and attaches the changelog and a checksum block to the release.

A release cannot be cut without a changelog entry: `make release` refuses to tag while the `Unreleased` section is empty.

To inspect the parts on their own:

```sh
make release-artifacts VERSION=2.25.0
make verify VERSION=2.25.0
make release-notes VERSION=2.25.0
```

## Requirements

- macOS 11 or later. Variable SF Symbol rendering needs macOS 13 or later.
- The Xcode command line tools only if you build from source.
- No configuration is required to start. Without a `sketchybarrc` the bar starts with its defaults.

## Privacy

SketchyBar makes no network requests. It reads the state the system already gives an application, such as the focused window, the active spaces, audio volume, battery state and media metadata. Your configuration stays on your Mac.

The fork uses the same private frameworks as upstream, including SkyLight, DisplayServices and MediaRemote, to position windows and read system state. These are not public APIs, which is why the binary is ad-hoc signed and cannot ship through the App Store.

## Security

- Release binaries are built by GitHub Actions from a tagged commit on the default branch.
- Every release publishes SHA-256 checksums. Verify them before installing.
- The binary is ad-hoc signed and needs no special permissions beyond what macOS asks for when you start it.

Report a security issue privately through the [security advisory page](https://github.com/wiggly-sheets/SketchyBar/security/advisories/new) instead of a public issue.

## License

SketchyBar is released under the [GNU General Public License v3.0](LICENSE.md). The fork keeps the upstream licence, and the original copyright belongs to Felix Kratz and the other SketchyBar contributors.

## Support

- [Issues](https://github.com/wiggly-sheets/SketchyBar/issues) for bugs in this fork
- [Discussions](https://github.com/FelixKratz/SketchyBar/discussions) for usage questions
- [Upstream documentation](https://felixkratz.github.io/SketchyBar) for the configuration reference

<p align="center">
  <sub>Fork maintained by <a href="https://github.com/wiggly-sheets">wiggly-sheets</a>. Upstream by <a href="https://github.com/FelixKratz">Felix Kratz</a>.</sub>
</p>
