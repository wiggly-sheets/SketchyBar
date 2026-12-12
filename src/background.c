#include <math.h>
#include "background.h"
#include "font.h"
#include "image.h"
#include "misc/helpers.h"
#include "shadow.h"
#include "animation.h"
#include "bar_manager.h"

void background_init(struct background* background) {
  background->enabled = false;
  background->clip = 0.f;
  background->clips = NULL;
  background->num_clips = 0;
  background->overrides_height = false;
  background->configured_height = 0;

  background->bounds.size.height = 0;
  background->bounds.size.width = 0;
  background->border_width = 0;
  background->padding_left = 0;
  background->padding_right = 0;
  background->corner_radius = 0;
  background->x_offset = 0;
  background->y_offset = 0;

  background->gradient_enabled = false;
  background->gradient_angle = 0.f;

  color_init(&background->color, 0x00000000);
  color_init(&background->border_color, 0x00000000);
  color_init(&background->gradient_color_1, 0x00000000);
  color_init(&background->gradient_color_2, 0x00000000);
  shadow_init(&background->shadow);
  image_init(&background->image);
}

bool background_set_height(struct background* background, uint32_t height) {
  if (background->configured_height == height) return false;
  background->configured_height = height;
  background->overrides_height = height != 0;
  // Mirror into bounds for legacy readers that still consume
  // bounds.size.height as the configured override (e.g. bar_item height
  // computation); configured_height above is the source of truth and
  // background_calculate_bounds may overwrite bounds at any layout.
  background->bounds.size.height = height;
  return true;
}

uint32_t background_configured_height(struct background* background) {
  return background->configured_height;
}

static void background_reset_clip(struct background* background) {
  for (uint32_t i = 0; i < background->num_clips; i++)
    free(background->clips[i]);

  if (background->clips) free(background->clips);
  background->clips = NULL;
  background->num_clips = 0;
}

bool background_set_enabled(struct background* background, bool enabled) {
  if (background->enabled == enabled) return false;

  if (background_clips_bar(background)) {
    background_reset_clip(background);
    g_bar_manager.bar_needs_update = true;
  }

  background->enabled = enabled;

  return true;
}

bool background_set_color(struct background* background, uint32_t color) {
  bool changed = background_set_enabled(background, true);
  return color_set_hex(&background->color, color) || changed;
}

static bool background_set_clip(struct background* background, float clip) {
  if (!float_is_finite(clip)) return false;
  if (background->clip == clip) return false;
  background->clip = clip;
  g_bar_manager.bar_needs_update = true;
  g_bar_manager.might_need_clipping = true;
  if (clip > 0.f) background_set_enabled(background, true);
  return true;
}

static bool background_set_border_color(struct background* background, uint32_t color) {
  return color_set_hex(&background->border_color, color);
}

bool background_set_gradient_enabled(struct background* background, bool enabled) {
  bool changed = background->gradient_enabled != enabled;
  background->gradient_enabled = enabled;
  if (enabled) changed |= background_set_enabled(background, true);
  return changed;
}

bool background_set_gradient_angle(struct background* background, float angle) {
  // token_to_float accepts inf/nan; storing one would poison the cos/sin
  // in draw_gradient and print invalid JSON in serialize. Bit-pattern
  // test, not isfinite: -ffast-math may fold isfinite to true (see the
  // hazard note in font.h, where float_is_finite lives).
  if (!float_is_finite(angle)) return false;
  angle = fmodf(angle, 360.f);
  if (angle < 0.f) angle += 360.f;
  if (background->gradient_angle == angle) return false;
  background->gradient_angle = angle;
  return true;
}

bool background_set_gradient_color_1(struct background* background, uint32_t color) {
  bool changed = color_set_hex(&background->gradient_color_1, color);
  changed |= background_set_gradient_enabled(background, true);
  return changed;
}

