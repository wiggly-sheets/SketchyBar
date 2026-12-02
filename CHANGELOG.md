# Changelog

All notable changes to this fork are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
