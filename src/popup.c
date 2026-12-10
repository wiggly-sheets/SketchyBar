#include "popup.h"
#include "bar_item.h"
#include "bar_manager.h"
#include "bar.h"
#include "animation.h"
#include "display.h"

void popup_init(struct popup* popup, struct bar_item* host) {
  popup->drawing = false;
  popup->horizontal = false;
  popup->mouse_over = false;
  popup->overrides_cell_size = false;
  popup->needs_ordering = false;
  popup->anchor = (CGPoint){0, 0};
  popup->y_offset = 0;
  popup->chin = 0;
  popup->adid = 0;
  popup->target_adid = 0;
  popup->align = SLOT_LEFT;
  popup->blur_radius = 0;
  popup->topmost = true;
  
  popup->num_items = 0;
  popup->cell_size = 30;
  popup->cell_width = 0;
  popup->cell_padding = 0;
  popup->columns = 0;
  popup->overrides_cell_width = false;
  popup->fill_row = false;
  popup->items = NULL;
  popup->host = host;
  background_init(&popup->background);
  window_init(&popup->window);
  color_set_hex(&popup->background.border_color, 0xffff0000);
  color_set_hex(&popup->background.color, 0x44000000);
}

static CGRect popup_get_frame(struct popup* popup) {
  return (CGRect){{popup->anchor.x, popup->anchor.y},
                  {popup->background.bounds.size.width,
                   popup->background.bounds.size.height}};
}

static bool popup_set_blur_radius(struct popup* popup, uint32_t radius) {
  if (popup->blur_radius == radius) return false;
  popup->blur_radius = radius;
  window_set_blur_radius(&popup->window, radius);
  return true;
}

static void popup_order_windows(struct popup* popup) {
  int level = popup->topmost
              ? (kCGPopUpMenuWindowLevel)
              : (kCGBackstopMenuLevel + 1);
  window_set_level(&popup->window, level);
  window_order(&popup->window, NULL, W_ABOVE);

  struct window* previous_window = NULL;
  struct window* first_window = NULL;
  struct window* chain[popup->num_items + 1];
  struct window* items[popup->num_items + 1];
  int group_count = 0, item_count = 0;
  for (int i = 0; i < popup->num_items; i++) {
    struct bar_item* bar_item = popup->items[i];

    struct window* window = bar_item_peek_window(bar_item, popup->adid);
    if (!window) continue;
    window_set_level(window, level);
    if (!first_window) first_window = window;

    if (bar_item->type == BAR_COMPONENT_GROUP) {
      chain[group_count++] = window;
      if (first_window)
        window_order(window, first_window, W_BELOW);
      else
        window_order(window, &popup->window, W_ABOVE);
      continue;
    }

    items[item_count++] = window;
    if (previous_window) window_order(window, previous_window, W_ABOVE);
    else window_order(window, &popup->window, W_ABOVE);

    previous_window = window;
  }

  // Brackets sit between the popup background and the items.
  memcpy(chain + group_count, items, sizeof(struct window*) * item_count);
  windows_set_order_chain(&popup->window, chain, group_count + item_count);
}

// One anchor computation for bar-item popups, nested popups, and tooltips:
// align places the anchored window along the host item, the bar side places
// it across the strip, and the result is always clamped inside the display.
// Pure math: callers own the single cell_size assignment before bounds
// calculation (bar.c wrapper axis-based, nested wrapper height), because
// bounds must be sized before anchor_size is known here.
CGPoint popup_anchor_for_item(struct bar_item* item, CGRect host_frame, const struct bar_geometry* geometry, CGRect display_bounds, CGSize anchor_size, char align) {

  CGPoint anchor = host_frame.origin;
  struct popup* host_popup = NULL;
  if (item && item->position == SLOT_POPUP && item->parent)
    host_popup = &item->parent->popup;

  if (host_popup && !host_popup->horizontal) {
    anchor.x = host_popup->window.origin.x;
    if (align == SLOT_LEFT) {
      anchor.x -= anchor_size.width;
    } else {
      anchor.x += host_popup->window.frame.size.width;
    }
    anchor.y -= host_popup->background.border_width;
  } else if (geometry->vertical) {
    if (align == SLOT_CENTER) {
      anchor.y += (host_frame.size.height - anchor_size.height) / 2;
    } else if (align == SLOT_LEFT) {
      anchor.y -= item ? item->background.padding_left : 0;
    } else {
      anchor.y += host_frame.size.height - anchor_size.height;
    }
    anchor.x += (geometry->side == BAR_SIDE_RIGHT
                 ? -anchor_size.width
                 : host_frame.size.width);
  } else {
    if (align == SLOT_CENTER) {
      anchor.x += (host_frame.size.width - anchor_size.width) / 2;
    } else if (align == SLOT_LEFT) {
      anchor.x -= item ? item->background.padding_left : 0;
    } else {
      anchor.x += host_frame.size.width - anchor_size.width;
    }
    anchor.y += (geometry->side == BAR_SIDE_BOTTOM
                 ? -anchor_size.height
                 : host_frame.size.height);
  }

  if (!CGRectIsNull(display_bounds)) {
    if (anchor.y + anchor_size.height > CGRectGetMaxY(display_bounds))
      anchor.y = CGRectGetMaxY(display_bounds) - anchor_size.height;
    if (anchor.y < display_bounds.origin.y) anchor.y = display_bounds.origin.y;
    if (anchor.x + anchor_size.width > CGRectGetMaxX(display_bounds))
      anchor.x = CGRectGetMaxX(display_bounds) - anchor_size.width;
    if (anchor.x < display_bounds.origin.x) anchor.x = display_bounds.origin.x;
  }
  return anchor;
}

