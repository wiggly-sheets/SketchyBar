#pragma once
#include <CoreText/CoreText.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "background.h"
#include "badge.h"
#include "font.h"
#include "text_line.h"

static inline bool align_token_value(struct token token, char* align,
                                     bool allow_side_alignment) {
  if (token_equals(token, "left")) {
    *align = SLOT_LEFT;
    return true;
  }
  if (token_equals(token, "center") || token_equals(token, "centre")) {
    *align = SLOT_CENTER;
    return true;
  }
  if (token_equals(token, "right")) {
    *align = SLOT_RIGHT;
    return true;
  }
  if (allow_side_alignment && token_equals(token, "top")) {
    *align = BAR_SIDE_TOP;
    return true;
  }
  if (allow_side_alignment && token_equals(token, "bottom")) {
    *align = BAR_SIDE_BOTTOM;
    return true;
  }
  return false;
}

struct text {
  bool highlight;
  bool drawing;
  bool has_const_width;
  bool markup;
  bool advance_centering;

  char align;
  char* string;

  int x_offset;
  int y_offset;
  int padding_left;
  int padding_right;
  uint32_t custom_width;
  uint32_t max_chars;
  uint32_t scroll_duration;
  float scroll;
  float width;
  float advance;

  CGRect bounds;

  struct font font;
  struct text_line line;
  struct color color;
  struct color highlight_color;
  struct shadow shadow;

  struct background background;
  struct badge badge;
};

void text_init(struct text* text);
void text_clear_pointers(struct text* text);
uint32_t text_get_length(struct text* text, bool override);
uint32_t text_get_height(struct text* text);
bool text_set_string(struct text* text, char* string, bool forced);
bool text_set_font(struct text* text, char* font_string, bool forced);
// Precondition: text must already be destroyed/cleared; text_copy never
// frees dest contents. Copies scalar state by struct assignment, drops the
// shared pointers, then deepens font, string, badge and background;
// background_copy carries the full image state (path, symbol_name, data_ref).
void text_copy(struct text* text, struct text* source);

bool text_animate_scroll(struct text* text);
void text_calculate_bounds(struct text* text, uint32_t x, uint32_t y);
void text_calculate_bounds_f(struct text* text, float x, float y);
// Draws the background and the text line only. The badge is NOT drawn here:
// owners that want it call badge_draw afterwards, at the z-order they choose
// (bar_item draws it after ring/slider, which text_draw must not reorder).
void text_draw(struct text* text, CGContextRef context);
void text_destroy(struct text* text);

void text_serialize(struct text* text, char* indent, FILE* rsp);
bool text_parse_sub_domain(struct text* text, FILE* rsp, struct token property, char* message);

