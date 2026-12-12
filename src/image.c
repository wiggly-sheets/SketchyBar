#include "image.h"
#include "font.h"
#include "misc/helpers.h"

#include <math.h>
#include "shadow.h"
#include "workspace.h"
#include "media.h"
#include "animation.h"

static bool image_reload_symbol(struct image* image);

void image_init(struct image* image) {
  image->enabled = false;
  image->image_ref = NULL;
  image->data_ref = NULL;
  image->bounds = CGRectNull;
  image->size = CGSizeZero;
  image->scale = 1.0;
  image->rotation = 0;
  image->path = NULL;
  image->corner_radius = 0;
  image->border_width = 0;
  image->y_offset = 0;
  image->padding_left = 0;
  image->padding_right = 0;
  image->link = NULL;

  image->symbol_name = NULL;
  image->symbol_percentage = 1.0;
  image->symbol_mode = IMAGE_SYMBOL_MODE_AUTOMATIC;
  image->symbol_color = 0;
  image->has_symbol_color = false;

  shadow_init(&image->shadow);
  color_init(&image->border_color, 0xcccccccc);
}

bool image_set_enabled(struct image* image, bool enabled) {
  if (image->enabled == enabled) return false;
  image->enabled = enabled;
  return true;
}

bool image_set_link(struct image* image, struct image* link) {
  if (image->link == link) return false;
  image->link = link;
  if (link) image->enabled = true;
  return true;
}

// Single source for the symbol render arguments, shared by loading a new
// symbol and re-rendering the current one.
static CGImageRef image_create_symbol_image(struct image* image, const char* symbol_name) {
  return symbol_create_image(symbol_name,
                             image->symbol_percentage,
                             image->symbol_mode,
                             32.0,
                             image->symbol_color,
                             image->has_symbol_color);
}

// A source loader only resolves image data; image_load owns the shared tail
// that commits it. image_ref and symbol_name are owned by the result until the
// tail hands them to the image.
struct image_load_data {
  CGImageRef image_ref;
  char* symbol_name;
  float scale;
  bool media;
};

static bool image_load_app(FILE* rsp, const char* app_value, struct image_load_data* data) {
  CGImageRef app_icon = workspace_icon_for_app((char*)app_value);
  if (!app_icon) {
    respond(rsp, "[!] Image: Invalid application name: '%s'\n", app_value);
    return false;
  }
  float scale = workspace_get_scale();
  data->image_ref = app_icon;
  data->scale = scale * scale;
  return true;
}

static bool image_load_space(FILE* rsp, const char* app_value, struct image_load_data* data) {
  uint32_t sid = atoi(app_value);
  CGImageRef space_img = space_capture(sid);
  if (!space_img) {
    respond(rsp, "[!] Image: Invalid Space ID: '%s'\n", app_value);
    return false;
  }
  data->image_ref = space_img;
  return true;
}

static bool image_load_symbol(struct image* image, char* symbol_name, FILE* rsp, struct image_load_data* data) {
  // image_create_symbol_image honours symbol_color/mode and keeps the
  // user-set percentage instead of resetting it.
  CGImageRef symbol_img = image_create_symbol_image(image, symbol_name);
  if (!symbol_img) {
    respond(rsp, "[!] Image: Invalid SF Symbol name: '%s'\n", symbol_name);
    return false;
  }
  data->image_ref = symbol_img;
  data->symbol_name = string_copy(symbol_name);
  return true;
}