bool background_set_gradient_color_2(struct background* background, uint32_t color) {
  bool changed = color_set_hex(&background->gradient_color_2, color);
  changed |= background_set_gradient_enabled(background, true);
  return changed;
}

static bool background_set_border_width(struct background* background, uint32_t border_width) {
  if (background->border_width == border_width) return false;
  background->border_width = border_width;
  return true;
}

static bool background_set_corner_radius(struct background* background, uint32_t corner_radius) {
  if (background->corner_radius == corner_radius) return false;
  background->corner_radius = corner_radius;
  return true;
}

static bool background_set_xoffset(struct background* background, int offset) {
  if (background->x_offset == offset) return false;
  background->x_offset = offset;
  return true;
}

static bool background_set_yoffset(struct background* background, int offset) {
  if (background->y_offset == offset) return false;
  background->y_offset = offset;
  return true;
}

bool background_set_padding_left(struct background* background, uint32_t pad) {
  if (background->padding_left == pad) return false;
  background->padding_left = pad;
  return true;
}

bool background_set_padding_right(struct background* background, uint32_t pad) {
  if (background->padding_right == pad) return false;
  background->padding_right = pad;
  return true;
}

bool background_clip_needs_update(struct background* background, struct bar* bar) {
  if (background->clip == 0.f || !background->enabled) return false;
  // adid < 1 is rejected once here (background_get_clip returns NULL).
  struct background_clip* clip = background_get_clip(background, bar->adid);
  if (!clip) return false;
  if (!CGRectEqualToRect(background->bounds, clip->bounds)) return true;
  if (background->corner_radius != clip->corner_radius) return true;
  if (background->x_offset != clip->x_offset) return true;
  if (background->y_offset != clip->y_offset) return true;
  return false;
}

static void background_update_clip(struct background* background, struct background_clip* clip) {
  clip->bounds = background->bounds;
  clip->corner_radius = background->corner_radius;
  clip->x_offset = background->x_offset;
  clip->y_offset = background->y_offset;
}

struct background_clip* background_get_clip(struct background* background, uint32_t adid) {
  if (adid < 1) return NULL;
  if (background->num_clips < adid) {
    background->clips = (struct background_clip**) realloc(background->clips,
                                                sizeof(struct background_clip*)*adid);
    memset(background->clips + background->num_clips,
           0,
           sizeof(struct background_clip*) * (adid - background->num_clips));

    background->num_clips = adid;
  }

  if (!background->clips[adid - 1]) {
    struct background_clip* clip = malloc(sizeof(struct background_clip));
    background->clips[adid - 1] = clip;
    background_update_clip(background, clip);
    clip->bounds.origin = g_nirvana;
  }

  return background->clips[adid - 1];
}

bool background_clips_bar(struct background* background) {
  return background->enabled && (background->clip > 0.f);
}

bool background_has_clip_for_bar(struct background* background, struct bar* bar) {
  if (bar->adid < 1 || background->num_clips < bar->adid) return false;
  return background->clips[bar->adid - 1] != NULL;
}

void background_clear_clip_for_bar(struct background* background, struct bar* bar) {
  if (!background_has_clip_for_bar(background, bar)) return;
  free(background->clips[bar->adid - 1]);
  background->clips[bar->adid - 1] = NULL;
}

// offset_x/offset_y are the 2D offset of the item window from the bar window;
// the caller zeroes whichever component does not apply to its axis. Clipping
// is applied at (x_offset + offset_x, y_offset + offset_y) unconditionally.
void background_clip_bar(struct background* background, CGFloat offset_x, CGFloat offset_y, struct bar* bar) {
  if (!background_clips_bar(background)) return;

  struct background_clip* clip = background_get_clip(background, bar->adid);
  if (!clip) return;
  background_update_clip(background, clip);

  CGRect background_bounds = background->bounds;
  background_bounds.origin.x += background->x_offset + offset_x;
  background_bounds.origin.y += background->y_offset + offset_y;

  clip_rect(bar->window.surface->context,
            background_bounds,
            background->clip,
            background->corner_radius);
}

