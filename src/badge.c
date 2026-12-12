#include "badge.h"
#include "text.h"
#include "bar_manager.h"

static void badge_reset_line_geometry(struct badge* badge) {
  badge->line.ascent = 0;
  badge->line.descent = 0;
  badge->bounds = CGRectZero;
  badge->width = 0.f;
  badge->advance = 0.f;
}

static void badge_prepare_line(struct badge* badge) {
  if (!text_line_prepare(&badge->line, &badge->font, badge->string)) {
    badge_reset_line_geometry(badge);
    return;
  }

  text_line_measure(&badge->line,
                    &badge->font,
                    &badge->bounds,
                    &badge->width,
                    &badge->advance,
                    true);
}

static bool badge_set_string(struct badge* badge, char* string, bool forced) {
  if (!string) return false;
  if (!forced && badge->string && strcmp(badge->string, string) == 0) {
    if (string != badge->string) free(string);
    return false;
  }

  if (string != badge->string && badge->string) free(badge->string);
  badge->string = string;
  badge_prepare_line(badge);
  return true;
}
bool badge_set_value(struct badge* badge, char* string) {
  if (!string) return false;

  bool drawing = string[0] != '\0';
  bool changed = badge->drawing != drawing;
  badge->drawing = drawing;
  return badge_set_string(badge, string, false) || changed;
}


static bool badge_set_font(struct badge* badge, char* font_string, bool forced) {
  return font_set(&badge->font, font_string, forced);
}

static bool badge_set_color(struct badge* badge, uint32_t color) {
  return color_set_hex(&badge->color, color);
}

static bool badge_set_xoffset(struct badge* badge, int offset) {
  if (badge->x_offset == offset) return false;
  badge->x_offset = offset;
  return true;
}

static bool badge_set_yoffset(struct badge* badge, int offset) {
  if (badge->y_offset == offset) return false;
  badge->y_offset = offset;
  return true;
}

static bool badge_set_text_xoffset(struct badge* badge, int offset) {
  if (badge->text_x_offset == offset) return false;
  badge->text_x_offset = offset;
  return true;
}

static bool badge_set_text_yoffset(struct badge* badge, int offset) {
  if (badge->text_y_offset == offset) return false;
  badge->text_y_offset = offset;
  return true;
}

static bool badge_set_width(struct badge* badge, int width) {
  if (width < 0) {
    bool prev = badge->has_const_width;
    badge->has_const_width = false;
    return prev != badge->has_const_width;
  }

  if (badge->custom_width == width && badge->has_const_width) return false;
  badge->custom_width = width;
  badge->has_const_width = true;
  return true;
}

static bool badge_set_anchor(struct badge* badge, enum badge_anchor anchor) {
  if (badge->anchor == anchor) return false;
  badge->anchor = anchor;
  return true;
}

static CGFloat badge_get_text_width(struct badge* badge) {
  if (badge->font.font_changed)
    badge_set_string(badge, badge->string, true);

  return badge->advance_centering ? badge->advance : badge->width;
}

static uint32_t badge_get_natural_box_width(struct badge* badge) {
  CGFloat width = badge_get_text_width(badge);
  if (badge->background.enabled && badge->background.image.enabled) {
    CGSize image_size = image_get_size(&badge->background.image);
    if (image_size.width > width)
      width = image_size.width;
  }

  return ceil_positive_float_to_uint32(width);
}

static uint32_t badge_get_box_width(struct badge* badge) {
  return badge->has_const_width
         ? badge->custom_width
         : badge_get_natural_box_width(badge);
}

static const char* badge_anchor_to_string(enum badge_anchor anchor) {
  switch (anchor) {
    case BADGE_ANCHOR_TOP_LEFT: return "top_left";
    case BADGE_ANCHOR_TOP_CENTER: return "top_center";
    case BADGE_ANCHOR_TOP_RIGHT: return "top_right";
    case BADGE_ANCHOR_CENTER_LEFT: return "center_left";
    case BADGE_ANCHOR_CENTER: return "center";
    case BADGE_ANCHOR_CENTER_RIGHT: return "center_right";
    case BADGE_ANCHOR_BOTTOM_LEFT: return "bottom_left";
    case BADGE_ANCHOR_BOTTOM_CENTER: return "bottom_center";
    case BADGE_ANCHOR_BOTTOM_RIGHT: return "bottom_right";
    default: return "invalid";
  }
}