static void popup_anchor_nested_for_item(struct popup* popup, struct bar_item* bar_item, struct bar* bar) {
  if (popup->adid != bar->adid) return;
  struct window* window = bar_item_get_window(bar_item, popup->adid);
  if (!window) return;

  struct bar_geometry geometry = bar_manager_resolve_geometry(&g_bar_manager, bar);
  // Nested popup cell_size is a minimum row height, so HEAD
  // popup_calculate_popup_anchor_for_bar_item (git show HEAD:src/popup.c:96)
  // always used window height here. The axis-based width cell size belongs
  // only to the bar-item popup path in bar.c (HEAD bar.c:44-50).
  CGFloat cell_size = window->frame.size.height;
  if (!bar_item->popup.overrides_cell_size)
    bar_item->popup.cell_size = (uint32_t)cell_size;

  popup_measure_bounds(&bar_item->popup, bar);

  CGRect host_frame = { window->origin, window->frame.size };
  CGPoint anchor = popup_anchor_for_item(bar_item,
                                         host_frame,
                                         &geometry,
                                         display_bounds(bar->did),
                                         bar_item->popup.background.bounds.size,
                                         bar_item->popup.align                  );
  popup_set_anchor(&bar_item->popup, anchor, popup->adid);
  // Re-bounds after anchoring, symmetric with the bar popup path in bar.c:
  // member frames above used the pre-anchor origin. Terminates at leaves
  // (each nesting level recurses once per drawing member).
  popup_calculate_bounds(&bar_item->popup, bar);
}