void background_calculate_bounds(struct background* background, CGFloat x, CGFloat y, uint32_t width, uint32_t height) {
  background->bounds.origin.x = x;
  background->bounds.origin.y = y - (CGFloat)height / 2.f;
  background->bounds.size.width = width;
  background->bounds.size.height = height;

  if (background->image.enabled)
    image_calculate_bounds(&background->image,
                           x + background->x_offset,
                           y + background->y_offset);
}

static void draw_rect(CGContextRef context, CGRect region, struct color* fill_color, uint32_t corner_radius, uint32_t line_width, struct color* stroke_color) {
  bool draw_stroke = stroke_color && stroke_color->a > 0.f && line_width > 0;
  if (draw_stroke) {
    CGContextSetLineWidth(context, line_width);
    CGContextSetRGBStrokeColor(context,
                               stroke_color->r,
                               stroke_color->g,
                               stroke_color->b,
                               stroke_color->a);
  } else {
    CGContextSetLineWidth(context, 0.f);
    CGContextSetRGBStrokeColor(context, 0.f, 0.f, 0.f, 0.f);
  }
  CGContextSetRGBFillColor(context, fill_color->r, fill_color->g, fill_color->b, fill_color->a);

  CGMutablePathRef path = CGPathCreateMutable();
  float inset = draw_stroke ? (float)(line_width) / 2.f : 0.f;
  CGRect inset_region = CGRectInset(region, inset, inset);
  CGFloat corner = clamp_corner_radius(corner_radius, inset_region.size);
  CGPathAddRoundedRect(path, NULL, inset_region, corner, corner);
  CGContextAddPath(context, path);
  CGContextDrawPath(context, draw_stroke ? kCGPathFillStroke : kCGPathFill);
  CFRelease(path);
}

static void draw_gradient(CGContextRef context, struct background* background, CGRect region) {
  CGFloat angle = (CGFloat)background->gradient_angle * ((CGFloat)M_PI / 180.f);
  CGPoint centre = {CGRectGetMidX(region), CGRectGetMidY(region)};
  CGPoint direction = {cos(angle), sin(angle)};

  // Half the region's extent along the gradient axis: the ramp then spans from
  // corner to corner at the requested angle instead of a width/height blend,
  // which skewed the rendered angle on non-square regions.
  CGFloat half = (fabs(direction.x) * region.size.width
                  + fabs(direction.y) * region.size.height) / 2.f;
  CGPoint start = {centre.x - direction.x * half, centre.y - direction.y * half};
  CGPoint end = {centre.x + direction.x * half, centre.y + direction.y * half};

  CGFloat components[8] = {background->gradient_color_1.r,
                           background->gradient_color_1.g,
                           background->gradient_color_1.b,
                           background->gradient_color_1.a,
                           background->gradient_color_2.r,
                           background->gradient_color_2.g,
                           background->gradient_color_2.b,
                           background->gradient_color_2.a};

  CGColorSpaceRef color_space = CGColorSpaceCreateDeviceRGB();
  CGGradientRef gradient = CGGradientCreateWithColorComponents(color_space,
                                                               components,
                                                               NULL,
                                                               2);

  CGFloat corner = clamp_corner_radius(background->corner_radius, region.size);

  CGMutablePathRef path = CGPathCreateMutable();
  CGPathAddRoundedRect(path, NULL, region, corner, corner);

  CGContextSaveGState(context);
  CGContextAddPath(context, path);
  CGContextClip(context);
  CGContextDrawLinearGradient(context,
                              gradient,
                              start,
                              end,
                              kCGGradientDrawsBeforeStartLocation
                              | kCGGradientDrawsAfterEndLocation);
  CGContextRestoreGState(context);

  CFRelease(path);
  CGGradientRelease(gradient);
  CGColorSpaceRelease(color_space);
}