static bool badge_parse_anchor(struct token token, enum badge_anchor* anchor) {
  if (token_equals(token, "top_left")) {
    *anchor = BADGE_ANCHOR_TOP_LEFT;
    return true;
  } else if (token_equals(token, "top_center") || token_equals(token, "top_centre")) {
    *anchor = BADGE_ANCHOR_TOP_CENTER;
    return true;
  } else if (token_equals(token, "top_right")) {
    *anchor = BADGE_ANCHOR_TOP_RIGHT;
    return true;
  } else if (token_equals(token, "center_left") || token_equals(token, "centre_left") || token_equals(token, "left_center") || token_equals(token, "left_centre")) {
    *anchor = BADGE_ANCHOR_CENTER_LEFT;
    return true;
  } else if (token_equals(token, "center") || token_equals(token, "centre")) {
    *anchor = BADGE_ANCHOR_CENTER;
    return true;
  } else if (token_equals(token, "center_right") || token_equals(token, "centre_right") || token_equals(token, "right_center") || token_equals(token, "right_centre")) {
    *anchor = BADGE_ANCHOR_CENTER_RIGHT;
    return true;
  } else if (token_equals(token, "bottom_left")) {
    *anchor = BADGE_ANCHOR_BOTTOM_LEFT;
    return true;
  } else if (token_equals(token, "bottom_center") || token_equals(token, "bottom_centre")) {
    *anchor = BADGE_ANCHOR_BOTTOM_CENTER;
    return true;
  } else if (token_equals(token, "bottom_right")) {
    *anchor = BADGE_ANCHOR_BOTTOM_RIGHT;
    return true;
  }

  return false;
}

void badge_init(struct badge* badge) {
  memset(badge, 0, sizeof(struct badge));

  badge->drawing = false;
  badge->has_const_width = false;
  badge->advance_centering = false;
  badge->align = SLOT_CENTER;
  badge->x_offset = 0;
  badge->y_offset = 0;
  badge->text_x_offset = 0;
  badge->text_y_offset = 0;
  badge->custom_width = 0;
  badge->width = 0.f;
  badge->advance = 0.f;
  badge->anchor = BADGE_ANCHOR_BOTTOM_RIGHT;

  font_init(&badge->font);
  color_init(&badge->color, 0xffffffff);
  background_init(&badge->background);

  badge->string = NULL;
  badge_set_string(badge, string_copy(""), true);
}

void badge_clear_pointers(struct badge* badge) {
  badge->string = NULL;
  badge->line.line = NULL;
  badge->line.attributed_string = NULL;
  font_clear_pointers(&badge->font);
  background_clear_pointers(&badge->background);
}

void badge_copy(struct badge* badge, struct badge* source) {
  if (badge == source) return;
  badge->drawing = source->drawing;
  badge->has_const_width = source->has_const_width;
  badge->advance_centering = source->advance_centering;
  badge->align = source->align;
  badge->x_offset = source->x_offset;
  badge->y_offset = source->y_offset;
  badge->text_x_offset = source->text_x_offset;
  badge->text_y_offset = source->text_y_offset;
  badge->custom_width = source->custom_width;
  badge->advance = source->advance;
  badge->anchor = source->anchor;

  font_copy(&badge->font, &source->font);
  badge_set_string(badge, string_copy(source->string), true);
  color_set_hex(&badge->color, source->color.hex);
  background_copy(&badge->background, &source->background);
}

