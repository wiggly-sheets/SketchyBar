#include "text.h"
#include "text_markup.h"
#include "bar_manager.h"

static CFDictionaryRef text_line_attributes(struct font* font) {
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

static bool text_install_line(struct text_line* line, CFAttributedStringRef attr_string) {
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
  return text_install_line(line, attr_string);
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
                       float* advance,
                       bool count_leading_spaces) {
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
  if (count_leading_spaces && !font->typographical_width && *width > 0) {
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

// Shared tail of both prepare paths: the line must already be set on text.
// Both paths store the rendered attributed string in line.attributed_string,
// so measurement counts leading spaces from the rendered line itself.
static void text_compute_metrics(struct text* text) {
  text_line_measure(&text->line, &text->font, &text->bounds, &text->width,
                    &text->advance, true);
}

static void text_calculate_truncated_width(struct text* text) {
  // max_chars operates on the raw string, escapes would leak into the
  // truncated copy: not supported together with markup.
  if (text->max_chars == 0 || text->markup) return;

  const char* read = text->string;
  uint32_t counter = 0;
  while (*read) {
    if ((*read & 0xC0) != 0x80) counter++;
    if (counter > text->max_chars) break;
    read++;
  }

  CFStringRef string = CFStringCreateWithBytes(NULL,
                                               (const UInt8*)text->string,
                                               (CFIndex)(read - text->string),
                                               kCFStringEncodingUTF8,
                                               false);
  if (!string) return;

  CFDictionaryRef attributes = text_line_attributes(&text->font);
  if (!attributes) {
    CFRelease(string);
    return;
  }
  CFAttributedStringRef attr_string = CFAttributedStringCreate(NULL,
                                                               string,
                                                               attributes);
  if (!attr_string) {
    CFRelease(attributes);
    CFRelease(string);
    return;
  }
  CTLineRef line = CTLineCreateWithAttributedString(attr_string);
  if (!line) {
    CFRelease(attr_string);
    CFRelease(attributes);
    CFRelease(string);
    return;
  }

  // Same measurement policy as the full line: typographical_width and
  // leading-space compensation apply to the truncated copy too.
  struct text_line measured = { line, attr_string, 0, 0 };
  CGRect bounds;
  float width;
  float advance;
  text_line_measure(&measured, &text->font, &bounds, &width, &advance,
                    true);
  text->width = width;

  CFRelease(line);
  CFRelease(attr_string);
  CFRelease(attributes);
  CFRelease(string);
}

static void text_reset_line_geometry(struct text* text) {
  text->line.ascent = 0;
  text->line.descent = 0;
  text->bounds = CGRectZero;
  text->width = 0.f;
  text->advance = 0.f;
}

static void text_prepare_line(struct text* text) {
  if (text->markup) {
    (void)font_ensure_current(&text->font);
    CFAttributedStringRef attr_string =
      text_markup_create_attributed_string(text);
    if (!attr_string) {
      text_reset_line_geometry(text);
      return;
    }

    if (!text_install_line(&text->line, attr_string)) {
      text_reset_line_geometry(text);
      return;
    }
  } else if (!text_line_prepare(&text->line, &text->font, text->string)) {
    // Helper already zeroed ascent/descent.
    text_reset_line_geometry(text);
    return;
  }

  text_compute_metrics(text);
  text_calculate_truncated_width(text);
}

static void text_destroy_line(struct text* text) {
  if (text->line.line) CFRelease(text->line.line);
  text->line.line = NULL;
  if (text->line.attributed_string) CFRelease(text->line.attributed_string);
  text->line.attributed_string = NULL;
}

bool text_set_max_chars(struct text* text, uint32_t max_chars) {
  if (text->max_chars == max_chars) return false;
  text->max_chars = max_chars;
  text_set_string(text, text->string, true);
  return true;
}

bool text_set_string(struct text* text, char* string, bool forced) {
  if (!string) return false;
  if (!forced && text->string && strcmp(text->string, string) == 0) { 
    if (!(string == text->string)) free(string);
    return false; 
  }
  if (text->line.line) text_destroy_line(text);
  if (string != text->string && text->string) free(text->string);
  text->string = string;
  text_prepare_line(text);
  return true;
}

void text_copy(struct text* text, struct text* source) {
  if (text == source) return;
  *text = *source;
  text_clear_pointers(text);
  font_copy(&text->font, &source->font);
  text_set_string(text, string_copy(source->string), true);
  badge_copy(&text->badge, &source->badge);
  background_copy(&text->background, &source->background);
}

bool text_set_font(struct text* text, char* font_string, bool forced) {
  bool changed = font_set(&text->font, font_string, forced);
  return changed;
}

void text_init(struct text* text) {
  text->drawing = true;
  text->highlight = false;
  text->has_const_width = false;
  text->advance_centering = false;
  text->markup = false;
  text->custom_width = 0;
  text->padding_left = 0;
  text->padding_right = 0;
  text->y_offset = 0;
  text->x_offset = 0;
  text->max_chars = 0;
  text->align = SLOT_LEFT;
  text->scroll = 0.f;
  text->scroll_duration = 100;
  text->width = 0.f;
  text->advance = 0.f;
  text->bounds = CGRectZero;
  // text_set_string below reads line.line, so it cannot rely on a zeroed caller.
  text->line = (struct text_line){ NULL, NULL, 0, 0 };

  shadow_init(&text->shadow);
  background_init(&text->background);
  font_init(&text->font);
  color_init(&text->color, 0xffffffff);
  color_init(&text->highlight_color, 0xff000000);
  badge_init(&text->badge);

  text->string = string_copy("");
  text_set_string(text, text->string, false);
}

static bool text_set_color(struct text* text, uint32_t color) {
  return color_set_hex(&text->color, color);
}

static bool text_set_highlight_color(struct text* text, uint32_t color) {
  return color_set_hex(&text->highlight_color, color);
}

static bool text_set_xoffset(struct text* text, int offset) {
  if (text->x_offset == offset) return false;
  text->x_offset = offset;
  return true;
}

static bool text_set_padding_left(struct text* text, int padding) {
  if (text->padding_left == padding) return false;
  text->padding_left = padding;
  return true;
}

static bool text_set_padding_right(struct text* text, int padding) {
  if (text->padding_right == padding) return false;
  text->padding_right = padding;
  return true;
}

static bool text_set_yoffset(struct text* text, int offset) {
  if (text->y_offset == offset) return false;
  text->y_offset = offset;
  return true;
}

static bool text_set_scroll_duration(struct text* text, int duration) {
  if (duration < 0) return false;
  text->scroll_duration = duration;
  return false;
}

static bool text_set_width(struct text* text, int width) {
  if (width < 0) {
    bool prev = text->has_const_width;
    text->has_const_width = false;
    return prev != text->has_const_width;
  }

  if (text->custom_width == width && text->has_const_width) return false;
  text->custom_width = width;
  text->has_const_width = true;
  return true;
}

void text_clear_pointers(struct text* text) {
  text->string = NULL;
  text->line.line = NULL;
  text->line.attributed_string = NULL;
  background_clear_pointers(&text->background);
  font_clear_pointers(&text->font);
  badge_clear_pointers(&text->badge);
}

uint32_t text_get_length(struct text* text, bool override) {
  if (!text->drawing) return 0;

  if (text->font.font_changed) {
    text_set_string(text, text->string, true);
  }

  float width = text->advance_centering && text->max_chars == 0
                ? text->advance
                : text->width;
  // Padding is signed; keep the length in int64_t and clamp on return.
  int64_t len = (int64_t)ceil_positive_float_to_uint32(width)
                + text->padding_left
                + text->padding_right;
  if ((!text->has_const_width || override)
      && text->background.enabled
      && text->background.image.enabled) {
    CGSize image_size = image_get_size(&text->background.image);
    if (image_size.width > (CGFloat)len) {
      if (!(image_size.width > 0.f)) return 0;
      if (image_size.width >= (CGFloat)UINT32_MAX) return UINT32_MAX;
      return (uint32_t)image_size.width;
    }
  }

  if (text->has_const_width && !override) return text->custom_width;
  if (len < 0) return 0;
  if (len > (int64_t)UINT32_MAX) return UINT32_MAX;
  return (uint32_t)len;
}

uint32_t text_get_height(struct text* text) {
  return text->drawing ? text->bounds.size.height : 0;
}

void text_destroy(struct text* text) {
  background_destroy(&text->background);
  font_destroy(&text->font);
  badge_destroy(&text->badge);

  if (text->string) free(text->string);
  text_destroy_line(text);
  text_clear_pointers(text);
}

static void text_calculate_bounds_at(struct text* text, float x, float y) {
  if (text->font.font_changed && text->string)
    text_set_string(text, text->string, true);

  if (text->align == SLOT_CENTER && text->has_const_width) {
    text->bounds.origin.x = x + text->x_offset
                            + (CGFloat)((int64_t)text->custom_width
                                        - (int64_t)text_get_length(text, true)) / 2.f;
  } else if (text->align == SLOT_RIGHT && text->has_const_width) {
    text->bounds.origin.x = x + text->x_offset
                            + (CGFloat)((int64_t)text->custom_width
                                        - (int64_t)text_get_length(text, true));
  } else {
    text->bounds.origin.x = x + text->x_offset;
  }

  text->bounds.origin.y = y - ((text->line.ascent
                                - text->line.descent) / 2);

  if (text->background.enabled) {
    // bounds.size.height is derived output that layout overwrites
    // (background.h); read the configured override through its accessor.
    uint32_t height = text->background.overrides_height
                      ? background_configured_height(&text->background)
                      : text->bounds.size.height;

    background_calculate_bounds(&text->background,
                                x + text->x_offset,
                                y,
                                text_get_length(text, false),
                                height                       );
  }

  CGRect badge_parent;
  if (text->background.enabled) {
    badge_parent = text->background.bounds;
    badge_parent.origin.x += text->background.x_offset;
    badge_parent.origin.y += text->background.y_offset;
  } else {
    badge_parent = text->bounds;
    badge_parent.origin.x += text->padding_left;
    badge_parent.origin.y += text->y_offset - text->line.descent;
    badge_parent.size.width = text->advance_centering && text->max_chars == 0
                              ? text->advance
                              : text->width;
  }

  badge_calculate_bounds(&text->badge, badge_parent);
}

void text_calculate_bounds(struct text* text, uint32_t x, uint32_t y) {
  text_calculate_bounds_at(text, x, y);
}

void text_calculate_bounds_f(struct text* text, float x, float y) {
  text_calculate_bounds_at(text, x, y);
}

bool text_set_scroll(struct text* text, float scroll) {
  if (text->scroll == scroll) return false;
  text->scroll = scroll;
  return true;
}

bool text_animate_scroll(struct text* text) {
  if (text->max_chars == 0) return false;
  if (text->scroll != 0) return false;
  if (text->has_const_width && text->custom_width < text->width) return false;
  if (text->width == 0 || text->width == text->bounds.size.width) return false;

  double scroll_duration = (double)text->scroll_duration
                               * ((double)text->bounds.size.width
                                  / (double)text->width);
  if (!(scroll_duration > 0)) scroll_duration = 0;
  if (scroll_duration >= (double)UINT32_MAX) scroll_duration = (double)UINT32_MAX;
  g_bar_manager.animator.duration = (uint32_t)scroll_duration;
  g_bar_manager.animator.interp_function = INTERP_FUNCTION_LINEAR;

  bool needs_refresh = false;
  ANIMATE_FLOAT(text_set_scroll,
                text,
                text->scroll,
                max(text->bounds.size.width, 0));

  struct animation* animation = animation_create();
  float initial_value = text->scroll;
  float final_value = -max(text->width, 0);

  animation_setup(animation,
                  (void*)text,
                  (bool (*)(void*, int))text_set_scroll,
                  *(int*)&initial_value,
                  *(int*)&final_value,
                  0,
                  INTERP_FUNCTION_LINEAR );
  animation->as_float = true;
  animator_add(&g_bar_manager.animator, animation);

  g_bar_manager.animator.duration = text->scroll_duration;
  ANIMATE_FLOAT(text_set_scroll, text, text->scroll, 0);

  g_bar_manager.animator.duration = 0;
  g_bar_manager.animator.interp_function = '\0';

  return needs_refresh;
}

// Shadow pass over markup: explicit run colours in the line override the
// context fill colour, so copy the prepared runs with every run forced to the
// shadow colour. The normal pass keeps the line's own colours.
static CTLineRef text_shadow_line(struct text* text) {
  if (!text->line.attributed_string) return NULL;

  CFMutableAttributedStringRef shadow_string =
    CFAttributedStringCreateMutableCopy(NULL, 0, text->line.attributed_string);
  if (!shadow_string) return NULL;

  CFRange all = CFRangeMake(0, CFAttributedStringGetLength(shadow_string));
  CFAttributedStringRemoveAttribute(shadow_string,
                                    all,
                                    kCTForegroundColorFromContextAttributeName);
  CGColorRef shadow_color = CGColorCreateGenericRGB(text->shadow.color.r,
                                                    text->shadow.color.g,
                                                    text->shadow.color.b,
                                                    text->shadow.color.a);
  if (shadow_color) {
    CFAttributedStringSetAttribute(shadow_string,
                                   all,
                                   kCTForegroundColorAttributeName,
                                   shadow_color);
    CGColorRelease(shadow_color);
  }

  CTLineRef line = CTLineCreateWithAttributedString(shadow_string);
  CFRelease(shadow_string);
  return line;
}

void text_draw(struct text* text, CGContextRef context) {
  if (!text->drawing) return;
  if (text->background.enabled)
    background_draw(&text->background, context);

  // text_prepare_line models a failed prepare as a NULL line; there is
  // nothing to draw then (the badge is the owner's job, see text.h).
  if (!text->line.line) return;

  CGContextSaveGState(context);
  if (text->max_chars > 0) {
    CGMutablePathRef path = CGPathCreateMutable();
    CGRect bounds = text->bounds;
    bounds.size.width = text->width;
    bounds.origin.x += text->padding_left;
    bounds.origin.y = -9999.f;
    bounds.size.height = 2.f*9999.f;

    CGPathAddRect(path, NULL, bounds);

    CGContextAddPath(context, path);
    CGContextClip(context);
    CFRelease(path);
  }

  if (text->shadow.enabled) {
    CGContextSetRGBFillColor(context,
                             text->shadow.color.r,
                             text->shadow.color.g,
                             text->shadow.color.b,
                             text->shadow.color.a );

    CGRect bounds = shadow_get_bounds(&text->shadow, text->bounds);
    CGContextSetTextPosition(context,
                             bounds.origin.x + text->padding_left,
                             bounds.origin.y + text->y_offset     );
    if (text->markup) {
      CTLineRef shadow_line = text_shadow_line(text);
      if (shadow_line) {
        CTLineDraw(shadow_line, context);
        CFRelease(shadow_line);
      }
    } else {
      CTLineDraw(text->line.line, context);
    }
  }

  struct color color = text->highlight ? text->highlight_color : text->color;
  CGContextSetRGBFillColor(context, color.r, color.g, color.b, color.a);

  CGContextSetTextPosition(context,
                           text->bounds.origin.x + text->padding_left
                           - text->scroll,
                           text->bounds.origin.y + text->y_offset    );
  CTLineDraw(text->line.line, context);
  CGContextRestoreGState(context);
}

void text_serialize(struct text* text, char* indent, FILE* rsp) {
  char align[32] = { 0 };
  switch (text->align) {
    case SLOT_LEFT:
      snprintf(align, 32, "left");
      break;
    case SLOT_RIGHT:
      snprintf(align, 32, "right");
      break;
    case SLOT_CENTER:
      snprintf(align, 32, "center");
      break;
    case BAR_SIDE_BOTTOM:
      snprintf(align, 32, "bottom");
      break;
    case BAR_SIDE_TOP:
      snprintf(align, 32, "top");
      break;
    default:
      snprintf(align, 32, "invalid");
      break;
  }

  char* escaped_string = escape_string(text->string);
  char* escaped_family = escape_string(text->font.family);
  char* escaped_style = escape_string(text->font.style);
  char* escaped_features = escape_string(text->font.features);
  fprintf(rsp, "%s\"value\": \"%s\",\n"
               "%s\"drawing\": \"%s\",\n"
               "%s\"markup\": \"%s\",\n"
               "%s\"highlight\": \"%s\",\n"
               "%s\"color\": \"0x%x\",\n"
               "%s\"highlight_color\": \"0x%x\",\n"
               "%s\"x_offset\": %d,\n"
               "%s\"padding_left\": %d,\n"
               "%s\"padding_right\": %d,\n"
               "%s\"y_offset\": %d,\n"
               "%s\"font\": \"%s:%s:%.2f\",\n"
               "%s\"font_features\": \"%s\",\n"
               "%s\"font_typographical_width\": \"%s\",\n"
               "%s\"width\": %d,\n"
               "%s\"max_chars\": %u,\n"
               "%s\"scroll_duration\": %d,\n"
               "%s\"align\": \"%s\",\n"
               "%s\"background\": {\n",
               indent, escaped_string ? escaped_string : "(null)",
               indent, format_bool(text->drawing),
               indent, format_bool(text->markup),
               indent, format_bool(text->highlight),
               indent, text->color.hex,
               indent, text->highlight_color.hex,
               indent, text->x_offset,
               indent, text->padding_left,
               indent, text->padding_right,
               indent, text->y_offset,
               indent, escaped_family ? escaped_family : "(null)",
               escaped_style ? escaped_style : "(null)", text->font.size,
               indent, escaped_features ? escaped_features : "",
               indent, format_bool(text->font.typographical_width),
               indent, text->has_const_width ? (int)text->custom_width : -1,
               indent, text->max_chars,
               indent, text->scroll_duration,
               indent, align, indent                                        );
  free(escaped_string);
  free(escaped_family);
  free(escaped_style);
  free(escaped_features);

  char* deeper_indent = indent_deeper(indent);
  background_serialize(&text->background, deeper_indent, rsp, true);

  fprintf(rsp, "\n%s},\n%s\"badge\": {\n", indent, indent);
  badge_serialize(&text->badge, deeper_indent, rsp);
  fprintf(rsp, "\n%s},\n%s\"shadow\": {\n", indent, indent);
  shadow_serialize(&text->shadow, deeper_indent, rsp);
  fprintf(rsp, "\n%s}", indent);
  free(deeper_indent);
}

struct text_subdomain_context {
  struct text* text;
  bool result;
};

static bool text_subdomain_background(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = background_parse_sub_domain(&subdomain_context->text->background,
                                                          rsp,
                                                          token_from_cstr(property),
                                                          message);
  return true;
}

static bool text_subdomain_shadow(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = shadow_parse_sub_domain(&subdomain_context->text->shadow,
                                                      rsp,
                                                      token_from_cstr(property),
                                                      message);
  return true;
}

static bool text_subdomain_badge(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = badge_parse_sub_domain(&subdomain_context->text->badge,
                                                     rsp,
                                                     token_from_cstr(property),
                                                     message);
  return true;
}

static bool text_subdomain_font(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = font_parse_sub_domain(&subdomain_context->text->font,
                                                    rsp,
                                                    token_from_cstr(property),
                                                    message);
  return true;
}

static bool text_subdomain_color(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->text->color,
                                                     rsp,
                                                     token_from_cstr(property),
                                                     message);
  return true;
}

static bool text_subdomain_highlight_color(FILE* rsp, const char* property, char* message, void* context) {
  struct text_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->text->highlight_color,
                                                     rsp,
                                                     token_from_cstr(property),
                                                     message);
  return true;
}

bool text_parse_sub_domain(struct text* text, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(text_set_color,
                  text,
                  text->color.hex,
                  token_to_int(token));
  }
  else if (token_equals(property, PROPERTY_HIGHLIGHT)) {
    bool highlight = evaluate_boolean_state(get_token(&message),
                                             text->highlight    );
    if (g_bar_manager.animator.duration > 0) {
      if (text->highlight && !highlight) {
        animator_cancel(&g_bar_manager.animator,
                        text,
                        (animator_function*)text_set_color);

        uint32_t target = text->color.hex;
        text_set_color(text, text->highlight_color.hex);

        ANIMATE_BYTES(text_set_color,
                      text,
                      text->color.hex,
                      target          );
      }
      else if (!text->highlight && highlight) {
        animator_cancel(&g_bar_manager.animator,
                        text,
                        (animator_function*)text_set_highlight_color);

        uint32_t target = text->highlight_color.hex;
        text_set_highlight_color(text, text->color.hex);

        ANIMATE_BYTES(text_set_highlight_color,
                      text,
                      text->highlight_color.hex,
                      target                    );
      }
    }

    needs_refresh = text->highlight != highlight;
    text->highlight = highlight;
  } else if (token_equals(property, PROPERTY_FONT))
    needs_refresh = text_set_font(text, string_copy(message), false);
  else if (token_equals(property, PROPERTY_HIGHLIGHT_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(text_set_highlight_color,
                  text,
                  text->highlight_color.hex,
                  token_to_int(token)       );

  } else if (token_equals(property, PROPERTY_XOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(text_set_xoffset,
            text,
            text->x_offset,
            token_to_int(token));
  } else if (token_equals(property, PROPERTY_PADDING_LEFT)) {
    struct token token = get_token(&message);
    ANIMATE(text_set_padding_left,
            text,
            text->padding_left,
            token_to_int(token)  );

  } else if (token_equals(property, PROPERTY_PADDING_RIGHT)) {
    struct token token = get_token(&message);
    ANIMATE(text_set_padding_right,
            text,
            text->padding_right,
            token_to_int(token)    );

  } else if (token_equals(property, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(text_set_yoffset,
            text,
            text->y_offset,
            token_to_int(token));

  } else if (token_equals(property, PROPERTY_SCROLL_DURATION)) {
    struct token token = get_token(&message);
    text_set_scroll_duration(text, token_to_int(token));
  } else if (token_equals(property, PROPERTY_WIDTH)) {
    struct token token = get_token(&message);
    if (token_equals(token, ARGUMENT_DYNAMIC)) {
      ANIMATE(text_set_width,
              text,
              text->custom_width,
              text_get_length(text, true));

      struct animation* animation = animation_create();
      animation_setup(animation,
                      text,
                      (bool (*)(void*, int))&text_set_width,
                      text->custom_width,
                      -1,
                      0,
                      INTERP_FUNCTION_LINEAR               );
      animator_add(&g_bar_manager.animator, animation);
    }
    else {
      ANIMATE(text_set_width,
              text,
              text_get_length(text, false),
              token_to_int(token)          );
    }
  } else if (token_equals(property, PROPERTY_DRAWING)) {
    bool prev = text->drawing;
    text->drawing = evaluate_boolean_state(get_token(&message), text->drawing);
    return prev != text->drawing;
  } else if (token_equals(property, PROPERTY_ALIGN)) {
    struct token token = get_token(&message);
    char align;
    if (!align_token_value(token, &align, true)) {
      respond(rsp, "[!] Text: Invalid align '%.*s'\n", token.length, token.text);
      return false;
    }
    char prev = text->align;
    text->align = align;
    return prev != text->align;
  } else if (token_equals(property, PROPERTY_STRING)
             || token_equals(property, PROPERTY_VALUE)) {
    uint32_t pre_width = text_get_length(text, false);
    bool changed = text_set_string(text,
                                   token_to_string(get_token(&message)),
                                   false                                );

    if (changed
        && g_bar_manager.animator.duration > 0) {
      uint32_t post_width = text_get_length(text, false);
      if (post_width != pre_width) {
        text_set_width(text, pre_width);
        ANIMATE(text_set_width, text, pre_width, post_width);

        struct animation* animation = animation_create();
        animation_setup(animation,
                        text,
                        (bool (*)(void*, int))&text_set_width,
                        text->custom_width,
                        -1,
                        0,
                        INTERP_FUNCTION_LINEAR               );
        animator_add(&g_bar_manager.animator, animation);
      }
    }

    return changed;
  } else if (token_equals(property, SUB_DOMAIN_BADGE)) {
    return badge_set_value(&text->badge, token_to_string(get_token(&message)));
  } else if (token_equals(property, PROPERTY_MAX_CHARS)) {
    struct token token = get_token(&message);
    int64_t parsed_max_chars;
    if (!token_to_int64(token, &parsed_max_chars) || parsed_max_chars < 0
        || parsed_max_chars > (int64_t)UINT32_MAX) {
      respond(rsp, "[!] Text: Invalid max_chars '%.*s'\n", token.length, token.text);
      return false;
    }
    uint32_t max_chars = (uint32_t)parsed_max_chars;
    if (max_chars > 0 && text->markup) {
      respond(rsp, "[!] Text: markup and max_chars cannot be used together\n");
      return false;
    }
    return text_set_max_chars(text, max_chars);
  } else if (token_equals(property, PROPERTY_MARKUP)) {
    bool prev = text->markup;
    bool markup = evaluate_boolean_state(get_token(&message), text->markup);
    if (markup && text->max_chars > 0) {
      respond(rsp, "[!] Text: markup and max_chars cannot be used together\n");
      return false;
    }
    text->markup = markup;
    if (prev != text->markup) text_set_string(text, text->string, true);
    return prev != text->markup;
  } else if (token_equals(property, PROPERTY_PERCENTAGE)
             || token_equals(property, PROPERTY_SYMBOL_COLOR)
             || token_equals(property, PROPERTY_SYMBOL_MODE)
             || token_equals(property, PROPERTY_ROTATION)) {
    // Documented icon shorthand (README Icons table): these belong to the
    // background image. Harmless for label.*: it parses its own image.
    return image_parse_sub_domain(&text->background.image, rsp, property, message);
  }
  else {
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      struct text_subdomain_context subdomain_context = { text, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_BACKGROUND,      text_subdomain_background,      &subdomain_context },
        { SUB_DOMAIN_SHADOW,          text_subdomain_shadow,          &subdomain_context },
        { SUB_DOMAIN_BADGE,           text_subdomain_badge,           &subdomain_context },
        { SUB_DOMAIN_FONT,            text_subdomain_font,            &subdomain_context },
        { SUB_DOMAIN_COLOR,           text_subdomain_color,           &subdomain_context },
        { SUB_DOMAIN_HIGHLIGHT_COLOR, text_subdomain_highlight_color, &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.result;
      }
      respond(rsp,
              "[!] Text: Invalid subdomain '%.*s' \n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp, "[!] Text: Invalid property '%.*s'\n",
              (int)property.length, property.text);
    }
  }

  return needs_refresh;
}