void background_draw(struct background* background, CGContextRef context) {
  if (!background->enabled) return;

  if ((background->border_color.a == 0 || background->border_width == 0)
      && (background->color.a == 0)
      && !background->gradient_enabled
      && !background->shadow.enabled
      && !background->image.enabled                                      ) {
    // The background is enabled but has no content.
    return;
  }

  CGRect background_bounds = background->bounds;
  background_bounds.origin.x += background->x_offset;
  background_bounds.origin.y += background->y_offset;
  if (background->shadow.enabled) {
    CGRect bounds = shadow_get_bounds(&background->shadow, background_bounds);
    draw_rect(context,
              bounds,
              &background->shadow.color,
              background->corner_radius,
              background->border_width,
              &background->shadow.color);
  }

  if (background->gradient_enabled) {
    draw_gradient(context, background, background_bounds);

    // The gradient is the fill, so only the border is drawn on top.
    struct color fill = background->color;
    fill.a = 0.f;
    draw_rect(context,
              background_bounds,
              &fill,
              background->corner_radius,
              background->border_width,
              &background->border_color);
  } else {
    draw_rect(context,
              background_bounds,
              &background->color,
              background->corner_radius,
              background->border_width,
              &background->border_color);
  }

  if (background->image.enabled)
    image_draw(&background->image, context);

}

void background_clear_pointers(struct background* background) {
  background->clips = NULL;
  background->num_clips = 0;
  image_clear_pointers(&background->image);
}

// Precondition: dest must already be destroyed/cleared (see
// bar_item_inherit_from_item); background_copy does not free dest
// contents, matching text_copy/badge_copy. Copies every scalar field by
// struct assignment, drops the shared clips/image pointers, then owns a
// fresh copy of the source image reference.
void background_copy(struct background* background, struct background* source) {
  *background = *source;
  background_clear_pointers(background);
  // image_copy owns a fresh image_ref; image_copy_state then carries the
  // state a bare CGImageRef cannot (path, symbol_name) and recomputes
  // data_ref from that new image_ref. After clear_pointers the dest
  // pointers are NULL, so its frees are no-ops, and source is only read.
  image_copy(&background->image, source->image.image_ref);
  image_copy_state(&background->image, &source->image);
}

void background_destroy(struct background* background) {
  for (uint32_t i = 0; i < background->num_clips; i++)
    free(background->clips[i]);

  if (background->clips) free(background->clips);

  image_destroy(&background->image);
  background_clear_pointers(background);
}

void background_serialize(struct background* background, char* indent, FILE* rsp, bool detailed) {
  // Height reports configured_height, not derived bounds.height (group
  // brackets store group_length there). The bounds fallback covers the
  // bar-manager background, whose height is written directly to bounds
  // at init (bar_manager.c) without going through background_set_height.
  fprintf(rsp, "%s\"drawing\": \"%s\",\n"
               "%s\"color\": \"0x%x\",\n"
               "%s\"border_color\": \"0x%x\",\n"
               "%s\"border_width\": %u,\n"
               "%s\"height\": %u,\n"
               "%s\"corner_radius\": %u,\n"
               "%s\"padding_left\": %d,\n"
               "%s\"padding_right\": %d,\n"
               "%s\"x_offset\": %d,\n"
               "%s\"y_offset\": %d,\n"
               "%s\"clip\": %f,\n"
               "%s\"gradient\": \"%s\",\n"
               "%s\"gradient_angle\": %f,\n"
               "%s\"gradient_color_1\": \"0x%x\",\n"
               "%s\"gradient_color_2\": \"0x%x\",\n",
               indent, format_bool(background->enabled),
               indent, background->color.hex,
               indent, background->border_color.hex,
               indent, background->border_width,
               indent, background->overrides_height ? (unsigned)(background->configured_height ? background->configured_height : background->bounds.size.height) : 0u,
               indent, background->corner_radius,
               indent, background->padding_left,
               indent, background->padding_right,
               indent, background->x_offset,
               indent, background->y_offset,
               indent, background->clip,
               indent, format_bool(background->gradient_enabled),
               indent, background->gradient_angle,
               indent, background->gradient_color_1.hex,
               indent, background->gradient_color_2.hex                                       );

  char* deeper_indent = indent_deeper(indent);

  fprintf(rsp, "%s\"image\": {\n", indent);
  image_serialize(&background->image, deeper_indent, rsp);
  fprintf(rsp, "\n%s}", indent);

  if (!detailed) {
    free(deeper_indent);
    return;
  }

  fprintf(rsp, ",\n%s\"shadow\": {\n", indent);
  shadow_serialize(&background->shadow, deeper_indent, rsp);
  fprintf(rsp, "\n%s}", indent);
  free(deeper_indent);
}

