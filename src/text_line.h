#pragma once
#include <CoreText/CoreText.h>
#include <stdint.h>

struct font;

static inline uint32_t ceil_positive_float_to_uint32(CGFloat value) {
  if (!(value > 0)) return 0;
  if (value >= (CGFloat)UINT32_MAX) return UINT32_MAX;

  uint32_t integer = (uint32_t)value;
  return value > (CGFloat)integer ? integer + 1 : integer;
}

// CoreText line state shared by struct text and struct badge. Both create and
// measure their lines through this header. It lives in its own header because
// text.h includes badge.h (struct text holds struct badge by value), so
// badge.h must not include text.h.
struct text_line {
  CTLineRef line;
  // Owned reference to the attributed string the line was built from; the
  // rendered leading-space count is measured from it.
  CFAttributedStringRef attributed_string;
  CGFloat ascent;
  CGFloat descent;
};

CFDictionaryRef text_line_attributes(struct font* font);
bool text_line_install(struct text_line* line, CFAttributedStringRef attr_string);
bool text_line_prepare(struct text_line* line, struct font* font, const char* string);
void text_line_measure(struct text_line* line,
                       struct font* font,
                       CGRect* bounds,
                       float* width,
                       float* advance);