static bool image_load_file(FILE* rsp, char* res_path, struct image_load_data* data) {
  CGDataProviderRef data_provider = CGDataProviderCreateWithFilename(res_path);
  if (!data_provider) {
    respond(rsp, "[!] Image: Invalid Image Format: '%s'\n", res_path);
    return false;
  }
  CGImageRef new_image_ref;
  if (strlen(res_path) > 3 && string_equals(&res_path[strlen(res_path) - 4], ".png"))
    new_image_ref = CGImageCreateWithPNGDataProvider(data_provider,
                                                    NULL,
                                                    false,
                                                    kCGRenderingIntentDefault);
  else
    new_image_ref = CGImageCreateWithJPEGDataProvider(data_provider,
                                                     NULL,
                                                     false,
                                                     kCGRenderingIntentDefault);
  CFRelease(data_provider);
  if (!new_image_ref) {
    printf("Could not open image file at: %s\n", res_path);
    fprintf(rsp, "Could not open image file at: %s\n", res_path);
    return false;
  }
  data->image_ref = new_image_ref;
  return true;
}

bool image_load(struct image* image, char* path, FILE* rsp) {
  if (!path) return false;
  char* app = string_copy(path);
  // Frees a path that starts with ~, so only the app copy is read below;
  // image->path is assigned only on success.
  char* res_path = resolve_path(path);
  struct image_load_data data = { NULL, NULL, 1.f, false };
  bool ok = false;
  bool cleared = false;

  // Parse read-only: get_key_value_pair would mutate app at the dot,
  // corrupting path comparisons, stored path, and serialize/reload later.
  const char* app_dot = strchr(app, '.');
  size_t app_key_length = app_dot ? (size_t)(app_dot - app) : strlen(app);
  const char* app_value = (app_dot && app_dot[1]) ? app_dot + 1 : NULL;
  if (app_value && app_key_length == 3 && strncmp(app, "app", 3) == 0)
    ok = image_load_app(rsp, app_value, &data);
  else if (app_value && app_key_length == 5 && strncmp(app, "space", 5) == 0)
    ok = image_load_space(rsp, app_value, &data);
  else if (strcmp(app, "media.artwork") == 0) {
    data.media = true;
    ok = true;
  }
  else if (strncmp(app, "sf.", 3) == 0)
    ok = image_load_symbol(image, app + 3, rsp, &data);
  else if (file_exists(res_path))
    ok = image_load_file(rsp, res_path, &data);
  else if (strlen(res_path) == 0) {
    cleared = image->image_ref || image->link;
    image_destroy(image);
  }
  else
    respond(rsp, "[!] Image: File '%s' not found\n", res_path);

  if (ok) {
    // Shared success tail: path lands only after the source resolved, and
    // every non-symbol source drops a stale symbol so a later percentage
    // change cannot resurrect it. Failed loads keep it.
    if (image->path) free(image->path);
    image->path = string_copy(app);

    if (data.symbol_name) {
      if (image->symbol_name) free(image->symbol_name);
      image->symbol_name = data.symbol_name;
    } else if (image->symbol_name) {
      free(image->symbol_name);
      image->symbol_name = NULL;
    }

    if (data.image_ref)
      image_set_image(image,
                      data.image_ref,
                      (CGRect){{0,0},
                               {CGImageGetWidth(data.image_ref) / data.scale,
                                CGImageGetHeight(data.image_ref) / data.scale }},
                      true);

    if (data.media) {
      begin_receiving_media_events();
      ok = image_set_link(image, &g_bar_manager.current_artwork);
    }
  } else if (cleared) {
    // Empty load destroyed an existing image/link: the caller must refresh,
    // but the success tail above must not resurrect a path.
    ok = true;
  }

  free(res_path);
  free(app);
  return ok;
}

static bool image_data_equals(struct image* image, CFDataRef new_data_ref) {
  bool equals = false;
  if (image->image_ref && image->data_ref) {
    uint32_t old_len = CFDataGetLength(image->data_ref);
    uint32_t new_len = CFDataGetLength(new_data_ref);
    if (old_len == new_len)
      equals = memcmp(CFDataGetBytePtr(image->data_ref),
                      CFDataGetBytePtr(new_data_ref),
                      old_len                           )
               == 0;
  }

  return equals;
}

