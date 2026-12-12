#pragma once
#include "image.h"

// Per-bar clip record: only the fields background_clip_needs_update
// compares and background_clip_bar draws with. It is not a background --
// no image/shadow/text pointers are aliased, so freeing is plain free.
struct background_clip {
  CGRect bounds;
  uint32_t corner_radius;
  int x_offset;
  int y_offset;
};

struct background {
  bool enabled;
  float clip;
  bool overrides_height;
  // User-configured cross height (background.height property), written only
  // by background_set_height. bounds.size.height is DERIVED output that
  // background_calculate_bounds overwrites on every layout (for a bracket
  // it holds the group length) and must never be read back as configured
  // height -- use background_configured_height() instead.
  uint32_t configured_height;

  // On a horizontal bar these are the insets at each end of the row; on a
  // side bar they inset the item inside the strip and also start the stack.
  int padding_left;
  int padding_right;
  // Screen coordinates, not bar coordinates: x_offset is always horizontal
  // and y_offset always vertical, so on a side bar y_offset moves the content
  // along the stack and x_offset moves it across the strip.
  int x_offset;
  int y_offset;
  uint32_t border_width;
  uint32_t corner_radius;

  CGRect bounds;
  struct image image;
  struct shadow shadow;
  struct color color;
  struct color border_color;

  // A linear gradient replaces the solid colour when enabled. The angle is in
  // degrees, counter-clockwise from a left-to-right gradient.
  bool gradient_enabled;
  float gradient_angle;
  struct color gradient_color_1;
  struct color gradient_color_2;

  struct background_clip** clips;
  uint32_t num_clips;
};

struct bar;

void background_init(struct background* background);
void background_calculate_bounds(struct background* background, CGFloat x, CGFloat y, uint32_t width, uint32_t height);

bool background_set_enabled(struct background* background, bool enabled);
bool background_set_color(struct background* background, uint32_t color);
bool background_set_height(struct background* background, uint32_t height);
// Configured cross height for group layout: reads configured storage,
// never bounds (bounds.height is derived and clobbered by layout).
uint32_t background_configured_height(struct background* background);
bool background_set_padding_left(struct background* background, uint32_t pad);
bool background_set_padding_right(struct background* background, uint32_t pad);
bool background_set_gradient_enabled(struct background* background, bool enabled);
bool background_set_gradient_angle(struct background* background, float angle);
bool background_set_gradient_color_1(struct background* background, uint32_t color);
bool background_set_gradient_color_2(struct background* background, uint32_t color);

void background_draw(struct background* background, CGContextRef context);

struct background_clip* background_get_clip(struct background* background, uint32_t adid);
void background_clip_bar(struct background* background, CGFloat offset_x, CGFloat offset_y, struct bar* bar);
bool background_has_clip_for_bar(struct background* background, struct bar* bar);
void background_clear_clip_for_bar(struct background* background, struct bar* bar);
bool background_clip_needs_update(struct background* background, struct bar* bar);
bool background_clips_bar(struct background* background);

void background_clear_pointers(struct background* background);
void background_copy(struct background* background, struct background* source);
void background_destroy(struct background* background);

void background_serialize(struct background* background, char* indent, FILE* rsp, bool detailed);
bool background_parse_sub_domain(struct background* background, FILE* rsp, struct token property, char* message);
