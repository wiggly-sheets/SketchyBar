#include "shapes.h"
#include "misc/defines.h"

// repeat/gap are uint32_t and feed the draw loop and stride: an
// unbounded value (INT_MAX from a negative-then-cast token, or a huge
// number) would freeze drawing or overflow the stride. 4096 copies of a
// shape is far past any real layout.
#define SHAPE_REPEAT_MAX 4096
#define SHAPE_GAP_MAX    4096

#define SHAPE_TYPE                      "type"
#define SHAPE_ANCHOR                    "anchor"
#define SHAPE_REPEAT                    "repeat"
#define SHAPE_GAP                       "gap"

static struct shape* shape_create(void) {
  struct shape* shape = malloc(sizeof(struct shape));
  memset(shape, 0, sizeof(struct shape));
  shape->drawing = true;
  shape->type = SHAPE_RECT;
  shape->color = g_transparent;
  shape->anchor = 'i';
  shape->width = 10;
  shape->height = 10;
  shape->repeat = 1;
  shape->gap = 0;
  return shape;
}

void shapes_init(struct shape_list* list) {
  list->shapes = NULL;
  list->count = 0;
}

void shapes_destroy(struct shape_list* list) {
  for (uint32_t i = 0; i < list->count; i++) {
    if (list->shapes[i]->name) free(list->shapes[i]->name);
    free(list->shapes[i]);
  }
  if (list->shapes) free(list->shapes);
  shapes_init(list);
}

void shapes_copy(struct shape_list* list, struct shape_list* source) {
  if (list == source) return;
  shapes_destroy(list);
  for (uint32_t i = 0; i < source->count; i++) {
    struct shape* shape = shape_create();
    struct shape* src = source->shapes[i];
    *shape = *src;
    // bounds are computed state, recomputed by shapes_calculate_bounds:
    // HEAD's explicit field list (on a zeroed shape_create) left it zero,
    // so zero it instead of copying the source's stale bounds. Future
    // pointer fields must be deep-copied here -- audit struct shape
    // whenever it changes (name is the only pointer field today).
    memset(&shape->bounds, 0, sizeof(shape->bounds));
    shape->name = src->name ? string_copy(src->name) : NULL;
    list->shapes = realloc(list->shapes, sizeof(struct shape*) * (list->count + 1));
    list->shapes[list->count++] = shape;
  }
}

struct shape* shapes_get(struct shape_list* list, const char* name) {
  for (uint32_t i = 0; i < list->count; i++) {
    if (list->shapes[i]->name && strcmp(list->shapes[i]->name, name) == 0)
      return list->shapes[i];
  }

  struct shape* shape = shape_create();
  shape->name = string_copy((char*)name);
  list->shapes = realloc(list->shapes, sizeof(struct shape*) * (list->count + 1));
  list->shapes[list->count++] = shape;
  return shape;
}

uint32_t shapes_get_length(struct shape_list* list) {
  int64_t length = 0;
  for (uint32_t i = 0; i < list->count; i++) {
    struct shape* shape = list->shapes[i];
    if (!shape->drawing || !shape->flow) continue;
    // Signed fields mixed with unsigned ones wrap in uint32; accumulate
    // in int64 and clamp each contribution at 0 instead.
    int64_t contribution = (int64_t)shape->x
                           + (int64_t)shape->repeat * shape->width
                           + (shape->repeat > 1
                              ? (int64_t)(shape->repeat - 1) * shape->gap
                              : 0);
    if (contribution < 0) contribution = 0;
    length += contribution;
  }
  if (length < 0) length = 0;
  return length > UINT32_MAX ? UINT32_MAX : (uint32_t)length;
}