void badge_calculate_bounds(struct badge* badge, CGRect parent) {
  if (!badge->drawing) return;

  // Badge background padding is signed and can be configured negative via
  // background.padding_*: keep the sum in int64_t and clamp the box width.
  int64_t padding_left = badge->background.enabled
                         ? (int64_t)badge->background.padding_left : 0;
  int64_t padding_right = badge->background.enabled
                          ? (int64_t)badge->background.padding_right : 0;
  uint32_t content_width = badge_get_box_width(badge);
  int64_t total_width = (int64_t)content_width + padding_left + padding_right;
  uint32_t box_width = total_width <= 0 ? 0
                       : total_width >= (int64_t)UINT32_MAX ? UINT32_MAX
                       : (uint32_t)total_width;
  CGFloat text_width = badge_get_text_width(badge);
  // bounds.size.height is derived output that layout overwrites
  // (background.h); read the configured override through its accessor.
  uint32_t box_height = badge->background.overrides_height
                        ? background_configured_height(&badge->background)
                        : badge->bounds.size.height;
  if (!badge->background.overrides_height
      && badge->background.enabled
      && badge->background.image.enabled) {
    CGSize image_size = image_get_size(&badge->background.image);
    uint32_t image_height = ceil_positive_float_to_uint32(image_size.height);
    if (image_height > box_height)
      box_height = image_height;
  }
  CGRect box = {{0, 0}, {box_width, box_height}};

  switch (badge->anchor) {
    case BADGE_ANCHOR_TOP_LEFT:
      box.origin.x = CGRectGetMinX(parent);
      box.origin.y = CGRectGetMaxY(parent) - box.size.height;
      break;
    case BADGE_ANCHOR_TOP_CENTER:
      box.origin.x = CGRectGetMidX(parent) - box.size.width / 2.f;
      box.origin.y = CGRectGetMaxY(parent) - box.size.height;
      break;
    case BADGE_ANCHOR_TOP_RIGHT:
      box.origin.x = CGRectGetMaxX(parent) - box.size.width;
      box.origin.y = CGRectGetMaxY(parent) - box.size.height;
      break;
    case BADGE_ANCHOR_CENTER_LEFT:
      box.origin.x = CGRectGetMinX(parent);
      box.origin.y = CGRectGetMidY(parent) - box.size.height / 2.f;
      break;
    case BADGE_ANCHOR_CENTER:
      box.origin.x = CGRectGetMidX(parent) - box.size.width / 2.f;
      box.origin.y = CGRectGetMidY(parent) - box.size.height / 2.f;
      break;
    case BADGE_ANCHOR_CENTER_RIGHT:
      box.origin.x = CGRectGetMaxX(parent) - box.size.width;
      box.origin.y = CGRectGetMidY(parent) - box.size.height / 2.f;
      break;
    case BADGE_ANCHOR_BOTTOM_LEFT:
      box.origin.x = CGRectGetMinX(parent);
      box.origin.y = CGRectGetMinY(parent);
      break;
    case BADGE_ANCHOR_BOTTOM_CENTER:
      box.origin.x = CGRectGetMidX(parent) - box.size.width / 2.f;
      box.origin.y = CGRectGetMinY(parent);
      break;
    case BADGE_ANCHOR_BOTTOM_RIGHT:
      box.origin.x = CGRectGetMaxX(parent) - box.size.width;
      box.origin.y = CGRectGetMinY(parent);
      break;
  }

  box.origin.x += badge->x_offset;
  box.origin.y += badge->y_offset;

  CGFloat align_offset = 0.f;
  switch (badge->align) {
    case SLOT_CENTER:
      align_offset = ((CGFloat)content_width - text_width) / 2.f;
      break;
    case SLOT_RIGHT:
      align_offset = (CGFloat)content_width - text_width;
      break;
    default:
      break;
  }
  badge->bounds.origin.x = box.origin.x + padding_left + align_offset;
  badge->bounds.origin.x += badge->text_x_offset;

  badge->bounds.origin.y = CGRectGetMidY(box)
                           - ((badge->line.ascent
                               - badge->line.descent) / 2);
  badge->bounds.origin.y += badge->text_y_offset;

  if (badge->background.enabled)
    background_calculate_bounds(&badge->background,
                                box.origin.x,
                                CGRectGetMidY(box),
                                box.size.width,
                                box.size.height);
}

void badge_draw(struct badge* badge, CGContextRef context) {
  if (!badge->drawing) return;
  if (badge->font.font_changed)
    badge_set_string(badge, badge->string, true);
  if (badge->background.enabled)
    background_draw(&badge->background, context);
  if (!badge->line.line) return;

  CGContextSaveGState(context);
  CGContextSetRGBFillColor(context,
                           badge->color.r,
                           badge->color.g,
                           badge->color.b,
                           badge->color.a);
  CGContextSetTextPosition(context,
                           badge->bounds.origin.x,
                           badge->bounds.origin.y);
  CTLineDraw(badge->line.line, context);
  CGContextRestoreGState(context);
}

