#include "popup.h"
#include "bar_item.h"
#include "bar_manager.h"

// Popup serialize/parse and cell setters, split out of popup.c so the
// layout/draw core stays readable. No behavior change.

static bool popup_set_blur_radius(struct popup* popup, uint32_t radius) {
  if (popup->blur_radius == radius) return false;
  popup->blur_radius = radius;
  window_set_blur_radius(&popup->window, radius);
  return true;
}

void popup_serialize(struct popup* popup, char* indent, FILE* rsp) {
  char align[32] = { 0 };
  switch (popup->align) {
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

  fprintf(rsp, "%s\"drawing\": \"%s\",\n"
               "%s\"horizontal\": \"%s\",\n"
               "%s\"height\": %d,\n"
               "%s\"cell_width\": %d,\n"
               "%s\"cell_padding\": %u,\n"
               "%s\"fill_row\": \"%s\",\n"
               "%s\"columns\": %u,\n"
               "%s\"blur_radius\": %u,\n"
               "%s\"y_offset\": %d,\n"
               "%s\"chin\": %d,\n"
               "%s\"align\": \"%s\",\n"
               "%s\"background\": {\n",
               indent, format_bool(popup->drawing),
               indent, format_bool(popup->horizontal),
               indent, popup->overrides_cell_size ? popup->cell_size : -1,
               indent, popup->overrides_cell_width ? (int)popup->cell_width : -1,
               indent, popup->cell_padding,
               indent, format_bool(popup->fill_row),
               indent, popup->columns,
               indent, popup->blur_radius,
               indent, popup->y_offset,
               indent, popup->chin,
               indent, align, indent                                      );

  char* deeper_indent = indent_deeper(indent);
  background_serialize(&popup->background, deeper_indent, rsp, true);

  fprintf(rsp, "\n%s},\n%s\"items\": [\n", indent, indent);
  for (int i = 0; i < popup->num_items; i++) {
    char* escaped_name = escape_string(popup->items[i]->name);
    fprintf(rsp, "%s\t \"%s\"", indent, escaped_name ? escaped_name : "(null)");
    free(escaped_name);
    if (i < popup->num_items - 1) fprintf(rsp, ",\n");
  }
  fprintf(rsp, "\n%s]", indent);
  free(deeper_indent);
}

static bool popup_set_yoffset(struct popup* popup, int y_offset) {
  if (popup->y_offset == y_offset) return false;
  popup->y_offset = y_offset;
  return true;
}

// Negative size/width is the serializer's "unset" sentinel (-1): clear the
// override flag instead of storing it as a huge unsigned value, so query
// output re-parses safely. The field keeps its last value; layout ignores it
// while the override flag is off.
static bool popup_set_cell_size(struct popup* popup, int size) {
  if (size < 0) {
    if (!popup->overrides_cell_size) return false;
    popup->overrides_cell_size = false;
    return true;
  }
  if (popup->cell_size == (uint32_t)size && popup->overrides_cell_size)
    return false;
  popup->overrides_cell_size = true;
  popup->cell_size = (uint32_t)size;
  return true;
}

static bool popup_set_cell_width(struct popup* popup, int width) {
  if (width < 0) {
    if (!popup->overrides_cell_width) return false;
    popup->overrides_cell_width = false;
    return true;
  }
  if (popup->cell_width == (uint32_t)width && popup->overrides_cell_width)
    return false;
  popup->overrides_cell_width = true;
  popup->cell_width = (uint32_t)width;
  return true;
}

// Unsigned fields clamp negatives to 0: a wrapped UINT_MAX is never a
// meaningful padding, column count or blur radius.
static bool popup_set_cell_padding(struct popup* popup, int padding) {
  if (padding < 0) padding = 0;
  if (popup->cell_padding == (uint32_t)padding) return false;
  popup->cell_padding = (uint32_t)padding;
  return true;
}

static bool popup_set_columns(struct popup* popup, int columns) {
  if (columns < 0) columns = 0;
  if (popup->columns == (uint32_t)columns) return false;
  popup->columns = (uint32_t)columns;
  return true;
}

static bool popup_set_topmost(struct popup* popup, bool topmost) {
  if (topmost == popup->topmost) return false;
  popup->topmost = topmost;
  popup->needs_ordering = true;
  return true;
}

bool popup_parse_sub_domain(struct popup* popup, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_YOFFSET)) {
    ANIMATE(popup_set_yoffset, popup, popup->y_offset, token_to_int(get_token(&message)));
  } else if (token_equals(property, PROPERTY_CHIN)) {
    // chin is added to an unsigned layout height, so a negative value would
    // wrap it; clamp at 0 (serialize prints the clamped value).
    int chin = token_to_int(get_token(&message));
    popup->chin = chin > 0 ? chin : 0;
    return true;
  } else if (token_equals(property, PROPERTY_DRAWING)) {
    return popup_set_drawing(popup,
                             evaluate_boolean_state(get_token(&message),
                             popup->drawing)                            );
  } else if (token_equals(property, PROPERTY_HORIZONTAL)) {
    popup->horizontal = evaluate_boolean_state(get_token(&message),
                                               popup->horizontal   );
    return true;
  } else if (token_equals(property, PROPERTY_ALIGN)) {
    struct token token = get_token(&message);
    // Full-token match only: serialize prints left/right/center/top/bottom
    // and anchor handling treats top/bottom via its generic else branch, so
    // both full words and legacy single chars l/r/c/t/b map explicitly.
    // First-char acceptance (bogus -> b) is gone.
    char align;
    if (token_equals(token, "left") || token_equals(token, "l")) {
      align = SLOT_LEFT;
    } else if (token_equals(token, "right") || token_equals(token, "r")) {
      align = SLOT_RIGHT;
    } else if (token_equals(token, "center") || token_equals(token, "c")) {
      align = SLOT_CENTER;
    } else if (token_equals(token, "top") || token_equals(token, "t")) {
      align = BAR_SIDE_TOP;
    } else if (token_equals(token, "bottom") || token_equals(token, "b")) {
      align = BAR_SIDE_BOTTOM;
    } else {
      return false;
    }
    if (popup->align == align) return false;
    popup->align = align;
    return true;
  } else if (token_equals(property, PROPERTY_HEIGHT)) {
    ANIMATE(popup_set_cell_size,
            popup,
            popup->cell_size,
            token_to_int(get_token(&message)));
  } else if (token_equals(property, PROPERTY_BLUR_RADIUS)) {
    int blur_radius = token_to_int(get_token(&message));
    if (blur_radius < 0) blur_radius = 0;
    ANIMATE(popup_set_blur_radius,
            popup,
            popup->blur_radius,
            blur_radius);
  } else if (token_equals(property, PROPERTY_CELL_WIDTH)) {
    ANIMATE(popup_set_cell_width,
            popup,
            popup->cell_width,
            token_to_int(get_token(&message)));
  } else if (token_equals(property, PROPERTY_CELL_PADDING)) {
    ANIMATE(popup_set_cell_padding,
            popup,
            popup->cell_padding,
            token_to_int(get_token(&message)));
  } else if (token_equals(property, PROPERTY_FILL_ROW)) {
    popup->fill_row = evaluate_boolean_state(get_token(&message),
                                             popup->fill_row     );
    return true;
  } else if (token_equals(property, PROPERTY_COLUMNS)) {
    ANIMATE(popup_set_columns,
            popup,
            popup->columns,
            token_to_int(get_token(&message)));
  } else if (token_equals(property, PROPERTY_TOPMOST)) {
    return popup_set_topmost(popup,
                             evaluate_boolean_state(get_token(&message),
                                                    popup->topmost      ));
  }
  else {
    struct key_value_pair key_value_pair = get_key_value_pair(property.text,
                                                              '.'           );
    if (key_value_pair.key && key_value_pair.value) {
      struct token subdom = { key_value_pair.key, strlen(key_value_pair.key) };
      struct token entry = {key_value_pair.value,strlen(key_value_pair.value)};
      if (token_equals(subdom, SUB_DOMAIN_BACKGROUND))
        return background_parse_sub_domain(&popup->background,
                                           rsp,
                                           entry,
                                           message            );
      else {
        respond(rsp, "[!] Popup: Invalid subdomain '%s'\n", subdom.text);
      }
    }
    else {
      respond(rsp, "[!] Popup: Invalid property '%s'\n", property.text);
    }
  }
  return needs_refresh;
}
