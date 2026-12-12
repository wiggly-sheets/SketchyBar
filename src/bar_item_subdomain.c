#include "bar_item.h"
#include "bar_manager.h"

// Item subdomain dispatch (icon.x, background.color, popup.y, ...), split
// out of bar_item.c so the item hub stays readable. Each handler forwards to
// the owning component's parser; gated components keep their original
// responses.

struct bar_item_subdomain_context {
  struct bar_item* bar_item;
  bool needs_refresh;
};

static struct token bar_item_subdomain_token(const char* property) {
  return (struct token){ (char*)property, strlen(property) };
}

static bool bar_item_subdomain_icon(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = text_parse_sub_domain(&subdomain_context->bar_item->icon,
                                                           rsp,
                                                           bar_item_subdomain_token(property),
                                                           message);
  return true;
}

static bool bar_item_subdomain_label(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = text_parse_sub_domain(&subdomain_context->bar_item->label,
                                                           rsp,
                                                           bar_item_subdomain_token(property),
                                                           message);
  return true;
}

static bool bar_item_subdomain_background(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = background_parse_sub_domain(&subdomain_context->bar_item->background,
                                                                 rsp,
                                                                 bar_item_subdomain_token(property),
                                                                 message);
  return true;
}

static bool bar_item_subdomain_popup(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = popup_parse_sub_domain(&subdomain_context->bar_item->popup,
                                                            rsp,
                                                            bar_item_subdomain_token(property),
                                                            message);
  return true;
}

static bool bar_item_subdomain_shape(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  struct bar_item* bar_item = subdomain_context->bar_item;
  // Brackets never draw shapes (bar_item_draw returns before shapes_draw
  // and the solver skips GROUP bounds), so a shape here would claim
  // content length and silently never appear.
  if (bar_item->type == BAR_COMPONENT_GROUP) {
    respond(rsp, "[!] Item (%s): Trying to set a shape property on a bracket item\n", bar_item->name);
    return true;
  }
  subdomain_context->needs_refresh = shapes_parse_sub_domain(&bar_item->shapes,
                                                             rsp,
                                                             bar_item_subdomain_token(property),
                                                             message);
  return true;
}

static bool bar_item_subdomain_graph(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  struct bar_item* bar_item = subdomain_context->bar_item;
  if (bar_item->has_graph || bar_item == &g_bar_manager.default_item) {
    subdomain_context->needs_refresh = graph_parse_sub_domain(&bar_item->graph,
                                                              rsp,
                                                              bar_item_subdomain_token(property),
                                                              message);
  } else {
    respond(rsp, "[!] Item (%s): Trying to set a graph property on a non-graph item\n", bar_item->name);
  }
  return true;
}

static bool bar_item_subdomain_alias(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  struct bar_item* bar_item = subdomain_context->bar_item;
  if (bar_item->has_alias || bar_item == &g_bar_manager.default_item) {
    subdomain_context->needs_refresh = alias_parse_sub_domain(&bar_item->alias,
                                                              rsp,
                                                              bar_item_subdomain_token(property),
                                                              message);
  } else {
    respond(rsp, "[!] Item (%s): Trying to set an alias property on a non-alias item\n", bar_item->name);
  }
  return true;
}

// Peeks at the width token without consuming message: the add path caps
// slider/ring sizes (message.c), but --set slider.width / ring.width goes
// straight to the setters, so reject oversized values here first. Values
// <= 0 keep flowing to the component parsers and their existing errors.
static bool bar_item_subdomain_width_exceeds(char* message, uint32_t max_size, struct token* token_out) {
  char* cursor = message;
  struct token token = get_token(&cursor);
  *token_out = token;
  return token_to_int(token) > (int)max_size;
}

static bool bar_item_subdomain_slider(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  struct bar_item* bar_item = subdomain_context->bar_item;
  if (bar_item->has_slider || bar_item == &g_bar_manager.default_item) {
    struct token property_token = bar_item_subdomain_token(property);
    struct token width_token;
    if (token_equals(property_token, PROPERTY_WIDTH)
        && bar_item_subdomain_width_exceeds(message, SLIDER_WIDTH_MAX, &width_token)) {
      respond(rsp, "[!] Slider: Invalid width '%s'\n", width_token.text);
      return true;
    }
    subdomain_context->needs_refresh = slider_parse_sub_domain(&bar_item->slider,
                                                               rsp,
                                                               bar_item_subdomain_token(property),
                                                               message);
  } else {
    respond(rsp, "[!] Item (%s): Trying to set a slider property on a non-slider item\n", bar_item->name);
  }
  return true;
}

static bool bar_item_subdomain_ring(FILE* rsp, const char* property, char* message, void* context) {
  struct bar_item_subdomain_context* subdomain_context = context;
  struct bar_item* bar_item = subdomain_context->bar_item;
  if (bar_item->has_ring || bar_item == &g_bar_manager.default_item) {
    struct token property_token = bar_item_subdomain_token(property);
    struct token width_token;
    if (token_equals(property_token, PROPERTY_WIDTH)
        && bar_item_subdomain_width_exceeds(message, RING_DIAMETER_MAX, &width_token)) {
      respond(rsp, "[!] Ring: Invalid width '%s'\n", width_token.text);
      return true;
    }
    subdomain_context->needs_refresh = ring_parse_sub_domain(&bar_item->ring,
                                                             rsp,
                                                             bar_item_subdomain_token(property),
                                                             message);
  } else {
    respond(rsp, "[!] Item (%s): Trying to set a ring property on a non-ring item\n", bar_item->name);
  }
  return true;
}

// Returns true when property had a subdomain part and was handled, including
// the invalid-subdomain response; false (no dot or trailing dot) lets the
// caller continue with the plain property chain.
bool bar_item_parse_sub_domain(struct bar_item* bar_item,
                               FILE* rsp,
                               struct token property,
                               char* message,
                               bool* needs_refresh) {
  char* dot = memchr(property.text, '.', property.length);
  if (!dot || dot == property.text + property.length - 1) return false;

  struct bar_item_subdomain_context subdomain_context = { bar_item, false };
  const struct subdomain_entry subdomain_table[] = {
    { SUB_DOMAIN_ICON,       bar_item_subdomain_icon,       &subdomain_context },
    { SUB_DOMAIN_LABEL,      bar_item_subdomain_label,      &subdomain_context },
    { SUB_DOMAIN_BACKGROUND, bar_item_subdomain_background, &subdomain_context },
    { SUB_DOMAIN_POPUP,      bar_item_subdomain_popup,      &subdomain_context },
    { SUB_DOMAIN_SHAPE,      bar_item_subdomain_shape,      &subdomain_context },
    { SUB_DOMAIN_GRAPH,      bar_item_subdomain_graph,      &subdomain_context },
    { SUB_DOMAIN_ALIAS,      bar_item_subdomain_alias,      &subdomain_context },
    { SUB_DOMAIN_SLIDER,     bar_item_subdomain_slider,     &subdomain_context },
    { SUB_DOMAIN_RING,       bar_item_subdomain_ring,       &subdomain_context },
  };

  if (dispatch_subdomain(rsp,
                         property.text,
                         message,
                         subdomain_table,
                         array_count(subdomain_table))) {
    *needs_refresh = subdomain_context.needs_refresh;
  } else {
    respond(rsp,
            "[!] Item (%s): Invalid subdomain '%.*s'\n",
            bar_item->name,
            (int)(dot - property.text),
            property.text);
  }
  return true;
}
