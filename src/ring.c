#include "ring.h"
#include "bar_manager.h"
#include "animation.h"

#include <math.h>
#include <string.h>

#define RING_CAP_BUTT   'b'
#define RING_CAP_ROUND  'r'
#define RING_CAP_SQUARE 's'
#define RING_MARKER_PLACEMENT_START  's'
#define RING_MARKER_PLACEMENT_CENTER 'c'
#define RING_MARKER_PLACEMENT_END    'e'

static const float ring_full_circle = 2.f * M_PI;

static float ring_clamp_value(float value) {
  if (!float_is_finite(value)) return 0.f;
  if (value < 0.f) return 0.f;
  if (value > 1.f) return 1.f;
  return value;
}

// Draw endpoint angle for a span fraction: the one place the start-angle
// convention and clockwise sign live, shared by arc drawing and markers.
float ring_arc_angle(struct ring* ring, float span) {
  float start = -fmodf(ring->start_angle, 360.f) * deg_to_rad;
  return ring->clockwise ? start - span * ring_full_circle
                         : start + span * ring_full_circle;
}

static float ring_clamped_line_width(struct ring* ring) {
  if (!float_is_finite(ring->line_width) || !(ring->line_width > 0.f))
    return 0.f;
  return min(ring->line_width, (float)ring->width);
}

static float ring_radius(struct ring* ring) {
  float radius = ((float)ring->width - ring_clamped_line_width(ring)) / 2.f;
  return radius > 0.f ? radius : 0.f;
}

static const char* ring_bool_string(bool value) {
  return value ? "true" : "false";
}

static const char* ring_cap_string(char cap) {
  switch (cap) {
    case RING_CAP_BUTT: return "butt";
    case RING_CAP_SQUARE: return "square";
    case RING_CAP_ROUND:
    default: return "round";
  }
}

static CGLineCap ring_line_cap(char cap) {
  switch (cap) {
    case RING_CAP_BUTT: return kCGLineCapButt;
    case RING_CAP_SQUARE: return kCGLineCapSquare;
    case RING_CAP_ROUND:
    default: return kCGLineCapRound;
  }
}

static const char* ring_marker_position_string(char marker_position) {
  switch (marker_position) {
    case RING_MARKER_PLACEMENT_END: return "end";
    case RING_MARKER_PLACEMENT_CENTER: return "center";
    case RING_MARKER_PLACEMENT_START:
    default: return "start";
  }
}

static char ring_marker_position_from_token(struct token token) {
  if (token_equals(token, "start")) return RING_MARKER_PLACEMENT_START;
  if (token_equals(token, "center") || token_equals(token, "centre"))
    return RING_MARKER_PLACEMENT_CENTER;
  if (token_equals(token, "end")) return RING_MARKER_PLACEMENT_END;

  return 0;
}

static char ring_cap_from_token(struct token token) {
  if (token_equals(token, "round")) return RING_CAP_ROUND;
  if (token_equals(token, "butt")) return RING_CAP_BUTT;
  if (token_equals(token, "square")) return RING_CAP_SQUARE;
  return 0;
}

static bool ring_set_value(struct ring* ring, float value) {
  value = ring_clamp_value(value);
  if (ring->value == value) return false;
  ring->value = value;
  return true;
}

static bool ring_set_width(struct ring* ring, int width) {
  if (width <= 0 || width > RING_DIAMETER_MAX) return false;

  bool changed = false;
  uint32_t target_width = (uint32_t)width;
  if (ring->width != target_width) {
    ring->width = target_width;
    changed = true;
  }

  if (ring->line_width > (float)ring->width) {
    ring->line_width = (float)ring->width;
    changed = true;
  }

  return changed;
}

static bool ring_set_line_width(struct ring* ring, float line_width) {
  if (!float_is_finite(line_width) || !(line_width > 0.f)) return false;

  float target_line_width = min(line_width, (float)ring->width);
  if (ring->line_width == target_line_width) return false;
  ring->line_width = target_line_width;
  return true;
}

static bool ring_set_start_angle(struct ring* ring, float start_angle) {
  if (!float_is_finite(start_angle)) return false;
  if (ring->start_angle == start_angle) return false;
  ring->start_angle = start_angle;
  return true;
}

static bool ring_set_clockwise(struct ring* ring, bool clockwise) {
  if (ring->clockwise == clockwise) return false;
  ring->clockwise = clockwise;
  return true;
}

