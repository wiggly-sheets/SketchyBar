#pragma once
#include <CoreText/CoreText.h>
#include "background.h"
#include "badge.h"
#include "font.h"
#include "text_line.h"

static inline uint32_t ceil_positive_float_to_uint32(float value) {
  if (!(value > 0.f)) return 0;
  if (value >= (float)UINT32_MAX) return UINT32_MAX;

  uint32_t integer = (uint32_t)value;
  return value > (float)integer ? integer + 1 : integer;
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
  // Baked markup runs for line (NULL unless markup); the shadow pass copies
  // them to override run colours without re-parsing.
  CFAttributedStringRef line_attributed;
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
// frees dest contents. Copies font, markup, string, badge and background;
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
                       const char* string,
                       bool count_leading_spaces);
