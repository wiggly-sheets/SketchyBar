#pragma once
#include <CoreText/CoreText.h>
#include <stdint.h>
#include <string.h>
#include "misc/helpers.h"

// Bit-level finiteness test for stored floats: isfinite may fold under
// -ffast-math, and NaN passes every ordinary comparison.
static inline bool float_is_finite(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof bits);
  return (bits & 0x7fffffffu) < 0x7f800000u;
}

struct font {
  CTFontRef ct_font;

  bool font_changed;
  bool typographical_width;
  float size;
  char* family;
  char* style;
  char* features;
};

void font_register(char* font_path);

void font_init(struct font* font);
void font_destroy(struct font* font);
bool font_set(struct font* font, char* font_string, bool forced);
bool font_set_size(struct font* font, float size);
bool font_set_family(struct font* font, char* family, bool forced);
bool font_set_style(struct font* font, char* style, bool forced);
bool font_set_typographical_width(struct font* font, bool typographical_width);
void font_copy(struct font* dst, struct font* src);
bool font_create_ctfont(struct font* font);
bool font_ensure_current(struct font* font);
void font_clear_pointers(struct font* font);

bool font_parse_sub_domain(struct font* font, FILE* rsp, struct token property, char* message);
