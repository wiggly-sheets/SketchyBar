#pragma once
#include <CoreText/CoreText.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "background.h"
#include "badge.h"
#include "font.h"
#include "text_line.h"

static inline uint32_t ceil_positive_float_to_uint32(CGFloat value) {
  if (!(value > 0)) return 0;
  if (value >= (CGFloat)UINT32_MAX) return UINT32_MAX;

  uint32_t integer = (uint32_t)value;
  return value > (CGFloat)integer ? integer + 1 : integer;
}

static inline bool token_to_int64(struct token token, int64_t* out) {
  if (!token.text || token.length == 0) return false;

  const char* text = token.text;
  uint32_t length = token.length;
  uint32_t i = 0;
  bool negative = false;
  if (text[i] == '-' || text[i] == '+') {
    negative = text[i] == '-';
    i++;
    if (i >= length) return false;
  }

  uint32_t base = 10;
  if (text[i] == '0' && i + 2 < length
      && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
    char after = text[i + 2];
    bool hex_digit = (after >= '0' && after <= '9')
                     || (after >= 'a' && after <= 'f')
                     || (after >= 'A' && after <= 'F');
    if (hex_digit) {
      base = 16;
      i += 2;
    }
  } else if (text[i] == '0' && i + 1 < length) {
    base = 8;
  }

  uint64_t limit = negative ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
  uint64_t value = 0;
  bool any_digit = false;
  for (; i < length; i++) {
    char c = text[i];
    uint32_t digit;
    if (c >= '0' && c <= '9') digit = (uint32_t)(c - '0');
    else if (c >= 'a' && c <= 'z') digit = (uint32_t)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'Z') digit = (uint32_t)(c - 'A' + 10);
    else return false;
    if (digit >= base) return false;
    if (value > (limit - digit) / base) return false;
    value = value * base + digit;
    any_digit = true;
  }
  if (!any_digit) return false;

  if (negative) {
    *out = value == (uint64_t)INT64_MAX + 1u ? INT64_MIN : -(int64_t)value;
  } else {
    *out = (int64_t)value;
  }
  return true;
}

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

// Shared line construction/measurement: text and badge round bounds identically;
// width differs only by font typographical_width and caller's leading-space count.
bool text_line_prepare(struct text_line* line, struct font* font, const char* string);
void text_line_measure(struct text_line* line,
                       struct font* font,
                       CGRect* bounds,
                       float* width,
                       float* advance,
                       bool count_leading_spaces);
