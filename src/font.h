#pragma once
#include <CoreText/CoreText.h>
#include <stdint.h>
#include <string.h>
#include "misc/helpers.h"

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
void font_copy(struct font* dst, struct font* src);
bool font_ensure_current(struct font* font);
void font_clear_pointers(struct font* font);

bool font_parse_sub_domain(struct font* font, FILE* rsp, struct token property, char* message);