static bool ring_set_cap(struct ring* ring, char cap) {
  if (ring->cap == cap) return false;
  ring->cap = cap;
  return true;
}

static bool ring_set_marker_position(struct ring* ring, char marker_position) {
  if (ring->marker_position == marker_position) return false;
  ring->marker_position = marker_position;
  return true;
}

static bool ring_set_color(struct ring* ring, uint32_t color) {
  return color_set_hex(&ring->color, color);
}

static bool ring_set_track_color(struct ring* ring, uint32_t color) {
  return color_set_hex(&ring->track_color, color);
}

static bool ring_set_marker_icon(struct ring* ring, char* icon) {
  bool changed = false;
  if (!ring->marker.drawing) {
    ring->marker.drawing = true;
    changed = true;
  }
  return text_set_string(&ring->marker, icon, false) || changed;
}

void ring_init(struct ring* ring) {
  ring->enabled = true;
  ring->clockwise = true;
  ring->width = 20;
  ring->value = 0.f;
  ring->line_width = 2.f;
  ring->start_angle = 270.f;
  ring->cap = RING_CAP_ROUND;
  ring->marker_position = RING_MARKER_PLACEMENT_START;
  ring->bounds = (CGRect){{0, 0}, {0, 0}};

  color_init(&ring->color, 0xffffffff);
  color_init(&ring->track_color, 0x33ffffff);
  text_init(&ring->marker);
  badge_init(&ring->badge);
  ring->marker.advance_centering = true;
  ring->badge.advance_centering = true;
  ring->marker.drawing = false;
  ring->marker.background.enabled = false;
  ring->marker.padding_left = 0;
  ring->marker.padding_right = 0;
}

void ring_clear_pointers(struct ring* ring) {
  text_clear_pointers(&ring->marker);
  badge_clear_pointers(&ring->badge);
}

// Precondition: dest must already be destroyed/cleared (see bar_item_inherit_from_item); ring_copy does not free dest contents, matching text_copy/badge_copy.
void ring_copy(struct ring* ring, struct ring* source) {
  if (ring == source) return;
  *ring = *source;
  ring_clear_pointers(ring);

  text_copy(&ring->marker, &source->marker);
  badge_copy(&ring->badge, &source->badge);
}

void ring_setup(struct ring* ring, uint32_t width) {
  ring_set_width(ring, (int)width);
  ring->enabled = true;
}

uint32_t ring_get_length(struct ring* ring) {
  return ring->enabled ? ring->width : 0;
}

uint32_t ring_get_height(struct ring* ring) {
  return ring->enabled ? ring->width : 0;
}

void ring_calculate_bounds(struct ring* ring, uint32_t x, uint32_t y) {
  ring->bounds.origin.x = x;
  ring->bounds.origin.y = y - (float)ring->width / 2.f;
  ring->bounds.size.width = ring->width;
  ring->bounds.size.height = ring->width;

  badge_calculate_bounds(&ring->badge, ring->bounds);

  if (!ring->marker.drawing) return;

  float radius = ring_radius(ring);

  CGPoint center = CGPointMake(ring->bounds.origin.x + ring->bounds.size.width / 2.f,
                               ring->bounds.origin.y + ring->bounds.size.height / 2.f);
  CGPoint marker_center;
  if (ring->marker_position == RING_MARKER_PLACEMENT_CENTER) {
    marker_center = center;
  } else {
    float span = ring->marker_position == RING_MARKER_PLACEMENT_END
                 ? ring_clamp_value(ring->value) : 0.f;
    float angle = ring_arc_angle(ring, span);
    marker_center = CGPointMake(center.x + cosf(angle) * radius,
                                center.y + sinf(angle) * radius);
  }

  float marker_width = text_get_length(&ring->marker, false);

  text_calculate_bounds_f(&ring->marker,
                          marker_center.x - marker_width / 2.f,
                          marker_center.y);
}