static void popup_calculate_horizontal_bounds(struct popup* popup, struct bar* bar, uint32_t* y_inout, uint32_t* width_inout, bool place) {
  uint32_t y = *y_inout;
  uint32_t width = *width_inout;

  // Row-based horizontal layout: items flow left-to-right.
  // Row breaks triggered by: line_break=on per item, or columns=N auto-wrap.
  // cell_width overrides per-item width for uniform grid cells.
  bool has_columns = popup->columns > 0;
  bool has_cell_width = popup->overrides_cell_width && popup->cell_width > 0;
  bool has_image = popup->background.enabled
                   && popup->background.image.enabled;

  // First pass: partition items into rows and store each item's row, so the
  // positioning pass below never recomputes the row-break rule.
  uint32_t row_widths[popup->num_items + 1];
  uint32_t row_heights[popup->num_items + 1];
  uint32_t row_item_counts[popup->num_items + 1];
  uint32_t item_rows[popup->num_items + 1];
  memset(row_widths, 0, sizeof(row_widths));
  memset(row_heights, 0, sizeof(row_heights));
  memset(row_item_counts, 0, sizeof(row_item_counts));
  memset(item_rows, 0, sizeof(item_rows));
  uint32_t row_count = 0;
  bool first_visible = true;

  for (int j = 0; j < popup->num_items; j++) {
    struct bar_item* bar_item = popup->items[j];
    if (!bar_item->drawing) continue;
    if (bar_item->type == BAR_COMPONENT_GROUP) continue;

    bool row_break = false;
    if (!first_visible) {
      if (bar_item->line_break) row_break = true;
      else if (has_columns && row_item_counts[row_count] >= popup->columns)
        row_break = true;
    }
    if (row_break) row_count++;
    first_visible = false;
    item_rows[j] = row_count;

    uint32_t cell_height = max(bar_item_get_height(bar_item),
                               popup->cell_size              );

    uint32_t item_w = has_cell_width
                      ? popup->cell_width
                      : (bar_item->background.padding_right
                         + bar_item->background.padding_left
                         + bar_item_get_length(bar_item, false));

    if (row_item_counts[row_count] > 0)
      row_widths[row_count] += popup->cell_padding;

    row_widths[row_count] += item_w;
    row_item_counts[row_count]++;

    if (cell_height > row_heights[row_count])
      row_heights[row_count] = cell_height;
  }
  if (!first_visible) row_count++;

  if (has_image && row_count > 0) {
    uint32_t image_height = image_get_size(&popup->background.image).height;
    if (image_height > row_heights[0]) row_heights[0] = image_height;
  }

  uint32_t max_row_width = 0;
  for (uint32_t r = 0; r < row_count; r++) {
    if (row_widths[r] > max_row_width) max_row_width = row_widths[r];
  }

  uint32_t content_width = max_row_width;

  // Second pass: position items row by row using the stored rows.
  uint32_t current_row = 0;
  uint32_t col_in_row = 0;
  first_visible = true;
  uint32_t x_inset = popup->background.border_width;
  uint32_t x = x_inset;

  if (has_image && row_count > 0) {
    int64_t centered = ((int64_t)width - (int64_t)row_widths[0]) / 2;
    x = centered > 0 ? (uint32_t)centered : 0;
  }

  for (int j = 0; j < popup->num_items; j++) {
    struct bar_item* bar_item = popup->items[j];
    if (!bar_item->drawing) continue;
    if (bar_item->type == BAR_COMPONENT_GROUP) continue;

    uint32_t row = item_rows[j];
    if (row != current_row) {
      y += row_heights[current_row] + popup->cell_padding;
      current_row = row;
      col_in_row = 0;
      x = x_inset;
      if (has_image) {
        int64_t centered = ((int64_t)width - (int64_t)row_widths[current_row]) / 2;
        x = centered > 0 ? (uint32_t)centered : 0;
      }
    } else if (!first_visible && col_in_row > 0) {
      x += popup->cell_padding;
    }
    first_visible = false;

    uint32_t n = row_item_counts[current_row];
    uint32_t row_cell_width = 0;
    if (has_cell_width && n > 0) {
      if (popup->fill_row) {
        int64_t filled = (int64_t)content_width
                         - (int64_t)(n - 1) * (int64_t)popup->cell_padding;
        row_cell_width = filled > 0 ? (uint32_t)(filled / (int64_t)n) : 0;
      } else {
        row_cell_width = popup->cell_width;
      }
    }

    uint32_t item_height = row_heights[current_row];
    uint32_t item_x = max((int)x + (has_cell_width ? 0
                          : bar_item->background.padding_left), 0);
    uint32_t item_y = item_height / 2;

    // Grid basis is row_cell_width whenever set, const or not (-1: no
    // override, item const applies); intentional delta vs HEAD for the
    // cell_width+const combo, grid coherence wins. No item mutation.
    CGFloat width_override = -1;
    if (row_cell_width > 0)
      width_override = (CGFloat)row_cell_width;
    else if (bar_item->has_const_width)
      width_override = (CGFloat)bar_item->custom_width;

    bar_item_calculate_bounds_with_override(bar_item,
                                            (CGFloat)item_height,
                                            0,
                                            (CGFloat)item_y,
                                            width_override       );

    uint32_t display_width = row_cell_width > 0
                             ? row_cell_width
                             : bar_item_get_length(bar_item, true);

    uint32_t advance = row_cell_width > 0
                       ? row_cell_width
                       : (bar_item->background.padding_right
                          + bar_item->background.padding_left
                          + bar_item_get_length(bar_item, false));

    if (place && popup->adid > 0) {
      CGRect frame = {{popup->anchor.x + item_x,
                       popup->anchor.y + y},
                      {display_width,
                       item_height             }  };

      window_set_frame(bar_item_get_window(bar_item, popup->adid), frame);
    }

    if (place && bar_item->popup.drawing)
      popup_anchor_nested_for_item(popup, bar_item, bar);

    x += advance;
    col_in_row++;
  }

  if (row_count > 0) y += row_heights[current_row];

  if (!has_image) {
    width = max_row_width + 2 * popup->background.border_width;
  }
  *y_inout = y;
  *width_inout = width;
}