void badge_destroy(struct badge* badge) {
  background_destroy(&badge->background);
  font_destroy(&badge->font);

  if (badge->string) free(badge->string);
  if (badge->line.line) CFRelease(badge->line.line);
  if (badge->line.attributed_string) CFRelease(badge->line.attributed_string);
  badge_clear_pointers(badge);
}

void badge_serialize(struct badge* badge, char* indent, FILE* rsp) {
  char align[32] = { 0 };
  switch (badge->align) {
    case SLOT_LEFT:
      snprintf(align, 32, "left");
      break;
    case SLOT_RIGHT:
      snprintf(align, 32, "right");
      break;
    case SLOT_CENTER:
      snprintf(align, 32, "center");
      break;
    default:
      snprintf(align, 32, "invalid");
      break;
  }

  char* escaped_string = escape_string(badge->string);
  char* escaped_family = escape_string(badge->font.family);
  char* escaped_style = escape_string(badge->font.style);
  char* escaped_features = escape_string(badge->font.features);
  fprintf(rsp, "%s\"value\": \"%s\",\n"
               "%s\"drawing\": \"%s\",\n"
               "%s\"color\": \"0x%x\",\n"
               "%s\"x_offset\": %d,\n"
               "%s\"y_offset\": %d,\n"
               "%s\"font\": \"%s:%s:%.2f\",\n"
               "%s\"font_features\": \"%s\",\n"
               "%s\"font_typographical_width\": \"%s\",\n"
               "%s\"width\": %d,\n"
               "%s\"align\": \"%s\",\n"
               "%s\"anchor\": \"%s\",\n"
               "%s\"text\": {\n"
               "%s\t\"x_offset\": %d,\n"
               "%s\t\"y_offset\": %d\n"
               "%s},\n"
               "%s\"background\": {\n",
               indent, escaped_string ? escaped_string : "",
               indent, format_bool(badge->drawing),
               indent, badge->color.hex,
               indent, badge->x_offset,
               indent, badge->y_offset,
               indent, escaped_family ? escaped_family : "(null)",
               escaped_style ? escaped_style : "(null)", badge->font.size,
               indent, escaped_features ? escaped_features : "",
               indent, format_bool(badge->font.typographical_width),
               indent, badge->has_const_width ? (int)badge->custom_width : -1,
               indent, align,
               indent, badge_anchor_to_string(badge->anchor),
               indent,
               indent, badge->text_x_offset,
               indent, badge->text_y_offset,
               indent,
               indent);

  if (escaped_string) free(escaped_string);
  if (escaped_family) free(escaped_family);
  if (escaped_style) free(escaped_style);
  if (escaped_features) free(escaped_features);

  char* deeper_indent = indent_deeper(indent);
  background_serialize(&badge->background, deeper_indent, rsp, true);
  fprintf(rsp, "\n%s}", indent);
  free(deeper_indent);
}

struct badge_subdomain_context {
  struct badge* badge;
  bool result;
};

static bool badge_subdomain_font(FILE* rsp, const char* property, char* message, void* context) {
  struct badge_subdomain_context* subdomain_context = context;
  subdomain_context->result = font_parse_sub_domain(&subdomain_context->badge->font,
                                                    rsp,
                                                    token_from_cstr(property),
                                                    message);
  return true;
}

static bool badge_subdomain_color(FILE* rsp, const char* property, char* message, void* context) {
  struct badge_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->badge->color,
                                                     rsp,
                                                     token_from_cstr(property),
                                                     message);
  return true;
}

static bool badge_subdomain_background(FILE* rsp, const char* property, char* message, void* context) {
  struct badge_subdomain_context* subdomain_context = context;
  subdomain_context->result = background_parse_sub_domain(&subdomain_context->badge->background,
                                                          rsp,
                                                          token_from_cstr(property),
                                                          message);
  return true;
}