void ring_draw(struct ring* ring, CGContextRef context) {
  if (!ring->enabled || ring->width == 0) return;

  float line_width = ring_clamped_line_width(ring);
  bool draws_arc = line_width > 0.f
                   && (ring->track_color.a > 0.f
                       || (ring->color.a > 0.f && ring->value > 0.f));
  if (draws_arc) {
    float radius = ring_radius(ring);

    CGPoint center = CGPointMake(ring->bounds.origin.x + ring->bounds.size.width / 2.f,
                                 ring->bounds.origin.y + ring->bounds.size.height / 2.f);

    float start = ring_arc_angle(ring, 0.f);
    bool cg_clockwise = ring->clockwise;

    CGContextSaveGState(context);
    CGContextSetLineWidth(context, line_width);
    CGContextSetLineCap(context, ring_line_cap(ring->cap));

    if (ring->track_color.a > 0.f) {
      float end = ring_arc_angle(ring, 1.f);
      CGContextSetRGBStrokeColor(context,
                                 ring->track_color.r,
                                 ring->track_color.g,
                                 ring->track_color.b,
                                 ring->track_color.a);
      CGContextAddArc(context, center.x, center.y, radius, start, end, cg_clockwise);
      CGContextStrokePath(context);
    }

    if (ring->color.a > 0.f && ring->value > 0.f) {
      float end = ring_arc_angle(ring, ring_clamp_value(ring->value));
      CGContextSetRGBStrokeColor(context,
                                 ring->color.r,
                                 ring->color.g,
                                 ring->color.b,
                                 ring->color.a);
      CGContextAddArc(context, center.x, center.y, radius, start, end, cg_clockwise);
      CGContextStrokePath(context);
    }

    CGContextRestoreGState(context);
  }

  text_draw(&ring->marker, context);
  if (ring->marker.drawing) badge_draw(&ring->marker.badge, context);
  badge_draw(&ring->badge, context);
}

void ring_serialize(struct ring* ring, char* indent, FILE* rsp) {
  fprintf(rsp, "%s\"value\": \"%f\",\n"
               "%s\"percentage\": \"%f\",\n"
               "%s\"color\": \"0x%x\",\n"
               "%s\"track_color\": \"0x%x\",\n"
               "%s\"line_width\": \"%f\",\n"
               "%s\"width\": \"%u\",\n"
               "%s\"start_angle\": \"%f\",\n"
               "%s\"clockwise\": \"%s\",\n"
               "%s\"cap\": \"%s\",\n",
               indent, ring->value,
               indent, ring->value * 100.f,
               indent, ring->color.hex,
               indent, ring->track_color.hex,
               indent, ring->line_width,
               indent, ring->width,
               indent, ring->start_angle,
               indent, ring_bool_string(ring->clockwise),
               indent, ring_cap_string(ring->cap));

  char* deeper_indent = indent_deeper(indent);

  fprintf(rsp, "%s\"marker\": {\n"
               "%s\"position\": \"%s\",\n",
               indent,
               deeper_indent,
               ring_marker_position_string(ring->marker_position));
  text_serialize(&ring->marker, deeper_indent, rsp);
  fprintf(rsp, "\n%s},\n", indent);
  fprintf(rsp, "%s\"badge\": {\n", indent);
  badge_serialize(&ring->badge, deeper_indent, rsp);
  fprintf(rsp, "\n%s}", indent);
  free(deeper_indent);
}

void ring_destroy(struct ring* ring) {
  text_destroy(&ring->marker);
  badge_destroy(&ring->badge);
  ring_clear_pointers(ring);
}

struct ring_subdomain_context {
  struct ring* ring;
  bool needs_refresh;
};

static bool ring_subdomain_color(FILE* rsp, const char* property, char* message, void* context) {
  struct ring_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = color_parse_sub_domain(&subdomain_context->ring->color,
                                                            rsp,
                                                            token_from_cstr(property),
                                                            message                 );
  return true;
}

static bool ring_subdomain_track_color(FILE* rsp, const char* property, char* message, void* context) {
  struct ring_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = color_parse_sub_domain(&subdomain_context->ring->track_color,
                                                            rsp,
                                                            token_from_cstr(property),
                                                            message                   );
  return true;
}

static bool ring_subdomain_marker(FILE* rsp, const char* property, char* message, void* context) {
  struct ring_subdomain_context* subdomain_context = context;
  struct ring* ring = subdomain_context->ring;
  struct token entry = token_from_cstr(property);
  char* message_cursor = message;
  if (token_equals(entry, PROPERTY_ICON)) {
    subdomain_context->needs_refresh = ring_set_marker_icon(ring, token_to_string(get_token(&message_cursor)));
  } else if (token_equals(entry, PROPERTY_POSITION)) {
    struct token token = get_token(&message_cursor);
    char marker_position = ring_marker_position_from_token(token);
    if (marker_position == 0) {
      respond(rsp, "[!] Ring: Invalid marker position '%s'\n", token.text);
      subdomain_context->needs_refresh = false;
    } else {
      subdomain_context->needs_refresh = ring_set_marker_position(ring, marker_position);
    }
  } else {
    subdomain_context->needs_refresh = text_parse_sub_domain(&ring->marker,
                                                             rsp,
                                                             entry,
                                                             message);
  }
  return true;
}