static void popup_calculate_bounds_pass(struct popup* popup, struct bar* bar, bool place) {
  uint32_t y = popup->background.border_width;
  uint32_t x = 0;
  uint32_t width = 0;

  if (popup->background.enabled
      && popup->background.image.enabled) {
    uint32_t image_width = image_get_size(&popup->background.image).width;
    width = image_width + 2*popup->background.border_width;
  }

  if (popup->horizontal) {
    popup_calculate_horizontal_bounds(popup, bar, &y, &width, place);
  } else {
    // Vertical layout (unchanged)
    for (int j = 0; j < popup->num_items; j++) {
      struct bar_item* bar_item = popup->items[j];
      if (!bar_item->drawing) continue;
      if (bar_item->type == BAR_COMPONENT_GROUP) continue;

      uint32_t cell_height = max(bar_item_get_height(bar_item),
                                 popup->cell_size              );

      uint32_t item_x = max((int)x + bar_item->background.padding_left, 0);
      uint32_t item_height = cell_height;
      uint32_t item_y = item_height / 2;

      uint32_t item_width = bar_item->background.padding_right
                            + bar_item->background.padding_left
                            + bar_item_calculate_bounds(bar_item,
                                                        (CGFloat)item_height,
                                                        0,
                                                        (CGFloat)item_y      );

      uint32_t bar_item_display_length = bar_item_get_length(bar_item, true);
      if (place && popup->adid > 0) {
        CGRect frame = {{popup->anchor.x + item_x,
                         popup->anchor.y + y},
                        {bar_item_display_length,
                         item_height             }  };

        window_set_frame(bar_item_get_window(bar_item, popup->adid), frame);
      }

      if (place && bar_item->popup.drawing)
        popup_anchor_nested_for_item(popup, bar_item, bar);

      if (item_width > width) width = item_width;
      y += cell_height;
    }

    if (!popup->background.enabled || !popup->background.image.enabled) {
      width += popup->background.border_width;
    }
  }

  // Groups (brackets) — compute bounds for group background items. Place
  // only: group bounds feed window frames, never the popup size.
  for (int j = 0; place && j < popup->num_items; j++) {
    if (popup->adid <= 0) break;
    struct bar_item* bar_item = popup->items[j];
    if (!bar_item->drawing) continue;
    if (bar_item->type != BAR_COMPONENT_GROUP) continue;

    uint32_t cell_height = popup->cell_size;
    if (bar_item->group->num_members > 2) {
      cell_height = max(bar_item_get_height(bar_item->group->members[1]),
                        popup->cell_size                                 );
    }

    uint32_t item_height = cell_height;
    uint32_t item_y = item_height / 2;

    group_calculate_bounds(bar_item->group, bar, item_y, !popup->horizontal);

    window_set_frame(bar_item_get_window(bar_item->group->members[0],
                                         popup->adid                 ),
                     bar_item->group->bounds                           );
  }

  y += popup->chin;
  y += popup->background.border_width;

  popup->background.bounds.size.width = width;
  popup->background.bounds.size.height = y;

  image_calculate_bounds(&popup->background.image,
                         popup->background.border_width,
                         popup->background.border_width
                         + popup->background.image.bounds.size.height / 2);

  if (place && popup->adid > 0)
    window_set_frame(&popup->window, popup_get_frame(popup));
}

// Pure measure: sizes only (background bounds), no window writes and no
// nested anchor recursion. Pair with popup_calculate_bounds after anchoring.
void popup_measure_bounds(struct popup* popup, struct bar* bar) {
  popup_calculate_bounds_pass(popup, bar, false);
}

void popup_calculate_bounds(struct popup* popup, struct bar* bar) {
  popup_calculate_bounds_pass(popup, bar, true);
}

static void popup_create_window(struct popup* popup) {
  popup->drawing = true;

  if (popup == &g_bar_manager.default_item.popup) return;

  window_open(&popup->window,(CGRect){{popup->anchor.x, popup->anchor.y},
                                      {popup->background.bounds.size.width,
                                       popup->background.bounds.size.height}});

  window_disable_shadow(&popup->window);
  window_set_blur_radius(&popup->window, popup->blur_radius);
  popup->needs_ordering = true;
}

static void popup_close_window(struct popup* popup) {
  if (popup == &g_bar_manager.default_item.popup) return;
  window_close(&popup->window);
}

static bool popup_contains_item(struct popup* popup, struct bar_item* bar_item) {
  for (int i = 0; i < popup->num_items; i++) {
    if (popup->items[i] == bar_item) return true;
  }
  return false;
}

void popup_add_item(struct popup* popup, struct bar_item* bar_item) {
  if (popup_contains_item(popup, bar_item)) return;
  // A popup cannot host itself: that is the cycle popup_get_target_adid's
  // depth bound would otherwise have to absorb.
  if (bar_item == popup->host) return;
  if (bar_item->parent) {
    popup_remove_item(&bar_item->parent->popup, bar_item);
  }
  popup->num_items++;
  popup->items = realloc(popup->items,
                         sizeof(struct bar_item*)*popup->num_items);
  popup->items[popup->num_items - 1] = bar_item;
  bar_item->parent = popup->host;
  popup->needs_ordering = true;
  if (popup->num_items == 1){
    popup_draw(popup);
  }
}

