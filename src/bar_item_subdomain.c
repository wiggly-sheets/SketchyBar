#include "bar_item.h"
#include "bar_manager.h"

// Item subdomain dispatch (icon.x, background.color, popup.y, ...), split
// out of bar_item.c so the item hub stays readable. Ungated components
// point straight at their parsers via dispatch_subdomain_parsers; gated
// components (type checks, width caps, bracket shapes) keep a wrapper.

static bool bar_item_subdomain_shape(void* component, FILE* rsp, struct token property, char* message) {
  struct bar_item* bar_item = component;
  // Brackets never draw shapes (bar_item_draw returns before shapes_draw
  // and the solver skips GROUP bounds), so a shape here would claim
  // content length and silently never appear.
  if (bar_item->type == BAR_COMPONENT_GROUP) {
    respond(rsp, "[!] Item (%s): Trying to set a shape property on a bracket item\n", bar_item->name);
    return false;
  }
  return shapes_parse_sub_domain(&bar_item->shapes, rsp, property, message);
}

static bool bar_item_subdomain_graph(void* component, FILE* rsp, struct token property, char* message) {
  struct bar_item* bar_item = component;
  if (bar_item->has_graph || bar_item == &g_bar_manager.default_item)
    return graph_parse_sub_domain(&bar_item->graph, rsp, property, message);
  respond(rsp, "[!] Item (%s): Trying to set a graph property on a non-graph item\n", bar_item->name);
  return false;
}

static bool bar_item_subdomain_alias(void* component, FILE* rsp, struct token property, char* message) {
  struct bar_item* bar_item = component;
  if (bar_item->has_alias || bar_item == &g_bar_manager.default_item)
    return alias_parse_sub_domain(&bar_item->alias, rsp, property, message);
  respond(rsp, "[!] Item (%s): Trying to set an alias property on a non-alias item\n", bar_item->name);
  return false;
}

static bool bar_item_subdomain_slider(void* component, FILE* rsp, struct token property, char* message) {
  struct bar_item* bar_item = component;
  if (!(bar_item->has_slider || bar_item == &g_bar_manager.default_item)) {
    respond(rsp, "[!] Item (%s): Trying to set a slider property on a non-slider item\n", bar_item->name);
    return false;
  }
  return slider_parse_sub_domain(&bar_item->slider, rsp, property, message);
}

static bool bar_item_subdomain_ring(void* component, FILE* rsp, struct token property, char* message) {
  struct bar_item* bar_item = component;
  if (!(bar_item->has_ring || bar_item == &g_bar_manager.default_item)) {
    respond(rsp, "[!] Item (%s): Trying to set a ring property on a non-ring item\n", bar_item->name);
    return false;
  }
  return ring_parse_sub_domain(&bar_item->ring, rsp, property, message);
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

  const struct subdomain_parser_entry subdomain_table[] = {
    { SUB_DOMAIN_ICON,       (subdomain_parser)text_parse_sub_domain,       &bar_item->icon },
    { SUB_DOMAIN_LABEL,      (subdomain_parser)text_parse_sub_domain,       &bar_item->label },
    { SUB_DOMAIN_BACKGROUND, (subdomain_parser)background_parse_sub_domain, &bar_item->background },
    { SUB_DOMAIN_POPUP,      (subdomain_parser)popup_parse_sub_domain,      &bar_item->popup },
    { SUB_DOMAIN_SHAPE,      bar_item_subdomain_shape,                      bar_item },
    { SUB_DOMAIN_GRAPH,      bar_item_subdomain_graph,                      bar_item },
    { SUB_DOMAIN_ALIAS,      bar_item_subdomain_alias,                      bar_item },
    { SUB_DOMAIN_SLIDER,     bar_item_subdomain_slider,                     bar_item },
    { SUB_DOMAIN_RING,       bar_item_subdomain_ring,                       bar_item },
  };

  bool result = false;
  if (dispatch_subdomain_parsers(rsp,
                                 property.text,
                                 message,
                                 subdomain_table,
                                 array_count(subdomain_table),
                                 &result)) {
    *needs_refresh = result;
  } else {
    respond(rsp,
            "[!] Item (%s): Invalid subdomain '%.*s'\n",
            bar_item->name,
            (int)(dot - property.text),
            property.text);
  }
  return true;
}