// Precondition: dest must already be destroyed/cleared; image_copy does not free dest contents, matching text_copy/badge_copy.
void image_copy(struct image* image, CGImageRef source) {
  if (source) image->image_ref = CGImageCreateCopy(source);
}

void image_copy_state(struct image* image, struct image* source) {
  if (image == source) return;
  if (image->path) free(image->path);
  image->path = source->path ? string_copy(source->path) : NULL;
  if (image->symbol_name) free(image->symbol_name);
  image->symbol_name = source->symbol_name ? string_copy(source->symbol_name) : NULL;
  // Borrowed, never released: media artwork points at g_bar_manager.current_artwork,
  // which outlives every item that draws it.
  image->link = source->link;
  if (image->data_ref) CFRelease(image->data_ref);
  image->data_ref = image->image_ref
                    ? CGDataProviderCopyData(CGImageGetDataProvider(image->image_ref))
                    : NULL;
}

bool image_set_image(struct image* image, CGImageRef new_image_ref, CGRect bounds, bool forced) {
  if (!new_image_ref) {
    if (image->image_ref) CGImageRelease(image->image_ref);
    if (image->data_ref) CFRelease(image->data_ref);
    image->image_ref = NULL;
    image->data_ref = NULL;
    image->enabled = false;
    image->size = CGSizeZero;
    image->bounds = CGRectZero;
    return false;
  }
  if (image->link) image_set_link(image, NULL);
  CFDataRef new_data_ref = CGDataProviderCopyData(CGImageGetDataProvider(new_image_ref));

  if (!forced && image_data_equals(image, new_data_ref)
      && CGSizeEqualToSize(image->size, bounds.size)   ) {
    CFRelease(new_data_ref);
    CGImageRelease(new_image_ref);
    return false;
  }

  if (image->image_ref) CGImageRelease(image->image_ref);
  if (image->data_ref) CFRelease(image->data_ref);

  image->size = bounds.size;
  image->bounds = (CGRect){{0, 0},
                           {bounds.size.width * image->scale,
                            bounds.size.height * image->scale}};

  image->image_ref = new_image_ref;
  image->data_ref = new_data_ref;
  image->enabled = true;
  return true;
}

bool image_set_scale(struct image* image, float scale) {
  if (!float_is_finite(scale) || !(scale > 0.f)) return false;
  if (scale == image->scale) return false;
  image->scale = scale;
  image->bounds = (CGRect){{image->bounds.origin.x, image->bounds.origin.y},
                           {image->size.width * image->scale,
                            image->size.height * image->scale}};
  return true;
}

bool image_set_corner_radius(struct image* image, uint32_t corner_radius) {
  if (image->corner_radius == corner_radius) return false;

  image->corner_radius = corner_radius;
  return true;
}

bool image_set_border_width(struct image* image, float border_width) {
  if (!float_is_finite(border_width) || border_width < 0.f) return false;
  if (image->border_width == border_width) return false;

  image->border_width = border_width;
  return true;
}

bool image_set_border_color(struct image* image, uint32_t color) {
  return color_set_hex(&image->border_color, color);
}

bool image_set_padding_left(struct image* image, int padding_left) {
  if (image->padding_left == padding_left) return false;

  image->padding_left = padding_left;
  return true;
}

bool image_set_padding_right(struct image* image, int padding_right) {
  if (image->padding_right == padding_right) return false;

  image->padding_right = padding_right;
  return true;
}

bool image_set_yoffset(struct image* image, int yoffset) {
  if (image->y_offset == yoffset) return false;

  image->y_offset = yoffset;
  return true;
}

bool image_set_rotation(struct image* image, float rotation) {
  if (!float_is_finite(rotation)) return false;
  if (rotation == image->rotation) return false;
  image->rotation = rotation;
  return true;
}