struct background_gradient_context {
  struct background* background;
  bool needs_refresh;
};

static bool background_gradient_parse_color_1(FILE* rsp, const char* property, char* message, void* context) {
  (void)rsp;
  (void)property;
  struct background_gradient_context* gradient_context = context;
  char* message_cursor = message;
  struct token token = get_token(&message_cursor);
  gradient_context->needs_refresh |= background_set_gradient_color_1(gradient_context->background,
                                                                     token_to_int(token));
  return true;
}

static bool background_gradient_parse_color_2(FILE* rsp, const char* property, char* message, void* context) {
  (void)rsp;
  (void)property;
  struct background_gradient_context* gradient_context = context;
  char* message_cursor = message;
  struct token token = get_token(&message_cursor);
  gradient_context->needs_refresh |= background_set_gradient_color_2(gradient_context->background,
                                                                     token_to_int(token));
  return true;
}

static bool background_gradient_parse_angle(FILE* rsp, const char* property, char* message, void* context) {
  (void)rsp;
  (void)property;
  struct background_gradient_context* gradient_context = context;
  char* message_cursor = message;
  struct token token = get_token(&message_cursor);
  gradient_context->needs_refresh |= background_set_gradient_angle(gradient_context->background,
                                                                   token_to_float(token));
  return true;
}

struct background_subdomain_context {
  struct background* background;
  bool result;
};

static struct token background_subdomain_token(const char* property) {
  return (struct token){ (char*)property, strlen(property) };
}

static bool background_subdomain_shadow(FILE* rsp, const char* property, char* message, void* context) {
  struct background_subdomain_context* subdomain_context = context;
  subdomain_context->result = shadow_parse_sub_domain(&subdomain_context->background->shadow,
                                                      rsp,
                                                      background_subdomain_token(property),
                                                      message);
  return true;
}

static bool background_subdomain_image(FILE* rsp, const char* property, char* message, void* context) {
  struct background_subdomain_context* subdomain_context = context;
  subdomain_context->result = image_parse_sub_domain(&subdomain_context->background->image,
                                                     rsp,
                                                     background_subdomain_token(property),
                                                     message);
  return true;
}

static bool background_subdomain_color(FILE* rsp, const char* property, char* message, void* context) {
  struct background_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->background->color,
                                                     rsp,
                                                     background_subdomain_token(property),
                                                     message);
  return true;
}

static bool background_subdomain_border_color(FILE* rsp, const char* property, char* message, void* context) {
  struct background_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->background->border_color,
                                                     rsp,
                                                     background_subdomain_token(property),
                                                     message);
  return true;
}

