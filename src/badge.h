#pragma once
#include <CoreText/CoreText.h>
#include "background.h"
#include "font.h"

// CoreText line state shared by struct text and struct badge. Both create and
// measure their lines through text.h. It lives in badge.h because text.h
// includes badge.h (struct text holds struct badge by value), so badge.h must
// not include text.h.
struct text_line {
  CTLineRef line;
  CGFloat ascent;
  CGFloat descent;
};

enum badge_anchor {
  BADGE_ANCHOR_TOP_LEFT,
  BADGE_ANCHOR_TOP_CENTER,
  BADGE_ANCHOR_TOP_RIGHT,
  BADGE_ANCHOR_CENTER_LEFT,
  BADGE_ANCHOR_CENTER,
  BADGE_ANCHOR_CENTER_RIGHT,
  BADGE_ANCHOR_BOTTOM_LEFT,
  BADGE_ANCHOR_BOTTOM_CENTER,
  BADGE_ANCHOR_BOTTOM_RIGHT,
};

struct badge {
  bool drawing;
  bool has_const_width;
  bool advance_centering;

  char align;
  char* string;

  int x_offset;
  int y_offset;
  int text_x_offset;
  int text_y_offset;
  uint32_t custom_width;
  float width;
  float advance;

  CGRect bounds;

  enum badge_anchor anchor;
  struct font font;
  struct text_line line;
  struct color color;
  struct background background;
};

void badge_init(struct badge* badge);
void badge_clear_pointers(struct badge* badge);
// Precondition: badge must already be destroyed/cleared; badge_copy never
// frees dest contents. Images are reference-copied (image_copy), so path and
// symbol_name are not carried over.
void badge_copy(struct badge* badge, struct badge* source);
void badge_calculate_bounds(struct badge* badge, CGRect parent);
void badge_draw(struct badge* badge, CGContextRef context);
void badge_destroy(struct badge* badge);
void badge_serialize(struct badge* badge, char* indent, FILE* rsp);
bool badge_set_value(struct badge* badge, char* string);
bool badge_parse_sub_domain(struct badge* badge, FILE* rsp, struct token property, char* message);
