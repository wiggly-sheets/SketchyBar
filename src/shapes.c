#include <limits.h>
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

// A negative width means "the item's content width"; resolve it in one
// place so bounds, flow contribution and draw stride never disagree.
static inline uint32_t shape_resolved_width(const struct shape* shape,
                                            uint32_t content_width) {
  return shape->width < 0 ? content_width : (uint32_t)shape->width;
}

// Flow shapes advance one layout cursor by this contribution; length
// measurement and placement must use the same value, with the width already
// resolved through shape_resolved_width. Signed fields mixed with unsigned
// ones wrap in uint32, so the sum is int64 and clamped at 0.
static inline int64_t shape_flow_contribution(const struct shape* shape,
                                              uint32_t width) {
  int64_t contribution = (int64_t)shape->x
                         + (int64_t)shape->repeat * width
                         + (shape->repeat > 1
                            ? (int64_t)(shape->repeat - 1) * shape->gap
                            : 0);
  return contribution < 0 ? 0 : contribution;
}

uint32_t shapes_get_length(struct shape_list* list) {
  int64_t length = 0;
  for (uint32_t i = 0; i < list->count; i++) {
    struct shape* shape = list->shapes[i];
    if (!shape->drawing || !shape->flow) continue;
    // No content width here (this feeds content length): a negative width
    // resolves to 0; layout resolves it to the real content width.
    length += shape_flow_contribution(shape, shape_resolved_width(shape, 0));
  }
  if (length < 0) length = 0;
  // Cap below INT_MAX, not UINT32_MAX: callers add this to signed and
  // unsigned positions, and a saturated return must stay a sane length.
  return length > (int64_t)INT_MAX - 1 ? (uint32_t)(INT_MAX - 1)
                                       : (uint32_t)length;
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

    uint32_t width = shape_resolved_width(shape, content_width);
    uint32_t height = shape->height < 0 ? canvas_height : (uint32_t)shape->height;

    int64_t x;
    if (shape->flow) {
      x = flow_cursor + shape->x;
      flow_cursor += shape_flow_contribution(shape, width);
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

    // int64 stride from the resolved bounds width, so it matches the flow
    // contribution and drawn width; clamped at 0.
    int64_t stride = (int64_t)shape->bounds.size.width + shape->gap;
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
    // Names come from CLI tokens, so escape them like every other
    // serializer does or a quote/backslash breaks the JSON.
    char* escaped_name = escape_string(shape->name);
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
                 indent, indent, escaped_name ? escaped_name : "",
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
    free(escaped_name);
    fprintf(rsp, "\n%s}", indent);
  }
}

static void shapes_unlink_created(struct shape_list* list, struct shape* shape) {
  for (uint32_t i = 0; i < list->count; i++) {
    if (list->shapes[i] != shape) continue;
    memmove(&list->shapes[i],
            &list->shapes[i + 1],
            sizeof(struct shape*) * (list->count - i - 1));
    list->count--;
    break;
  }
  if (shape->name) free(shape->name);
  free(shape);
}

static struct shape* shapes_find(struct shape_list* list, const char* name) {
  for (uint32_t i = 0; i < list->count; i++) {
    if (list->shapes[i]->name && strcmp(list->shapes[i]->name, name) == 0)
      return list->shapes[i];
  }
  return NULL;
}

// Lookup-or-create for the parse branches: shapes_find decides existence
// without creating, so an unknown property falls through to the invalid
// branch below having created nothing.
static struct shape* shapes_ensure(struct shape_list* list, const char* name, bool* created) {
  struct shape* shape = shapes_find(list, name);
  if (shape) {
    *created = false;
    return shape;
  }
  *created = true;
  return shapes_get(list, name);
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

  struct token property = { pair.value, strlen(pair.value) };
  struct shape* shape = NULL;
  bool created = false;