static bool background_subdomain_gradient(FILE* rsp, const char* property, char* message, void* context) {
  struct background_subdomain_context* subdomain_context = context;
  struct background_gradient_context gradient_context = { subdomain_context->background, false };
  const struct subdomain_entry gradient_table[] = {
    { PROPERTY_GRADIENT_COLOR_1, background_gradient_parse_color_1, &gradient_context },
    { PROPERTY_GRADIENT_COLOR_2, background_gradient_parse_color_2, &gradient_context },
    { PROPERTY_ANGLE,            background_gradient_parse_angle,   &gradient_context },
  };
  if (!dispatch_subdomain(rsp, property, message, gradient_table, array_count(gradient_table))) {
    // HEAD parity: name only, up to the first '.' (see gradient branch).
    const char* dot = memchr(property, '.', strlen(property));
    size_t name_length = dot ? (size_t)(dot - property) : strlen(property);
    respond(rsp,
            "[!] Background: Invalid gradient property '%.*s'\n",
            (int)name_length,
            property);
    subdomain_context->result = false;
  } else {
    subdomain_context->result = gradient_context.needs_refresh;
  }
  return true;
}

bool background_parse_sub_domain(struct background* background, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_DRAWING))
    return background_set_enabled(background,
                                  evaluate_boolean_state(get_token(&message),
                                                         background->enabled));
  else if (token_equals(property, PROPERTY_CLIP)) {
    struct token token = get_token(&message);
    ANIMATE_FLOAT(background_set_clip,
                  background,
                  background->clip,
                  token_to_float(token));
  } else if (token_equals(property, PROPERTY_HEIGHT)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_height,
            background,
            background->configured_height,
            token_to_int(token)            );
  }
  else if (token_equals(property, PROPERTY_CORNER_RADIUS)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_corner_radius,
            background,
            background->corner_radius,
            token_to_int(token)          );
  }
  else if (token_equals(property, PROPERTY_BORDER_WIDTH)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_border_width,
            background,
            background->border_width,
            token_to_int(token)         );
  }
  else if (token_equals(property, PROPERTY_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(background_set_color,
                  background,
                  background->color.hex,
                  token_to_int(token)   );
  }
  else if (token_equals(property, PROPERTY_BORDER_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(background_set_border_color,
                  background,
                  background->border_color.hex,
                  token_to_int(token)          );
  }
  else if (token_equals(property, PROPERTY_PADDING_LEFT)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_padding_left,
            background,
            background->padding_left,
            token_to_int(token)         );
  }
  else if (token_equals(property, PROPERTY_PADDING_RIGHT)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_padding_right,
            background,
            background->padding_right,
            token_to_int(token)         );
  }
  else if (token_equals(property, PROPERTY_XOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_xoffset,
            background,
            background->x_offset,
            token_to_int(token)    );
  }
  else if (token_equals(property, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(background_set_yoffset,
            background,
            background->y_offset,
            token_to_int(token)    );
  }
  else if (token_equals(property, SUB_DOMAIN_IMAGE)) {
    return image_load(&background->image,
                      token_to_string(get_token(&message)),
                      rsp                                  );
  }
  else if (token_equals(property, SUB_DOMAIN_GRADIENT)) {
    struct token token = get_token(&message);
    return background_set_gradient_enabled(background,
                                           evaluate_boolean_state(token,
                                                                  background->gradient_enabled));
  }
  else {
    // Dotted properties dispatch on the first segment without mutating the
    // token: dispatch_subdomain splits at the first '.' and passes the
    // remainder as the entry. A trailing dot (empty remainder) is not a
    // dotted property and falls to the invalid-property error, exactly as
    // the old get_key_value_pair key/value check treated it.
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      struct background_subdomain_context subdomain_context = { background, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_SHADOW,       background_subdomain_shadow,       &subdomain_context },
        { SUB_DOMAIN_IMAGE,        background_subdomain_image,        &subdomain_context },
        { SUB_DOMAIN_COLOR,        background_subdomain_color,        &subdomain_context },
        { SUB_DOMAIN_BORDER_COLOR, background_subdomain_border_color, &subdomain_context },
        { SUB_DOMAIN_GRADIENT,     background_subdomain_gradient,     &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.result;
      }
      respond(rsp,
              "[!] Background: Invalid subdomain '%.*s'\n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp, "[!] Background: Invalid property '%s'\n", property.text);
    }
  }
  return needs_refresh;
}