void shapes_calculate_bounds(struct shape_list* list,
                             uint32_t content_x,
                             uint32_t icon_end_x,
                             uint32_t content_right_x,
                             uint32_t content_y,
                             uint32_t content_width,
                             uint32_t canvas_height        ) {
  // Flow shapes lay out in item order from the icon end, one cursor shared
  // by all of them (same contribution shapes_get_length measures).
  // Overlays stay anchored: 'i' icon end, 'e' content right, else content
  // left, plus their own x.
  int64_t flow_cursor = icon_end_x;
  for (uint32_t i = 0; i < list->count; i++) {
    struct shape* shape = list->shapes[i];
    if (!shape->drawing) continue;

    uint32_t width = shape->width < 0 ? content_width : (uint32_t)shape->width;
    uint32_t height = shape->height < 0 ? canvas_height : (uint32_t)shape->height;

    int64_t x;
    if (shape->flow) {
      x = flow_cursor + shape->x;
      // Same clamp rule as shapes_get_length: a negative contribution
      // advances the cursor by 0, so placement always matches measured
      // length.
      int64_t contribution = (int64_t)shape->x
                             + (int64_t)shape->repeat * shape->width
                             + (shape->repeat > 1
                                ? (int64_t)(shape->repeat - 1) * shape->gap
                                : 0);
      if (contribution < 0) contribution = 0;
      flow_cursor += contribution;
    } else {
      x = content_x;
      if (shape->anchor == 'i') x = icon_end_x;
      else if (shape->anchor == 'e') x = content_right_x;
      x += shape->x;
    }
    if (x < 0) x = 0;

    shape->bounds = CGRectMake((CGFloat)x,
                               (CGFloat)((int64_t)content_y + shape->y),
                               width,
                               height                   );
  }
}

void shapes_draw(struct shape_list* list, CGContextRef context) {
  for (uint32_t i = 0; i < list->count; i++) {
    struct shape* shape = list->shapes[i];
    if (!shape->drawing) continue;

    CGContextSetRGBFillColor(context,
                             shape->color.r,
                             shape->color.g,
                             shape->color.b,
                             shape->color.a  );

    // int64 stride, clamped: width is signed and gap unsigned, so the
    // uint32 sum wrapped for negative widths.
    int64_t stride = (int64_t)shape->width + shape->gap;
    if (stride < 0) stride = 0;
    for (uint32_t r = 0; r < shape->repeat; r++) {
      CGRect bounds = shape->bounds;
      bounds.origin.x += (CGFloat)((int64_t)r * stride);

      if (shape->type == SHAPE_ROUND_RECT) {
        CGPathRef path = CGPathCreateWithRoundedRect(bounds,
                                                     shape->radius,
                                                     shape->radius,
                                                     NULL         );
        CGContextAddPath(context, path);
        CGContextFillPath(context);
        CFRelease(path);
      } else if (shape->type == SHAPE_CIRCLE) {
        CGContextFillEllipseInRect(context, bounds);
      } else {
        // SHAPE_RECT and SHAPE_LINE; a line is a rect with its height
        // clamped to the last pixel row it covers.
        if (shape->type == SHAPE_LINE && bounds.size.height > 1)
          bounds.origin.y += bounds.size.height - 1;
        if (shape->type == SHAPE_LINE) bounds.size.height = 1;
        CGContextFillRect(context, bounds);
      }
    }
  }
}

void shapes_serialize(struct shape_list* list, char* indent, FILE* rsp) {
  for (uint32_t i = 0; i < list->count; i++) {
    struct shape* shape = list->shapes[i];
    const char* type = shape->type == SHAPE_ROUND_RECT ? "round_rect"
                     : shape->type == SHAPE_CIRCLE     ? "circle"
                     : shape->type == SHAPE_LINE       ? "line"
                                                       : "rect";
    if (i > 0) fprintf(rsp, ",\n");
    fprintf(rsp, "%s{\n"
                 "%s%s\"name\": \"%s\",\n"
                 "%s%s\"type\": \"%s\",\n"
                 "%s%s\"drawing\": \"%s\",\n"
                 "%s%s\"flow\": \"%s\",\n"
                 "%s%s\"color\": \"0x%x\",\n"
                 "%s%s\"x\": %d,\n"
                 "%s%s\"y\": %d,\n"
                 "%s%s\"width\": %d,\n"
                 "%s%s\"height\": %d,\n"
                 "%s%s\"radius\": %u,\n"
                 "%s%s\"repeat\": %u,\n"
                 "%s%s\"gap\": %u,\n"
                 "%s%s\"anchor\": \"%c\"",
                 indent,
                 indent, indent, shape->name ? shape->name : "",
                 indent, indent, type,
                 indent, indent, format_bool(shape->drawing),
                 indent, indent, format_bool(shape->flow),
                 indent, indent, shape->color.hex,
                 indent, indent, shape->x,
                 indent, indent, shape->y,
                 indent, indent, shape->width,
                 indent, indent, shape->height,
                 indent, indent, shape->radius,
                 indent, indent, shape->repeat,
                 indent, indent, shape->gap,
                 indent, indent, shape->anchor             );
    fprintf(rsp, "\n%s}", indent);
  }
}