static float image_clamp_percentage(float percentage) {
  if (!float_is_finite(percentage)) return 0.f;
  if (percentage > 1.f) percentage /= 100.f;
  if (percentage < 0.f) return 0.f;
  if (percentage > 1.f) return 1.f;
  return percentage;
}

static bool image_reload_symbol(struct image* image) {
  if (!image->symbol_name) return false;

  CGImageRef sym_img = image_create_symbol_image(image, image->symbol_name);
  if (!sym_img) return false;

  // Same sizing as the load path (scale 1 for symbols): pixel dimensions.
  // image_set_image owns the old ref releases and bounds bookkeeping.
  image_set_image(image,
                  sym_img,
                  (CGRect){{0,0},
                           {CGImageGetWidth(sym_img),
                            CGImageGetHeight(sym_img)}},
                  true);
  return true;
}

CGSize image_get_size(struct image* image) {
  int64_t y_offset_magnitude = image->y_offset < 0
                               ? -(int64_t)image->y_offset
                               : (int64_t)image->y_offset;
  return (CGSize){ .width = image->bounds.size.width
                            + image->padding_left
                            + image->padding_right
                            + (image->shadow.enabled
                               ? image->shadow.offset.x : 0),
                   .height = image->bounds.size.height
                             + 2 * (CGFloat)y_offset_magnitude };
}

void image_calculate_bounds(struct image* image, CGFloat x, CGFloat y) {
  if (image->link && image->link->image_ref) {
    float internal_scale = 32.f / CGImageGetHeight(image->link->image_ref);
    CGRect bounds = (CGRect){{0,0},
                  { CGImageGetWidth(image->link->image_ref) * internal_scale,
                    32.f                                                    }};

    image->size = bounds.size;
    image->bounds = (CGRect){{0, 0},
                             {bounds.size.width * image->scale,
                              bounds.size.height * image->scale}};
  }

  image->bounds.origin.x = x + image->padding_left;
  image->bounds.origin.y = y - image->bounds.size.height / 2 + image->y_offset;
}

void image_draw(struct image* image, CGContextRef context) {
  if ((!image->link && !image->image_ref)
      || (image->link && !image->link->image_ref)) return;

  CGFloat corner_radius = clamp_corner_radius(image->corner_radius,
                                              image->bounds.size);

  if (image->shadow.enabled) {
    CGContextSaveGState(context);
    CGRect sbounds = shadow_get_bounds(&image->shadow, image->bounds);
    CGContextSetRGBFillColor(context, image->shadow.color.r, image->shadow.color.g, image->shadow.color.b, image->shadow.color.a);
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddRoundedRect(path,
                         NULL,
                         sbounds,
                         corner_radius,
                         corner_radius);

    CGContextAddPath(context, path);
    CGContextDrawPath(context, kCGPathFill);
    CFRelease(path);
CGContextRestoreGState(context);
  }

  CGContextSaveGState(context);
  if (image->rotation != 0.0f) {
    CGFloat cx = image->bounds.origin.x + image->bounds.size.width / 2.0;
    CGFloat cy = image->bounds.origin.y + image->bounds.size.height / 2.0;
    CGContextTranslateCTM(context, cx, cy);
    // Stored and serialized in degrees; Core Graphics takes radians.
    CGContextRotateCTM(context, image->rotation * M_PI / 180.);
    CGContextTranslateCTM(context, -cx, -cy);
  }
  {
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddRoundedRect(path,
                         NULL,
                         image->bounds,
                         corner_radius,
                         corner_radius);

    CGContextAddPath(context, path);
    CGContextClip(context);
    CFRelease(path);
  }

  // App icons, space previews and media artwork arrive at native size and get
  // scaled down, so they need smoothing; the context default is
  // kCGInterpolationNone to keep pixel-exact icons crisp (window.c).
  bool rescaled_source = (image->link != NULL)
                         || (image->path
                             && (strncmp(image->path, "app.", 4) == 0
                                 || strncmp(image->path, "space.", 6) == 0));
  if (rescaled_source)
    CGContextSetInterpolationQuality(context, kCGInterpolationHigh);

  CGContextDrawImage(context,
                     image->bounds,
                     image->link ? image->link->image_ref : image->image_ref);

  if (rescaled_source)
    CGContextSetInterpolationQuality(context, kCGInterpolationNone);

  if (image->border_width > 0.f && image->border_color.a > 0.f) {
    CGContextSetLineWidth(context, 2*image->border_width);
    CGContextSetRGBStrokeColor(context,
                               image->border_color.r,
                               image->border_color.g,
                               image->border_color.b,
                               image->border_color.a);

    CGContextSetRGBFillColor(context, 0, 0, 0, 0);
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddRoundedRect(path,
                         NULL,
                         image->bounds,
                         corner_radius,
                         corner_radius);

    CGContextAddPath(context, path);
    CGContextDrawPath(context, kCGPathFillStroke);
    CFRelease(path);
  }
  CGContextRestoreGState(context);
}

