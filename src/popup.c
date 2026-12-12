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

static void popup_order_windows(struct popup* popup) {
  int level = popup->topmost
              ? (kCGPopUpMenuWindowLevel)
              : (kCGBackstopMenuLevel + 1);
  window_set_level(&popup->window, level);
  window_order(&popup->window, NULL, W_ABOVE);

  windows_order_items(&popup->window,
                      popup->items,
                      popup->num_items,
                      popup->adid,
                      level,
                      false);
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
    // Anchor and measured bounds are current; the host window frame only
    // updates at the end of the place pass, after nested anchoring here.
    anchor.x = host_popup->anchor.x;
    if (align == SLOT_LEFT) {
      anchor.x -= anchor_size.width;
    } else {
      anchor.x += host_popup->background.bounds.size.width;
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

static void popup_calculate_bounds_pass(struct popup* popup, struct bar* bar, bool place, int depth);

static void popup_anchor_nested_for_item(struct popup* popup, struct bar_item* bar_item, struct bar* bar, int depth) {
  if (popup->adid != bar->adid) return;
  // Place-pass recursion is depth-capped, so a corrupt host cycle cannot
  // overflow the stack even if one reaches the bounds pass.
  if (depth >= 64) return;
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

  popup_calculate_bounds_pass(&bar_item->popup, bar, false, depth + 1);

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
  // (each nesting level recurses once per drawing member, capped above).
  popup_calculate_bounds_pass(&bar_item->popup, bar, true, depth + 1);
}

struct popup_row {
  uint32_t first;
  uint32_t count;
  uint32_t width;
  uint32_t height;
};

static void popup_calculate_horizontal_bounds(struct popup* popup, struct bar* bar, uint32_t* y_inout, uint32_t* width_inout, bool place, int depth) {
  uint32_t y = *y_inout;
  uint32_t width = *width_inout;

  // Row-based horizontal layout: items flow left-to-right.
  // Row breaks triggered by: line_break=on per item, or columns=N auto-wrap.
  // cell_width overrides per-item width for uniform grid cells.
  bool has_columns = popup->columns > 0;
  bool has_cell_width = popup->overrides_cell_width && popup->cell_width > 0;
  bool has_image = popup->background.enabled
                   && popup->background.image.enabled;

  // One pass partitions the visible items into rows (the break rule lives
  // here only); the placement pass walks the stored rows.
  // Heap, not stack VLAs: num_items is user-created and unbounded.
  struct popup_row* rows = calloc(popup->num_items + 1, sizeof(struct popup_row));
  uint32_t* visible = malloc(sizeof(uint32_t) * (popup->num_items + 1));
  if (!rows || !visible) {
    free(rows);
    free(visible);
    return;
  }
  uint32_t row_count = 0;
  uint32_t visible_count = 0;
  bool first_visible = true;

  for (int j = 0; j < popup->num_items; j++) {
    struct bar_item* bar_item = popup->items[j];
    if (!bar_item->drawing) continue;
    if (bar_item->type == BAR_COMPONENT_GROUP) continue;

    bool row_break = false;
    if (!first_visible) {
      if (bar_item->line_break) row_break = true;
      else if (has_columns && rows[row_count].count >= popup->columns)
        row_break = true;
    }
    if (row_break) row_count++;
    first_visible = false;

    struct popup_row* row = &rows[row_count];
    if (row->count == 0) row->first = visible_count;
    visible[visible_count++] = (uint32_t)j;
    row->count++;

    uint32_t cell_height = max(bar_item_get_height(bar_item),
                               popup->cell_size              );

    uint32_t item_w = has_cell_width
                      ? popup->cell_width
                      : (bar_item->background.padding_right
                         + bar_item->background.padding_left
                         + bar_item_get_length(bar_item, false));

    if (row->count > 1) row->width += popup->cell_padding;
    row->width += item_w;

    if (cell_height > row->height) row->height = cell_height;
  }
  if (!first_visible) row_count++;

  if (has_image && row_count > 0) {
    uint32_t image_height = image_get_size(&popup->background.image).height;
    if (image_height > rows[0].height) rows[0].height = image_height;
  }

  uint32_t max_row_width = 0;
  for (uint32_t r = 0; r < row_count; r++) {
    if (rows[r].width > max_row_width) max_row_width = rows[r].width;
  }

  uint32_t content_width = max_row_width;
  uint32_t x_inset = popup->background.border_width;

  for (uint32_t r = 0; r < row_count; r++) {
    if (r > 0) y += rows[r - 1].height + popup->cell_padding;

    uint32_t x = x_inset;
    if (has_image) {
      int64_t centered = ((int64_t)width - (int64_t)rows[r].width) / 2;
      x = centered > 0 ? (uint32_t)centered : 0;
    }

    for (uint32_t k = 0; k < rows[r].count; k++) {
      if (k > 0) x += popup->cell_padding;

      struct bar_item* bar_item = popup->items[visible[rows[r].first + k]];
      uint32_t item_height = rows[r].height;
      uint32_t item_x = max((int)x + (has_cell_width ? 0
                            : bar_item->background.padding_left), 0);
      uint32_t item_y = item_height / 2;

      uint32_t n = rows[r].count;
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
        popup_anchor_nested_for_item(popup, bar_item, bar, depth);

      x += advance;
    }
  }

  if (row_count > 0) y += rows[row_count - 1].height;

  if (!has_image) {
    width = max_row_width + 2 * popup->background.border_width;
  }
  *y_inout = y;
  *width_inout = width;
  free(rows);
  free(visible);
}


static void popup_calculate_bounds_pass(struct popup* popup, struct bar* bar, bool place, int depth) {
  // chin insets the content from the top edge (de1dd3c intent: shift the
  // body down, leaving a seam under the anchored item); it is not extra
  // height appended at the bottom.
  uint32_t y = popup->background.border_width + popup->chin;
  uint32_t x = 0;
  uint32_t width = 0;

  if (popup->background.enabled
      && popup->background.image.enabled) {
    uint32_t image_width = image_get_size(&popup->background.image).width;
    width = image_width + 2*popup->background.border_width;
  }

  if (popup->horizontal) {
    popup_calculate_horizontal_bounds(popup, bar, &y, &width, place, depth);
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
        popup_anchor_nested_for_item(popup, bar_item, bar, depth);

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

    group_calculate_bounds_ex(bar_item->group, bar, item_y, !popup->horizontal, true);

    window_set_frame(bar_item_get_window(bar_item->group->members[0],
                                         popup->adid                 ),
                     bar_item->group->bounds                           );
  }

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
  popup_calculate_bounds_pass(popup, bar, false, 0);
}

void popup_calculate_bounds(struct popup* popup, struct bar* bar) {
  popup_calculate_bounds_pass(popup, bar, true, 0);
}

static void popup_create_window(struct popup* popup) {
  popup->drawing = true;

  if (popup == &g_bar_manager.default_item.popup) return;

  window_open(&popup->window,(CGRect){{popup->anchor.x, popup->anchor.y},
                                      {popup->background.bounds.size.width,
                                       popup->background.bounds.size.height}});

  if (popup->window.id) {
    window_disable_shadow(&popup->window);
    window_set_blur_radius(&popup->window, popup->blur_radius);
  }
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
  // Reject self-hosting and cycles: walking this popup's ancestor chain,
  // bar_item must not appear. The walk is bounded by the live item count
  // plus one, so a root ancestor at any real depth is still reached.
  struct bar_item* host = popup->host;
  for (int depth = 0; host && depth <= (int)g_bar_manager.bar_item_count; depth++) {
    if (host == bar_item) return;
    host = host->parent;
  }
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
  // A member that leaves keeps no parent link to this popup's host; stale
  // parents corrupt hover resolution and the target-adid walk.
  if (bar_item->parent == popup->host) bar_item->parent = NULL;
  if (popup->num_items == 1) {
    free(popup->items);
    popup->items = NULL;
    popup->num_items = 0;
    popup_close_window(popup);
    return;
  }

  uint32_t index = 0;
  while (index < popup->num_items && popup->items[index] != bar_item) index++;
  popup->items = bar_array_remove_at(popup->items,
                                       index,
                                       popup->num_items,
                                       sizeof(struct bar_item*));
  popup->num_items--;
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
    // target_adid is set on hover/click and survives display changes that
    // destroy its bar; a dead target would never be redrawn or closed again.
    if (current->target_adid > 0
        && bar_manager_find_bar_by_adid(&g_bar_manager, current->target_adid)) {
      return current->target_adid;
    }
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

  if (!window_apply_frame(&popup->window, false) && !popup->host->needs_update
      && !popup->needs_ordering)
    return;

  window_assign_mouse_tracking_area(&popup->window, popup->window.frame);

  if (popup->window.surface && popup->window.surface->context) {
    CGContextClearRect(popup->window.surface->context, popup->background.bounds);

    bool shadow = popup->background.shadow.enabled;
    popup->background.shadow.enabled = false;
    background_draw(&popup->background, popup->window.surface->context);
    popup->background.shadow.enabled = shadow;

    CGContextFlush(popup->window.surface->context);
  }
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
  // Snapshot first: removing a member compacts items and shifts later
  // members into consumed slots, so index iteration would skip them and
  // leave the skipped member's parent pointing at this freed popup.
  uint32_t count = popup->num_items;
  struct bar_item** members = NULL;
  if (count > 0) {
    members = malloc(sizeof(struct bar_item*) * count);
    if (members) memcpy(members, popup->items, sizeof(struct bar_item*) * count);
  }
  if (members) {
    for (uint32_t i = 0; i < count; i++) {
      if (members[i]) bar_manager_remove_item(&g_bar_manager, members[i]);
    }
    free(members);
  } else {
    while (popup->num_items > 0) {
      bar_manager_remove_item(&g_bar_manager, popup->items[0]);
    }
  }
  if (popup->items) free(popup->items);
  background_destroy(&popup->background);
  popup_close_window(popup);
}