static bool badge_subdomain_text_glyph(FILE* rsp, const char* property, char* message, struct badge_subdomain_context* subdomain_context, const char* subdom) {
  bool needs_refresh = false;
  struct token entry = token_from_cstr(property);
  if (token_equals(entry, PROPERTY_XOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(badge_set_text_xoffset,
            subdomain_context->badge,
            subdomain_context->badge->text_x_offset,
            token_to_int(token));
  }
  else if (token_equals(entry, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(badge_set_text_yoffset,
            subdomain_context->badge,
            subdomain_context->badge->text_y_offset,
            token_to_int(token));
  }
  else {
    respond(rsp, "[!] Badge: Invalid %s property '%s'\n",
            subdom,
            entry.text  );
  }
  subdomain_context->result = needs_refresh;
  return true;
}

static bool badge_subdomain_text(FILE* rsp, const char* property, char* message, void* context) {
  return badge_subdomain_text_glyph(rsp, property, message, context, SUB_DOMAIN_TEXT);
}

static bool badge_subdomain_glyph(FILE* rsp, const char* property, char* message, void* context) {
  return badge_subdomain_text_glyph(rsp, property, message, context, SUB_DOMAIN_GLYPH);
}

bool badge_parse_sub_domain(struct badge* badge, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_STRING)) {
    return badge_set_string(badge, token_to_string(get_token(&message)), false);
  } else if (token_equals(property, PROPERTY_VALUE)) {
    return badge_set_value(badge, token_to_string(get_token(&message)));
  } else if (token_equals(property, PROPERTY_DRAWING)) {
    bool prev = badge->drawing;
    badge->drawing = evaluate_boolean_state(get_token(&message), badge->drawing);
    return prev != badge->drawing;
  } else if (token_equals(property, PROPERTY_FONT)) {
    needs_refresh = badge_set_font(badge, string_copy(message), false);
  } else if (token_equals(property, PROPERTY_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(badge_set_color,
                  badge,
                  badge->color.hex,
                  token_to_int(token));
  } else if (token_equals(property, PROPERTY_XOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(badge_set_xoffset,
            badge,
            badge->x_offset,
            token_to_int(token));
  } else if (token_equals(property, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(badge_set_yoffset,
            badge,
            badge->y_offset,
            token_to_int(token));
  } else if (token_equals(property, PROPERTY_WIDTH)) {
    struct token token = get_token(&message);
    if (token_equals(token, ARGUMENT_DYNAMIC)) {
      ANIMATE(badge_set_width,
              badge,
              badge->custom_width,
              badge_get_natural_box_width(badge));

      struct animation* animation = animation_create();
      animation_setup(animation,
                      badge,
                      (bool (*)(void*, int))&badge_set_width,
                      badge->custom_width,
                      -1,
                      0,
                      INTERP_FUNCTION_LINEAR               );
      animator_add(&g_bar_manager.animator, animation);
    }
    else {
      ANIMATE(badge_set_width,
              badge,
              badge_get_box_width(badge),
              token_to_int(token));
    }
  } else if (token_equals(property, PROPERTY_ALIGN)) {
    struct token token = get_token(&message);
    char align;
    if (!align_token_value(token, &align, false)) {
      respond(rsp, "[!] Badge: Invalid align '%.*s'\n", token.length, token.text);
      return false;
    }
    char prev = badge->align;
    badge->align = align;
    return prev != badge->align;
  } else if (token_equals(property, PROPERTY_ANCHOR)) {
    struct token token = get_token(&message);
    enum badge_anchor anchor;
    if (!badge_parse_anchor(token, &anchor)) {
      respond(rsp,
              "[!] Badge: Invalid anchor '%.*s' "
              "(expected top_left|top_center|top_right|center_left|center|center_right|bottom_left|bottom_center|bottom_right)\n",
              token.length,
              token.text);
      return false;
    }
    needs_refresh = badge_set_anchor(badge, anchor);
  } else {
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      struct badge_subdomain_context subdomain_context = { badge, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_FONT,       badge_subdomain_font,       &subdomain_context },
        { SUB_DOMAIN_COLOR,      badge_subdomain_color,      &subdomain_context },
        { SUB_DOMAIN_TEXT,       badge_subdomain_text,       &subdomain_context },
        { SUB_DOMAIN_GLYPH,      badge_subdomain_glyph,      &subdomain_context },
        { SUB_DOMAIN_BACKGROUND, badge_subdomain_background, &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.result;
      }
      respond(rsp,
              "[!] Badge: Invalid subdomain '%.*s'\n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp, "[!] Badge: Invalid property '%.*s'\n",
              (int)property.length, property.text);
    }
  }

  return needs_refresh;
}