void image_clear_pointers(struct image* image) {
  image->image_ref = NULL;
  image->data_ref = NULL;
  image->path = NULL;
  image->symbol_name = NULL;
  image->link = NULL;
}

void image_destroy(struct image* image) {
  CGImageRelease(image->image_ref);
  if (image->data_ref) CFRelease(image->data_ref);
  if (image->path) free(image->path);
  if (image->symbol_name) free(image->symbol_name);
  image_clear_pointers(image);
  image->enabled = false;
  image->size = CGSizeZero;
  image->bounds = CGRectZero;
}

static const char* image_symbol_mode_string(int mode) {
  switch (mode) {
    case IMAGE_SYMBOL_MODE_COLOR: return "color";
    case IMAGE_SYMBOL_MODE_DRAW: return "draw";
    case IMAGE_SYMBOL_MODE_AUTOMATIC:
    default: return "automatic";
  }
}

void image_serialize(struct image* image, char* indent, FILE* rsp) {
  char* escaped_path = escape_string(image->path);
  fprintf(rsp, "%s\"value\": \"%s\",\n"
               "%s\"drawing\": \"%s\",\n"
               "%s\"scale\": %f",
               indent, escaped_path ? escaped_path : "(null)",
               indent, format_bool(image->enabled),
               indent, image->scale                );
  free(escaped_path);

  // symbol_name is not emitted: it has no parser, and path ("sf.<name>")
  // already carries it for replay.
  if (image->symbol_name) {
    fprintf(rsp, ",\n"
                 "%s\"symbol_percentage\": %f,\n"
                 "%s\"symbol_mode\": \"%s\"",
                 indent, image->symbol_percentage,
                 indent, image_symbol_mode_string(image->symbol_mode));
    if (image->has_symbol_color)
      fprintf(rsp, ",\n%s\"symbol_color\": \"0x%x\"",
                   indent, image->symbol_color);
  }
  fprintf(rsp, ",\n%s\"rotation\": %f", indent, image->rotation);
}

struct image_subdomain_context {
  struct image* image;
  bool result;
};

static bool image_subdomain_border_color(FILE* rsp, const char* property, char* message, void* context) {
  struct image_subdomain_context* subdomain_context = context;
  subdomain_context->result = color_parse_sub_domain(&subdomain_context->image->border_color,
                                                     rsp,
                                                     token_from_cstr(property),
                                                     message);
  return true;
}

static bool image_subdomain_shadow(FILE* rsp, const char* property, char* message, void* context) {
  struct image_subdomain_context* subdomain_context = context;
  subdomain_context->result = shadow_parse_sub_domain(&subdomain_context->image->shadow,
                                                      rsp,
                                                      token_from_cstr(property),
                                                      message);
  return true;
}