void popup_remove_item(struct popup* popup, struct bar_item* bar_item) {
  if (popup->num_items == 0 || !popup_contains_item(popup, bar_item))
    return;
  else if (popup->num_items == 1) {
    free(popup->items);
    popup->items = NULL;
    popup->num_items = 0;
    popup_close_window(popup);
    return;
  }

  struct bar_item* tmp[popup->num_items - 1];
  int count = 0;
  for (int i = 0; i < popup->num_items; i++) {
    if (popup->items[i] == bar_item) continue;
    tmp[count++] = popup->items[i];
  }
  popup->num_items--;
  popup->items = realloc(popup->items,
                         sizeof(struct bar_item*)*popup->num_items);
  memcpy(popup->items, tmp, sizeof(struct bar_item*)*popup->num_items);
  // The ordering chain ran through the removed item's windows.
  popup->needs_ordering = true;
}

void popup_set_anchor(struct popup* popup, CGPoint anchor, uint32_t adid) {
  popup->anchor = anchor;
  popup->anchor.y += popup->y_offset;

  if ((popup->adid != adid)) {
    popup->needs_ordering = true;
    for (int i = 0; i < popup->num_items; i++) {
      bar_item_needs_update(popup->items[i]);
    }
  }

  popup->adid = adid;
}

void popup_set_target_adid(struct popup* popup, uint32_t adid) {
  if (popup->target_adid == adid) return;

  popup->target_adid = adid;
  if (!popup->drawing) return;

  popup->needs_ordering = true;
  if (popup->host) bar_item_needs_update(popup->host);

  for (int i = 0; i < popup->num_items; i++) {
    bar_item_needs_update(popup->items[i]);
  }
}

uint32_t popup_get_target_adid(struct popup* popup) {
  // Iterative with a depth bound: a cyclic host chain must not recurse away
  // the stack. Same result as the old recursion for chains under the bound.
  struct popup* current = popup;
  for (int depth = 0; current && depth < 64; depth++) {
    if (current->target_adid > 0) return current->target_adid;
    if (!current->host || !current->host->parent) break;
    current = &current->host->parent->popup;
  }

  return g_bar_manager.active_adid;
}

void popup_clear_pointers(struct popup* popup) {
  popup->items = NULL;
  popup->num_items = 0;
  popup->host = NULL;
  popup->target_adid = 0;
  // Nulls clips/image pointers only (no free): required before inherit
  // copies a fresh background over this popup (R5 dependency).
  background_clear_pointers(&popup->background);
  window_clear(&popup->window);
}

bool popup_set_drawing(struct popup* popup, bool drawing) {
  if (popup->drawing == drawing) return false;
  if (!drawing) {
    popup_close_window(popup);
    popup->adid = 0;
    popup->target_adid = 0;
  }
  popup->drawing = drawing;
  return true;
}

void popup_draw(struct popup* popup) {
  if (!popup->drawing || popup->adid < 1 || popup->num_items == 0) return;

  windows_freeze();
  if (!popup->window.id) popup_create_window(popup);

  if (!window_apply_frame(&popup->window, false) && !popup->host->needs_update)
    return;

  CGContextClearRect(popup->window.surface->context, popup->background.bounds);

  window_assign_mouse_tracking_area(&popup->window, popup->window.frame);

  bool shadow = popup->background.shadow.enabled;
  popup->background.shadow.enabled = false;
  background_draw(&popup->background, popup->window.surface->context);
  popup->background.shadow.enabled = shadow;

  CGContextFlush(popup->window.surface->context);
  window_flush(&popup->window);

  if (popup->needs_ordering) {
    popup_order_windows(popup);
    popup->needs_ordering = false;
  }
}

void popup_change_space(struct popup* popup, uint64_t dsid, uint32_t adid) {
  for (int i = 0; i < popup->num_items; i++) {
    struct bar_item* bar_item = popup->items[i];
    bar_item_change_space(bar_item, dsid, adid);
  }

  if (popup->drawing) {
    window_send_to_space(&popup->window, dsid);
  }
}

void popup_destroy(struct popup* popup) {
  for (int i = 0; i < popup->num_items; i++) {
    bar_manager_remove_item(&g_bar_manager, popup->items[i]);
  }
  if (popup->items) free(popup->items);
  background_destroy(&popup->background);
  popup_close_window(popup);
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