static bool ring_subdomain_badge(FILE* rsp, const char* property, char* message, void* context) {
  struct ring_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = badge_parse_sub_domain(&subdomain_context->ring->badge,
                                                            rsp,
                                                            token_from_cstr(property),
                                                            message                 );
  return true;
}

bool ring_parse_sub_domain(struct ring* ring, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;

  if (token_equals(property, PROPERTY_VALUE)) {
    float value = ring_clamp_value(token_to_float(get_token(&message)));
    ANIMATE_FLOAT(ring_set_value,
                  ring,
                  ring->value,
                  value);
  }
  else if (token_equals(property, PROPERTY_PERCENTAGE)) {
    float value = ring_clamp_value(token_to_float(get_token(&message)) / 100.f);
    ANIMATE_FLOAT(ring_set_value,
                  ring,
                  ring->value,
                  value);
  }
  else if (token_equals(property, PROPERTY_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(ring_set_color,
                  ring,
                  ring->color.hex,
                  token_to_uint32t(token));
  }
  else if (token_equals(property, PROPERTY_TRACK_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(ring_set_track_color,
                  ring,
                  ring->track_color.hex,
                  token_to_uint32t(token));
  }
  else if (token_equals(property, PROPERTY_LINE_WIDTH)) {
    struct token token = get_token(&message);
    float line_width = token_to_float(token);
    if (!float_is_finite(line_width) || !(line_width > 0.f)) {
      respond(rsp, "[!] Ring: Invalid line_width '%s'\n", token.text);
    } else {
      ANIMATE_FLOAT(ring_set_line_width,
                    ring,
                    ring->line_width,
                    line_width);
    }
  }
  else if (token_equals(property, PROPERTY_WIDTH)) {
    struct token token = get_token(&message);
    int64_t width;
    if (!token_to_int64(token, &width) || width <= 0 || width > RING_DIAMETER_MAX) {
      respond(rsp, "[!] Ring: Invalid width '%s'\n", token.text);
    } else {
      ANIMATE(ring_set_width,
              ring,
              ring->width,
              (int)width);
    }
  }
  else if (token_equals(property, PROPERTY_START_ANGLE)) {
    struct token token = get_token(&message);
    ANIMATE_FLOAT(ring_set_start_angle,
                  ring,
                  ring->start_angle,
                  token_to_float(token));
  }
  else if (token_equals(property, PROPERTY_CLOCKWISE)) {
    needs_refresh = ring_set_clockwise(ring,
                                       evaluate_boolean_state(get_token(&message),
                                                              ring->clockwise));
  }
  else if (token_equals(property, PROPERTY_CAP)) {
    struct token token = get_token(&message);
    char cap = ring_cap_from_token(token);
    if (cap == 0) {
      respond(rsp, "[!] Ring: Invalid cap '%s'\n", token.text);
    } else {
      needs_refresh = ring_set_cap(ring, cap);
    }
  }
  else if (token_equals(property, SUB_DOMAIN_MARKER)) {
    needs_refresh = ring_set_marker_icon(ring, token_to_string(get_token(&message)));
  }
  else if (token_equals(property, SUB_DOMAIN_BADGE)) {
    return badge_set_value(&ring->badge, token_to_string(get_token(&message)));
  }
  else {
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      struct ring_subdomain_context subdomain_context = { ring, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_COLOR,       ring_subdomain_color,       &subdomain_context },
        { PROPERTY_TRACK_COLOR,   ring_subdomain_track_color, &subdomain_context },
        { SUB_DOMAIN_MARKER,      ring_subdomain_marker,      &subdomain_context },
        { SUB_DOMAIN_BADGE,       ring_subdomain_badge,       &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.needs_refresh;
      }
      respond(rsp,
              "[!] Ring: Invalid subdomain '%.*s'\n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp,
              "[!] Ring: Invalid property '%.*s'\n",
              (int)(dot ? dot - property.text : property.length),
              property.text);
    }
  }

  return needs_refresh;
}