bool image_parse_sub_domain(struct image* image, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_STRING)) {
    return image_load(image, token_to_string(get_token(&message)), rsp);
  }
  else if (token_equals(property, PROPERTY_DRAWING)) {
    return image_set_enabled(image,
                             evaluate_boolean_state(get_token(&message),
                             image->enabled)                            );
  }
  else if (token_equals(property, PROPERTY_SCALE)) {
    ANIMATE_FLOAT(image_set_scale,
                  image,
                  image->scale,
                  token_to_float(get_token(&message)));
  }
  else if (token_equals(property, PROPERTY_CORNER_RADIUS)) {
    struct token token = get_token(&message);
    int64_t corner_radius;
    if (!token_to_int64(token, &corner_radius)) corner_radius = 0;
    if (corner_radius < 0) corner_radius = 0;
    if (corner_radius > (int64_t)UINT32_MAX) corner_radius = UINT32_MAX;
    ANIMATE(image_set_corner_radius,
            image,
            image->corner_radius,
            (uint32_t)corner_radius);
  }
  else if (token_equals(property, PROPERTY_PADDING_LEFT)) {
    ANIMATE(image_set_padding_left,
            image,
            image->padding_left,
            token_to_int(get_token(&message)));
  }
  else if (token_equals(property, PROPERTY_PADDING_RIGHT)) {
    ANIMATE(image_set_padding_right,
            image,
            image->padding_right,
            token_to_int(get_token(&message)));
  }
  else if (token_equals(property, PROPERTY_YOFFSET)) {
    ANIMATE(image_set_yoffset,
            image,
            image->y_offset,
            token_to_int(get_token(&message)));
  }
  else if (token_equals(property, PROPERTY_BORDER_WIDTH)) {
    ANIMATE_FLOAT(image_set_border_width,
                  image,
                  image->border_width,
                  token_to_float(get_token(&message)));
  }
  else if (token_equals(property, PROPERTY_BORDER_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(image_set_border_color,
                  image,
                  image->border_color.hex,
                  token_to_int(token));
  }
  else if (token_equals(property, PROPERTY_PERCENTAGE)) {
    image->symbol_percentage = image_clamp_percentage(token_to_float(get_token(&message)));
    if (image->symbol_name) needs_refresh = image_reload_symbol(image);
  }
  else if (token_equals(property, PROPERTY_SYMBOL_COLOR)) {
    image->symbol_color = token_to_uint32t(get_token(&message));
    image->has_symbol_color = true;
    if (image->symbol_name) needs_refresh = image_reload_symbol(image);
  }
  else if (token_equals(property, PROPERTY_SYMBOL_MODE)) {
    struct token mode_token = get_token(&message);
    bool valid = true;
    if (token_equals(mode_token, "automatic"))
      image->symbol_mode = IMAGE_SYMBOL_MODE_AUTOMATIC;
    else if (token_equals(mode_token, "color"))
      image->symbol_mode = IMAGE_SYMBOL_MODE_COLOR;
    else if (token_equals(mode_token, "draw"))
      image->symbol_mode = IMAGE_SYMBOL_MODE_DRAW;
    else {
      respond(rsp, "[!] Image: Invalid symbol_mode '%s'\n", mode_token.text);
      valid = false;
    }
    if (valid && image->symbol_name) needs_refresh = image_reload_symbol(image);
  }
  else if (token_equals(property, PROPERTY_ROTATION)) {
    ANIMATE_FLOAT(image_set_rotation,
                  image,
                  image->rotation,
                  token_to_float(get_token(&message)));
  }
  else {
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      struct image_subdomain_context subdomain_context = { image, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_BORDER_COLOR, image_subdomain_border_color, &subdomain_context },
        { SUB_DOMAIN_SHADOW,       image_subdomain_shadow,       &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.result;
      }
      respond(rsp,
              "[?] Image: Invalid subdomain: %.*s \n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp, "[?] Image: Unknown property: %.*s \n",
              (int)property.length, property.text);
    }
  }
  return needs_refresh;
}
