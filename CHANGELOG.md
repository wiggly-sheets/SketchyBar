# Changelog

All notable changes to this fork are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [2.31.1] - 2026-12-02

### Fixed

- A rotated side-bar item is measured by its rotated size when a `center`,
  `center_left` or `center_right` item is placed.
- A bottom bar clears the Dock instead of sitting underneath it.
- The notch height and the notch offset apply only to a top bar.

## [2.31.0] - 2026-12-02

### Added

- `label_rotation` turns the items of a side bar so labels run along the strip
  instead of across it. Such an item takes the stack space its label is long.

## [2.30.0] - 2026-12-02

### Added

- Bar backgrounds accept a linear gradient through `background.gradient`,
  `background.gradient.color_1`, `background.gradient.color_2` and
  `background.gradient.angle`.

### Fixed

- The scroll wheel is read along the bar's axis, so a side bar no longer needs a
  horizontal scroll gesture.

## [2.29.0] - 2026-12-02

### Changed

- On a side bar `padding_left` and `padding_right` inset the item across the strip as well as starting the stack.

### Fixed

- Item shadows are no longer cut off at the edge of a side bar.
- `center`, `center_left` and `center_right` items are centred on a side bar instead of landing off-centre.
- An item with a fixed `width` no longer skips a slot on a side bar.
- `background.clip` fades along the stack on a side bar instead of across it.
- A tooltip on a side bar sits beside the strip, and a popup or tooltip is clamped inside the display instead of running off screen.

## [2.28.0] - 2026-12-02

### Added

- Left and right bars: `position=left` and `position=right` stack items vertically inside the bar's thickness, and brackets group that stack.
- `brew services start sketchybar` runs the bar as a login agent, from the `service` block in the tap formula.

### Changed

- `position` is validated. An unknown value is rejected with an error instead of falling back to the top layout, and `--query bar` reports `top`, `bottom`, `left` or `right`.

## [2.27.0] - 2026-12-02

### Added

- ANSI SGR colour markup: with `markup=true`, icon and label strings can carry `ESC[38;2;r;g;bm` runs, and text metrics ignore the escape bytes.
- Shape primitives on an item: `shape.<name>.type` accepts `rect`, `round_rect`, `line` or `circle`, with `color`, `x`, `y`, `width`, `height`, `radius`, `repeat`, `gap`, `anchor` and `flow`. A flowing shape takes room in the item and pushes the label right; an overlay shape draws on top of the bar without affecting layout.
- `popup.chin` raises the popup content from the popup top edge.
- A `--display <selector>` argument before `--bar` scopes `topmost` and `show_in_fullscreen` to a set of displays. Selectors take arrangement indices and the keywords `all`, `main` and `notched`, and negate a term with `!`.
- `--query bar` reports `topmost` as a selector and adds `topmost_level`.

### Changed

- A `space_change` notification is coalesced into one update, and the event is only posted when a display's space, focus or shown bars actually changed.

### Fixed

- Item windows are never indexed with an arrangement index of zero, which could remove the wrong window mid display change.
- With `display=main`, the bar keeps its windows across a display change instead of rebuilding them.
- `--move`, `--clone` and image paths no longer leave dangling pointers, graph samples and alias names are copied on clone, and a move onto itself is ignored.
- Animations that target an item are cancelled when the item is removed.
- WindowServer answers are checked before they are read, so a failed display or space query no longer walks a null list.
- Label width counts leading spaces.

## [2.26.0] - 2026-12-02

### Added

- Hover tooltips: the item property `tooltip` shows a small window with the text while the pointer rests on the item.
- A `battery_change` event that reports the power source, the charge level and the charge direction when the battery state changes.
- `topmost=menu`, to draw the bar at the main menu level.
- `VOLUME` and `MUTED` environment variables for the volume change event.

### Changed

- Unchanged bars are kept across display changes instead of being rebuilt, and display reconfiguration is reconciled off the CoreGraphics callback.
- Popups stay on the display of the hovered item.
- Global mouse entered and exited events resolve from item windows, and the gap between a host item and its popup counts as part of the popup.

### Fixed

- The bar restacks after a click on its background.
- Clicks reach the bar while the menu bar is auto-hidden on macOS 27.
- Menu bar items are read from the MenuBarAgent accessibility tree on macOS 27, and clicks on them are forwarded through the accessibility API.
- The animation display link and the bar refresh skip work while no display is active, so moving a window between a sleeping and a live display no longer runs against a torn-down display configuration.

## [2.25.0] - 2026-12-02

### Added

- Ring item type (`type=ring`) with value, percentage, colour, track colour, line width, start angle, direction, cap, marker and badge options.
- Badges on any item and on rings, with text, font, colour, offsets, width, anchor and badge backgrounds.
- SF Symbols icons (`icon=sf.<name>`), including variable-value rendering driven by `icon.percentage`.
- Image rotation through `icon.rotation`.
- Typographical width for fonts (`font.typographical_width`).
- Grid layout for horizontal popups: `popup.columns`, `popup.cell_width`, `popup.cell_padding` and `popup.fill_row`.
- Source process tracking for menu-bar alias items.
- Lazy item windows, adapted from upstream PR #887: an item window is created when the item is first drawn, not when the item is defined.

### Changed

- Active-display polling runs at most every 100 ms instead of on every event.
- Fonts load through OpenType directly, and text geometry follows font advances.
- Menu items on macOS Tahoe resolve their source application.

### Fixed

- A Mach message backlog no longer blocks the bar when a client stops reading.
- Menu item queries release their window list.
- Scaled application icons sample at high quality.
- A display that reports a zero top inset no longer shifts the bar.
- Image corner radii are clamped to the image size.
- Dynamic JSON strings escape consistently, and overflowing item positions stay signed.
- Middle mouse clicks, item display resets, graph sample order and `max_chars` width changes are handled correctly.

### Security

- Surfaces are retained for deferred updates and released when the window goes away, so a pending frame cannot outlive its surface.