bool shapes_parse_sub_domain(struct shape_list* list,
                             FILE* rsp,
                             struct token entry,
                             char* message                 ) {
  struct key_value_pair pair = get_key_value_pair(entry.text, '.');
  if (!pair.key || !pair.value) {
    respond(rsp, "[!] Shapes: Expected 'shape.<name>.<property>'\n");
    return false;
  }

  // Validate the property before shapes_get: it creates the named shape
  // on miss, so an invalid property must not leave a new shape behind.
  struct token property = { pair.value, strlen(pair.value) };
  bool known_property = token_equals(property, SHAPE_TYPE)
                        || token_equals(property, PROPERTY_COLOR)
                        || token_equals(property, PROPERTY_XOFFSET)
                        || token_equals(property, PROPERTY_YOFFSET)
                        || token_equals(property, PROPERTY_WIDTH)
                        || token_equals(property, PROPERTY_HEIGHT)
                        || token_equals(property, PROPERTY_CORNER_RADIUS)
                        || token_equals(property, SHAPE_REPEAT)
                        || token_equals(property, SHAPE_GAP)
                        || token_equals(property, SHAPE_ANCHOR)
                        || token_equals(property, PROPERTY_FLOW)
                        || token_equals(property, PROPERTY_DRAWING);
  if (!known_property) {
    respond(rsp, "[!] Shapes: Invalid property '%s'\n", property.text);
    return false;
  }

  struct shape* shape = shapes_get(list, pair.key);

  if (token_equals(property, SHAPE_TYPE)) {
    struct token token = get_token(&message);
    if (token_equals(token, ARGUMENT_ROUND_RECT)) shape->type = SHAPE_ROUND_RECT;
    else if (token_equals(token, ARGUMENT_LINE)) shape->type = SHAPE_LINE;
    else if (token_equals(token, ARGUMENT_CIRCLE)) shape->type = SHAPE_CIRCLE;
    else shape->type = SHAPE_RECT;
    return true;
  } else if (token_equals(property, PROPERTY_COLOR)) {
    struct token token = get_token(&message);
    return color_set_hex(&shape->color, token_to_int(token));
  } else if (token_equals(property, PROPERTY_XOFFSET)) {
    struct token token = get_token(&message);
    shape->x = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    shape->y = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_WIDTH)) {
    struct token token = get_token(&message);
    shape->width = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_HEIGHT)) {
    struct token token = get_token(&message);
    shape->height = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_CORNER_RADIUS)) {
    struct token token = get_token(&message);
    int radius = token_to_int(token);
    // radius is uint32_t: reject negatives like repeat above instead of
    // wrapping to a huge corner radius.
    if (radius < 0) {
      respond(rsp, "[!] Shapes: Invalid radius '%s'\n", token.text);
      return false;
    }
    shape->radius = radius;
    return true;
  } else if (token_equals(property, SHAPE_REPEAT)) {
    struct token token = get_token(&message);
    int repeat = token_to_int(token);
    // repeat is uint32_t: a negative token would wrap to a huge count and
    // hang the draw loop. Reject it like the invalid-property path above.
    if (repeat < 0 || repeat > SHAPE_REPEAT_MAX) {
      respond(rsp, "[!] Shapes: Invalid repeat '%s'\n", token.text);
      return false;
    }
    shape->repeat = repeat;
    return true;
  } else if (token_equals(property, SHAPE_GAP)) {
    struct token token = get_token(&message);
    int gap = token_to_int(token);
    // gap is uint32_t: reject negatives like repeat above instead of
    // wrapping to a huge stride.
    if (gap < 0 || gap > SHAPE_GAP_MAX) {
      respond(rsp, "[!] Shapes: Invalid gap '%s'\n", token.text);
      return false;
    }
    shape->gap = gap;
    return true;
  } else if (token_equals(property, SHAPE_ANCHOR)) {
    struct token token = get_token(&message);
    shape->anchor = token.text[0];
    return true;
  } else if (token_equals(property, PROPERTY_FLOW)) {
    struct token token = get_token(&message);
    shape->flow = evaluate_boolean_state(token, shape->flow);
    return true;
  } else if (token_equals(property, PROPERTY_DRAWING)) {
    struct token token = get_token(&message);
    shape->drawing = evaluate_boolean_state(token, shape->drawing);
    return true;
  }
  else {
    respond(rsp, "[!] Shapes: Invalid property '%s'\n", property.text);
    return false;
  }
}