  if (token_equals(property, SHAPE_TYPE)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    if (token_equals(token, ARGUMENT_ROUND_RECT)) shape->type = SHAPE_ROUND_RECT;
    else if (token_equals(token, ARGUMENT_LINE)) shape->type = SHAPE_LINE;
    else if (token_equals(token, ARGUMENT_CIRCLE)) shape->type = SHAPE_CIRCLE;
    else if (token_equals(token, ARGUMENT_RECT)) shape->type = SHAPE_RECT;
    else {
      respond(rsp, "[!] Shapes: Invalid type '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    return true;
  } else if (token_equals(property, PROPERTY_COLOR)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    // color_set_hex reports "changed", not validity (every uint32_t is a
    // valid hex value), so strict-parse first: full consumption and range.
    char* end = NULL;
    unsigned long value = token.length > 0 ? strtoul(token.text, &end, 0) : 0;
    if (token.length == 0 || end != token.text + token.length
        || value > UINT32_MAX) {
      respond(rsp, "[!] Shapes: Invalid color '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    color_set_hex(&shape->color, (uint32_t)value);
    return true;
  } else if (token_equals(property, PROPERTY_XOFFSET)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    shape->x = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_YOFFSET)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    shape->y = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_WIDTH)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    int width = token_to_int(token);
    // A negative width means "content width", which is unknowable while
    // measuring flow length; flow shapes must have a concrete width.
    if (shape->flow && width < 0) {
      respond(rsp, "[!] Shapes: Invalid width '%s' for flow shape\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->width = width;
    return true;
  } else if (token_equals(property, PROPERTY_HEIGHT)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    shape->height = token_to_int(token);
    return true;
  } else if (token_equals(property, PROPERTY_CORNER_RADIUS)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    int radius = token_to_int(token);
    // radius is uint32_t: reject negatives like repeat above instead of
    // wrapping to a huge corner radius.
    if (radius < 0) {
      respond(rsp, "[!] Shapes: Invalid radius '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->radius = radius;
    return true;
  } else if (token_equals(property, SHAPE_REPEAT)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    int repeat = token_to_int(token);
    // repeat is uint32_t: a negative token would wrap to a huge count and
    // hang the draw loop. Reject it like the invalid-property path above.
    if (repeat < 0 || repeat > SHAPE_REPEAT_MAX) {
      respond(rsp, "[!] Shapes: Invalid repeat '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->repeat = repeat;
    return true;
  } else if (token_equals(property, SHAPE_GAP)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    int gap = token_to_int(token);
    // gap is uint32_t: reject negatives like repeat above instead of
    // wrapping to a huge stride.
    if (gap < 0 || gap > SHAPE_GAP_MAX) {
      respond(rsp, "[!] Shapes: Invalid gap '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->gap = gap;
    return true;
  } else if (token_equals(property, SHAPE_ANCHOR)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    // Only l/i/e are meaningful and the serializer prints the anchor
    // unescaped; anything else already fell back to content-left in
    // layout, so reject it instead of storing an arbitrary char.
    if (token.length == 0
        || (token.text[0] != 'l'
            && token.text[0] != 'i'
            && token.text[0] != 'e')) {
      respond(rsp, "[!] Shapes: Invalid anchor '%s'\n", token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->anchor = token.text[0];
    return true;
  } else if (token_equals(property, PROPERTY_FLOW)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    bool flow = evaluate_boolean_state(token, shape->flow);
    if (flow && shape->width < 0) {
      respond(rsp,
              "[!] Shapes: Invalid flow '%s': width must be non-negative\n",
              token.text);
      if (created) shapes_unlink_created(list, shape);
      return false;
    }
    shape->flow = flow;
    return true;
  } else if (token_equals(property, PROPERTY_DRAWING)) {
    shape = shapes_ensure(list, pair.key, &created);
    struct token token = get_token(&message);
    shape->drawing = evaluate_boolean_state(token, shape->drawing);
    return true;
  }
  else {
    respond(rsp, "[!] Shapes: Invalid property '%s'\n", property.text);
    return false;
  }
}
