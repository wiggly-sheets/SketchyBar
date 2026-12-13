#include "text_line.h"
#include "font.h"

CFDictionaryRef text_line_attributes(struct font* font) {
  if (!font->ct_font) return NULL;

  const void *keys[] = { kCTFontAttributeName,
                         kCTForegroundColorFromContextAttributeName };
  const void *values[] = { font->ct_font, kCFBooleanTrue };
  return CFDictionaryCreate(NULL,
                            keys,
                            values,
                            array_count(keys),
                            &kCFTypeDictionaryKeyCallBacks,
                            &kCFTypeDictionaryValueCallBacks);
}

static CFAttributedStringRef text_line_attributed_string(struct font* font, char* string) {
  CFStringRef cf_string = CFStringCreateWithCString(NULL, string, kCFStringEncodingUTF8);
  if (!cf_string)
    cf_string = CFStringCreateWithCString(NULL,
                                          "Warning: Malformed UTF-8 string",
                                          kCFStringEncodingUTF8             );
  if (!cf_string) return NULL;

  CFDictionaryRef attributes = text_line_attributes(font);
  if (!attributes) {
    CFRelease(cf_string);
    return NULL;
  }
  CFAttributedStringRef attr_string = CFAttributedStringCreate(NULL, cf_string, attributes);

  CFRelease(cf_string);
  CFRelease(attributes);
  return attr_string;
}

bool text_line_install(struct text_line* line, CFAttributedStringRef attr_string) {
  if (!attr_string) return false;
  if (line->line) CFRelease(line->line);
  line->line = NULL;
  if (line->attributed_string) CFRelease(line->attributed_string);
  line->attributed_string = attr_string;
  line->line = CTLineCreateWithAttributedString(attr_string);
  if (!line->line) {
    CFRelease(line->attributed_string);
    line->attributed_string = NULL;
    return false;
  }
  return true;
}

bool text_line_prepare(struct text_line* line, struct font* font, const char* string) {
  (void)font_ensure_current(font);

  if (line->line) CFRelease(line->line);
  line->line = NULL;
  if (line->attributed_string) CFRelease(line->attributed_string);
  line->attributed_string = NULL;
  line->ascent = 0;
  line->descent = 0;

  CFAttributedStringRef attr_string =
    text_line_attributed_string(font, (char*)string);
  if (!attr_string) return false;

  // Keep the rendered string with the line; measurement counts leading
  // spaces from it rather than from the source text.
  return text_line_install(line, attr_string);
}

static uint32_t text_saturating_uint32(CGFloat value) {
  if (!(value > 0)) return 0;
  if (value >= (CGFloat)UINT32_MAX) return UINT32_MAX;
  return (uint32_t)value;
}

static int32_t text_saturating_int32(CGFloat value) {
  if (value != value) return 0;
  if (value <= (CGFloat)INT32_MIN) return INT32_MIN;
  if (value >= (CGFloat)INT32_MAX) return INT32_MAX;
  return (int32_t)value;
}

static CFIndex text_line_leading_spaces(struct text_line* line) {
  if (!line || !line->attributed_string) return 0;
  CFStringRef string = CFAttributedStringGetString(line->attributed_string);
  CFIndex length = CFStringGetLength(string);
  CFIndex leading = 0;
  while (leading < length && CFStringGetCharacterAtIndex(string, leading) == ' ')
    leading++;
  return leading;
}

void text_line_measure(struct text_line* line,
                       struct font* font,
                       CGRect* bounds,
                       float* width,
                       float* advance) {
  double typographical_width = CTLineGetTypographicBounds(line->line,
                                                          &line->ascent,
                                                          &line->descent,
                                                          NULL                );
  *advance = typographical_width;

  *bounds = CTLineGetBoundsWithOptions(line->line,
                                       kCTLineBoundsUseGlyphPathBounds);

  bounds->size.width = text_saturating_uint32(bounds->size.width + 1.5);
  bounds->size.height = text_saturating_uint32(bounds->size.height + 1.5);
  bounds->origin.x = text_saturating_int32(bounds->origin.x + 0.5);
  bounds->origin.y = text_saturating_int32(bounds->origin.y + 0.5);

  *width = font->typographical_width
           ? (float)text_saturating_uint32(typographical_width + 0.5)
           : bounds->size.width;

  // Glyph path bounds ignore leading whitespace, but CTLineDraw still
  // advances past it, so count it to keep the label from being clipped.
  // Typographic advance already includes it. Count from the rendered line
  // itself, not the source string: a malformed-UTF-8 source is drawn as the
  // warning string, whose leading spaces are none.
  if (!font->typographical_width && *width > 0) {
    CFIndex leading = text_line_leading_spaces(line);
    CFIndex line_length = line->line ? CTLineGetStringRange(line->line).length : 0;
    if (leading > line_length) leading = line_length;
    if (leading > 0) {
      *width += (float)text_saturating_uint32(
                    CTLineGetOffsetForStringIndex(line->line, leading, NULL)
                    + 0.5);
    }
  }
}
