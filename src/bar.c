#include "bar.h"
#include "bar_manager.h"
#include "event.h"
#include "display.h"
#include "misc/helpers.h"
#include "window.h"

#include <math.h>

extern int workspace_display_notch_height(uint32_t did);
extern int display_nsscreen_bottom_inset(uint32_t did);

bool bar_draws_item(struct bar* bar, struct bar_item* bar_item) {
    if (!bar_item->drawing || !bar->shown || bar->hidden) return false;

    if (((bar_item->associated_display > 0
          && (!(bar_item->associated_display & (1 << bar->adid))))
        || (bar_item->associated_to_active_display
            && (bar->adid != g_bar_manager.active_adid)))
        && !bar_item->ignore_association)
      return false;

    if (bar_item->associated_space > 0
        && (!(bar_item->associated_space & (1 << bar->sid))
            && !bar_item->ignore_association)
        && (bar_item->type != BAR_COMPONENT_SPACE)        )
      return false;

    if (bar_item->position == POSITION_POPUP
        && (!bar_item->parent
            || !bar_item->parent->popup.drawing
            || (bar->adid
                != popup_get_target_adid(&bar_item->parent->popup))))
      return false;

    return true;
}

static void bar_calculate_popup_anchor_for_bar_item(struct bar* bar, struct bar_item* bar_item) {
  if (bar->adid != popup_get_target_adid(&bar_item->popup)) return;
  struct window* window = bar_item_get_window(bar_item, bar->adid);

  if (!bar_item->popup.overrides_cell_size) {
    if (g_bar_manager.position == POSITION_LEFT
        || g_bar_manager.position == POSITION_RIGHT) {
      bar_item->popup.cell_size = window->frame.size.width;
    } else {
      bar_item->popup.cell_size = window->frame.size.height;
    }
  }

  popup_calculate_bounds(&bar_item->popup, bar);

  CGPoint anchor = window->origin;

  if (g_bar_manager.position == POSITION_LEFT
      || g_bar_manager.position == POSITION_RIGHT) {
    if (bar_item->popup.align == POSITION_CENTER) {
      anchor.y += (window->frame.size.height
                   - bar_item->popup.background.bounds.size.height) / 2;
    } else if (bar_item->popup.align == POSITION_LEFT) {
      anchor.y -= bar_item->background.padding_left;
    } else {
      anchor.y += window->frame.size.height
                  - bar_item->popup.background.bounds.size.height;
    }
    anchor.x += (g_bar_manager.position == POSITION_RIGHT
                ? (- bar_item->popup.background.bounds.size.width)
                : window->frame.size.width);
  } else {
    if (bar_item->popup.align == POSITION_CENTER) {
      anchor.x += (window->frame.size.width
                   - bar_item->popup.background.bounds.size.width) / 2;
    } else if (bar_item->popup.align == POSITION_LEFT) {
      anchor.x -= bar_item->background.padding_left;
    } else {
      anchor.x += window->frame.size.width
                  - bar_item->popup.background.bounds.size.width;
    }
    anchor.y += (g_bar_manager.position == POSITION_BOTTOM
                ? (- bar_item->popup.background.bounds.size.height)
                : window->frame.size.height);
  }
  // A tall or wide popup would otherwise run past the display edge and be
  // unreachable, so keep the whole popup inside the bar's display.
  CGRect display = display_bounds(bar->did);
  CGFloat popup_width = bar_item->popup.background.bounds.size.width;
  CGFloat popup_height = bar_item->popup.background.bounds.size.height;

  if (anchor.y + popup_height > CGRectGetMaxY(display))
    anchor.y = CGRectGetMaxY(display) - popup_height;
  if (anchor.y < display.origin.y) anchor.y = display.origin.y;

  if (anchor.x + popup_width > CGRectGetMaxX(display))
    anchor.x = CGRectGetMaxX(display) - popup_width;
  if (anchor.x < display.origin.x) anchor.x = display.origin.x;

  popup_set_anchor(&bar_item->popup, anchor, bar->adid);
  popup_calculate_bounds(&bar_item->popup, bar);
}

// macOS 27 moved the menu bar into MenuBarAgent, which keeps a transparent
// window at kCGStatusWindowLevel over the whole menu bar strip while the menu
// bar is auto-hidden. A click on it reveals the menu bar instead of reaching
// a window below it, so a bar in that strip never sees its clicks. The reveal
// itself runs through an event tap and is not blocked by windows above the
// strip. While the menu bar is hidden on the space of a top bar, lift the bar
// above that window; once the menu bar is revealed, fall back to the
// configured level so the menu bar and its status items stay usable above
// the bar.
static uint32_t bar_window_level(struct bar* bar) {
  uint32_t level = bar_manager_window_level(&g_bar_manager, bar);
  if (__builtin_available(macOS 27.0, *)) {
    if (g_bar_manager.position == POSITION_TOP
        && (int32_t)level <= kCGStatusWindowLevel
        && !SLSIsMenuBarVisibleOnSpace(g_connection, bar->dsid)) {
      level = kCGStatusWindowLevel + 1;
    }
  }
  return level;
}

void bar_order_item_windows(struct bar* bar) {
  if (bar->sid < 1 || bar->adid < 1 || !bar->shown) return;
  uint32_t level = bar_window_level(bar);
  bar->window_level = level;
  window_set_level(&bar->window, level);
  window_order(&bar->window, NULL, W_ABOVE);

  struct window* previous_window = NULL;
  struct window* first_window = NULL;
  struct window* chain[g_bar_manager.bar_item_count + 1];
  struct window* items[g_bar_manager.bar_item_count + 1];
  int group_count = 0, item_count = 0;
  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];
    if (bar_item->position == POSITION_POPUP) continue;

    struct window* window = bar_item_peek_window(bar_item, bar->adid);
    if (!window) continue;
    window_set_level(window, level);

    if (!first_window) first_window = window;

    if (bar_item->type == BAR_COMPONENT_GROUP) {
      chain[group_count++] = window;
      if (first_window)
        window_order(window, first_window, W_BELOW);
      else
        window_order(window, &bar->window, W_ABOVE);
      continue;
    }

    items[item_count++] = window;
    if (previous_window) window_order(window, previous_window, W_ABOVE);
    else window_order(window, &bar->window, W_ABOVE);

    previous_window = window;
  }

  // Brackets sit between the bar and the items.
  memcpy(chain + group_count, items, sizeof(struct window*) * item_count);
  windows_set_order_chain(&bar->window, chain, group_count + item_count);
}

// Ordering brings the bar to the front of its level, which would push it over
// other windows at that level every time the menu bar moves. Only reorder when
// the level itself has to change.
void bar_update_window_level(struct bar* bar) {
  if (bar_window_level(bar) != bar->window_level) bar_order_item_windows(bar);
}

static void bar_check_for_clip_updates(struct bar* bar) {
  if (!g_bar_manager.bar_needs_update) {
    for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
      struct bar_item* bar_item = g_bar_manager.bar_items[i];
      struct window* window = bar_item_peek_window(bar_item, bar->adid);

      bool clips_bar = bar_item_clips_bar(bar_item, bar);
      if (!clips_bar || (!bar_draws_item(bar, bar_item))) {

        if (clips_bar && window && !CGPointEqualToPoint(window->origin, g_nirvana)) {
          g_bar_manager.bar_needs_update = true;
          break;
        }

        continue;
      }

      if (!window) continue;

      g_bar_manager.bar_needs_update
                       |= window->needs_move
                          || window->needs_resize
                          || bar_item_clip_needs_update_for_bar(bar_item, bar);

      if (g_bar_manager.bar_needs_update) break;
    }
  }
}

void bar_draw(struct bar* bar, bool forced) {
  if (bar->sid < 1 || bar->adid < 1) return;

  if (g_bar_manager.might_need_clipping)
    bar_check_for_clip_updates(bar);

  if (g_bar_manager.bar_needs_update) {
    struct background background = g_bar_manager.background;
    background.bounds = bar->window.frame;
    background.bounds.origin.y -= background.y_offset;
    background.shadow.enabled = false;
    background.enabled = true;
    CGContextClearRect(bar->window.surface->context, bar->window.frame);
    background_draw(&background, bar->window.surface->context);
  }

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];
    struct window* window = bar_item_peek_window(bar_item, bar->adid);

    if (!bar_draws_item(bar, bar_item)){
      if (window && !CGPointEqualToPoint(window->origin, g_nirvana)) {
        window_move(window, g_nirvana);
      }

      bar_item_remove_associated_bar(bar_item, bar->adid);
      continue;
    }

    if (!window) window = bar_item_get_window(bar_item, bar->adid);
    if (!window) continue;

    bar_item_append_associated_bar(bar_item, bar->adid);

    if (bar_item->popup.drawing
        && bar->adid == popup_get_target_adid(&bar_item->popup))
      popup_draw(&bar_item->popup);

    if (g_bar_manager.bar_needs_update) {
      // background_clip_bar erases along the axis the bar runs on, so a side
      // bar needs the vertical distance from the bar window instead.
      bool vertical = g_bar_manager.position == POSITION_LEFT
                      || g_bar_manager.position == POSITION_RIGHT;
      bar_item_clip_bar(bar_item,
                        vertical ? window->origin.y - bar->window.origin.y
                                 : window->origin.x - bar->window.origin.x,
                        bar                                     );
    }

    bool resized = window_apply_frame(window, forced);
    if (!resized && !bar_item->needs_update) continue;

    // Every item window tracks the mouse, not only subscribed ones: these
    // windows cover the bar window, so the global mouse state can only be
    // resolved from their entered and exited events.
    window_assign_mouse_tracking_area(window, window->frame);

    CGContextRef item_context = window->surface->context;
    CGContextClearRect(item_context, window->frame);

    if ((g_bar_manager.position == POSITION_LEFT
         || g_bar_manager.position == POSITION_RIGHT)
        && g_bar_manager.label_rotation != 0) {
      // The item is laid out unrotated and then turned around its own centre,
      // so a label runs along the strip instead of across it.
      double length = bar_item_get_length(bar_item, true);
      double height = bar_item_get_height(bar_item);
      double thickness = g_bar_manager.background.bounds.size.height
                         - g_bar_manager.background.padding_left
                         - g_bar_manager.background.padding_right;
      double origin_x = max(thickness - height, 0.) / 2.
                        + g_bar_manager.background.padding_left;

      CGContextSaveGState(item_context);
      CGContextTranslateCTM(item_context, window->frame.size.width / 2.,
                                          window->frame.size.height / 2.);
      CGContextRotateCTM(item_context,
                         g_bar_manager.label_rotation * M_PI / 180.);
      CGContextTranslateCTM(item_context, -(origin_x + length / 2.),
                                          -height / 2.);
      bar_item_draw(bar_item, item_context);
      CGContextRestoreGState(item_context);
    }
    else {
      bar_item_draw(bar_item, item_context);
    }

    CGContextFlush(item_context);
    if (!resized) window_flush(window);
  }

  if (g_bar_manager.bar_needs_update) {
    CGContextFlush(bar->window.surface->context);
    window_flush(&bar->window);
  }
}

static void bar_calculate_bounds_top_bottom(struct bar* bar) {
  bool has_notch = workspace_display_notch_height(bar->did) > 0;
  uint32_t notch_width = has_notch ? g_bar_manager.notch_width : 0;

  uint32_t center_length = bar_manager_length_for_bar_side(&g_bar_manager,
                                                           bar,
                                                           POSITION_CENTER);

  int64_t bar_left_first_item_x = max(g_bar_manager.background.padding_left,
                                       0                                     );

  int64_t bar_right_first_item_x = bar->window.frame.size.width
                                   -max(g_bar_manager.background.padding_right,
                                          0                                  );

  int64_t bar_center_first_item_x = (bar->window.frame.size.width
                                      - center_length) / 2;

  int64_t bar_center_right_first_item_x = (bar->window.frame.size.width
                                            + notch_width) / 2;

  int64_t bar_center_left_first_item_x = (bar->window.frame.size.width
                                           - notch_width) / 2;

  int64_t* next_position = NULL;
  uint32_t y = bar->window.frame.size.height / 2;

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (!bar_draws_item(bar, bar_item)
        || bar_item->type == BAR_COMPONENT_GROUP
        || bar_item->position == POSITION_POPUP ) {
      continue;
    } 

    int64_t bar_item_display_length = bar_item_get_length(bar_item, true);
    bool rtl = false;

    if (bar_item->position == POSITION_LEFT)
      next_position = &bar_left_first_item_x;
    else if (bar_item->position == POSITION_CENTER)
      next_position = &bar_center_first_item_x;
    else if (bar_item->position == POSITION_RIGHT)
      next_position = &bar_right_first_item_x, rtl = true;
    else if (bar_item->position == POSITION_CENTER_RIGHT)
      next_position = &bar_center_right_first_item_x;
    else if (bar_item->position == POSITION_CENTER_LEFT)
      next_position = &bar_center_left_first_item_x, rtl = true;
    else continue;

    if (bar_item->position == POSITION_RIGHT
        || bar_item->position == POSITION_CENTER_LEFT) {
      *next_position = min(*next_position - bar_item_display_length
                           - bar_item->background.padding_right,
                           bar->window.frame.size.width
                           - bar_item_display_length               );
    }
    else {
      *next_position += max(-*next_position,
                            bar_item->background.padding_left);
    }

    bar_item->graph.rtl = rtl;

    CGPoint shadow_offsets = bar_item_calculate_shadow_offsets(bar_item);
    int64_t bar_item_length = bar_item_calculate_bounds(bar_item,
                                 bar->window.frame.size.height
                                 - (g_bar_manager.background.border_width + 1),
                                 max(shadow_offsets.x, 0),
                                 y                                           );

    CGRect frame = {{bar->window.origin.x + *next_position
                    - max(shadow_offsets.x, 0),
                     bar->window.origin.y                 },
                    {bar_item_display_length
                      + shadow_offsets.x
                      + shadow_offsets.y,
                     bar->window.frame.size.height}         };

    window_set_frame(bar_item_get_window(bar_item, bar->adid), frame);

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item);

    if (bar_item->position == POSITION_RIGHT
        || bar_item->position == POSITION_CENTER_LEFT) {
      *next_position += bar_item->has_const_width
                        ? bar_item_display_length
                          + bar_item->background.padding_right
                          - bar_item->custom_width
                        : (- bar_item->background.padding_left);
    } else {
      *next_position += bar_item->has_const_width
                        ? (int64_t)bar_item->custom_width
                          - bar_item->background.padding_left
                        : (bar_item_length
                           + bar_item->background.padding_right);
    }
  }

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (bar_item->type != BAR_COMPONENT_GROUP
        || bar_item->position == POSITION_POPUP
        || !bar_draws_item(bar, bar_item)) {
      continue;
    }

    group_calculate_bounds(bar_item->group, bar, y);
    window_set_frame(bar_item_get_window(bar_item->group->members[0],
                                         bar->adid                   ),
                     bar_item->group->bounds                           );

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item);
  }
}

static void bar_calculate_bounds_left_right(struct bar* bar) {
  uint32_t center_length = bar_manager_length_for_bar_side(&g_bar_manager,
                                                           bar,
                                                           POSITION_CENTER);

  int64_t bar_left_first_item_y = max(g_bar_manager.background.padding_left,
                                       0                                     );

  int64_t bar_right_first_item_y = bar->window.frame.size.height
                                   -max(g_bar_manager.background.padding_right,
                                          0                                  );

  // The notch splits a horizontal bar. A vertical bar has no notch, so both
  // centre anchors start from the same centred position and differ only in the
  // direction they grow.
  int64_t bar_center_first_item_y = (bar->window.frame.size.height
                                     - center_length) / 2;

  int64_t bar_center_right_first_item_y = bar_center_first_item_y;

  int64_t bar_center_left_first_item_y = bar_center_first_item_y;

  int64_t* next_position = NULL;

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (!bar_draws_item(bar, bar_item)
        || bar_item->type == BAR_COMPONENT_GROUP
        || bar_item->position == POSITION_POPUP ) {
      continue;
    } 

    // A rotated item is drawn sideways, so its stack extent is what would
    // otherwise be its length. The cross extent only ever centres it.
    bool rotated = g_bar_manager.label_rotation != 0;
    int64_t bar_item_display_height = 0;
    int64_t bar_item_display_length = 0;
    bar_item_side_extents(bar_item, rotated,
                          &bar_item_display_height,
                          &bar_item_display_length);
    int64_t bar_item_content_height = bar_item_get_height(bar_item);
    uint32_t x =  0;
    bool rtl = false;

    if (bar_item->position == POSITION_LEFT)
      next_position = &bar_left_first_item_y;
    else if (bar_item->position == POSITION_CENTER)
      next_position = &bar_center_first_item_y;
    else if (bar_item->position == POSITION_RIGHT)
      next_position = &bar_right_first_item_y, rtl = true;
    else if (bar_item->position == POSITION_CENTER_RIGHT)
      next_position = &bar_center_right_first_item_y;
    else if (bar_item->position == POSITION_CENTER_LEFT)
      next_position = &bar_center_left_first_item_y, rtl = true;
    else continue;

    if (bar_item->position == POSITION_RIGHT
        || bar_item->position == POSITION_CENTER_LEFT) {

      *next_position = min(*next_position - bar_item_display_height
                           - bar_item->background.padding_right,
                           bar->window.frame.size.height
                           - bar_item_display_height               );
    }
    else {
      *next_position += max(-*next_position,
                            bar_item->background.padding_left);
    }

    bar_item->graph.rtl = rtl;

    CGPoint shadow_offsets = bar_item_calculate_shadow_offsets(bar_item);

    // Across the strip the bar has no separate padding of its own, so left and
    // right serve as the leading and trailing insets as well as the stack
    // start, which is what a screen-edge padding means on a side bar.
    int64_t thickness = g_bar_manager.background.bounds.size.height
                        - g_bar_manager.background.padding_left
                        - g_bar_manager.background.padding_right;
    if (thickness < 0) thickness = 0;

    bar_item_calculate_bounds(bar_item,
                              bar_item_content_height,
                              (thickness - bar_item_display_length) / 2
                              + g_bar_manager.background.padding_left
                              + max(shadow_offsets.x, 0),
                              bar_item_content_height / 2.);

    // The shadow is drawn outside the content, so the window has to be wide
    // enough to hold it or the strip edge clips it.
    CGRect frame = {{bar->window.origin.x + x
                     - max(shadow_offsets.x, 0),
                     bar->window.origin.y
                     + *next_position
                     + -max(-bar_item->y_offset, 0)},
                    {thickness
                     + shadow_offsets.x
                     + shadow_offsets.y,
                     bar_item_display_height + abs(bar_item->y_offset)}};

    window_set_frame(bar_item_get_window(bar_item, bar->adid), frame);

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item);

    // custom_width is the width across the strip on a vertical bar, so it can
    // never stand in for how much stack the item takes.
    if (bar_item->position == POSITION_RIGHT
        || bar_item->position == POSITION_CENTER_LEFT) {
      *next_position -= bar_item->background.padding_left;
    } else {
      *next_position += bar_item_display_height
                        + bar_item->background.padding_right;
    }
  }

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (bar_item->type != BAR_COMPONENT_GROUP
        || bar_item->position == POSITION_POPUP
        || !bar_draws_item(bar, bar_item)) {
      continue;
    }

    group_calculate_bounds(bar_item->group,
                           bar,
                           g_bar_manager.background.bounds.size.height / 2);
    window_set_frame(bar_item_get_window(bar_item->group->members[0],
                                         bar->adid                   ),
                     bar_item->group->bounds                           );

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item);
  }
}

void bar_calculate_bounds(struct bar* bar) {
  if (bar->sid < 1 || bar->adid < 1) return;

  if (g_bar_manager.position == POSITION_LEFT
      || g_bar_manager.position == POSITION_RIGHT) {
    bar_calculate_bounds_left_right(bar);
  } else {
    bar_calculate_bounds_top_bottom(bar);
  }
}

static CGRect bar_get_frame(struct bar *bar) {
  bool has_notch = workspace_display_notch_height(bar->did) > 0;
  int notch_offset = has_notch ? g_bar_manager.notch_offset : 0;
  int notch_display_height = has_notch
                             ? g_bar_manager.notch_display_height
                             : 0;


  CGRect bounds = display_bounds(bar->did);
  CGPoint origin = bounds.origin;

  if (g_bar_manager.position == POSITION_LEFT
      || g_bar_manager.position == POSITION_RIGHT) {
    bounds.size.height -= 2*g_bar_manager.background.y_offset;

    origin.x += (g_bar_manager.position == POSITION_RIGHT
                 ? (bounds.size.width
                    - g_bar_manager.background.bounds.size.height
                    - g_bar_manager.margin)
                 : g_bar_manager.margin);

    origin.y += g_bar_manager.background.y_offset;

    if (display_menu_bar_visible()
        && !display_selection_matches(&g_bar_manager.topmost, bar)) {
      CGRect menu = display_menu_bar_rect(bar->did);
      origin.y += menu.size.height;
      bounds.size.height -= menu.size.height;
    }

    return (CGRect) {{origin.x, origin.y},
                     {g_bar_manager.background.bounds.size.height,
                      bounds.size.height                          }};
  } else {
    bounds.size.width -= 2*g_bar_manager.margin;
    CGPoint origin = bounds.origin;
    origin.x += g_bar_manager.margin;
    // The notch is at the top, so it only shifts the bar that lives there.
    if (g_bar_manager.position == POSITION_TOP) origin.y += notch_offset;

    if (g_bar_manager.position == POSITION_BOTTOM) {
      // The Dock reserves space at the bottom of the display, and a bar there
      // would otherwise sit underneath it.
      int dock_offset = 0;
      if (!display_selection_matches(&g_bar_manager.topmost, bar)) {
        int dock_inset = display_nsscreen_bottom_inset(bar->did);
        if (dock_inset > 0) dock_offset = dock_inset;
      }

      origin.y = CGRectGetMaxY(bounds)
                 - g_bar_manager.background.bounds.size.height
                 - 2*(g_bar_manager.background.y_offset) - dock_offset;
    } else if (display_menu_bar_visible()
               && !display_selection_matches(&g_bar_manager.topmost, bar)) {
      CGRect menu = display_menu_bar_rect(bar->did);
      origin.y += menu.size.height;
    }


    if (notch_display_height > 0 && g_bar_manager.position == POSITION_TOP) {
      return (CGRect) {{origin.x, origin.y},
                        {bounds.size.width,
                        g_bar_manager.notch_display_height}};
    }
    
    return (CGRect) {{origin.x, origin.y},
                      {bounds.size.width,
                      g_bar_manager.background.bounds.size.height}};
  }
}

void bar_resize(struct bar* bar) {
  if (bar->hidden || !bar->shown) {
    window_move(&bar->window, g_nirvana);
    return;
  };
  window_set_frame(&bar->window, bar_get_frame(bar));
  if (window_apply_frame(&bar->window, false)) {
    window_assign_mouse_tracking_area(&bar->window, bar->window.frame);
    g_bar_manager.bar_needs_update = true;
  }
}

void bar_set_hidden(struct bar* bar, bool hidden) {
  if (bar->hidden == hidden) return;
  bar->hidden = hidden;
  
  if (hidden) window_move(&bar->window, g_nirvana);
  else bar_resize(bar);
}

static void bar_create_window(struct bar* bar) {
  window_init(&bar->window);
  window_open(&bar->window, bar_get_frame(bar));
  window_assign_mouse_tracking_area(&bar->window, bar->window.frame);
  window_set_blur_radius(&bar->window, g_bar_manager.blur_radius);
  if (!g_bar_manager.shadow) window_disable_shadow(&bar->window);
}

void bar_change_space(struct bar* bar, uint64_t dsid) {
  if (bar->adid < 1) return;

  for (uint32_t i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];
    bar_item_change_space(bar_item, dsid, bar->adid);
  }

  window_send_to_space(&bar->window, dsid);
}

struct bar *bar_create(uint32_t did, uint32_t adid) {
  struct bar *bar = malloc(sizeof(struct bar));
  memset(bar, 0, sizeof(struct bar));
  bar->hidden = false;
  bar->mouse_over = false;
  bar->did = did;
  // adid has to land before anything evaluates a display selector against this
  // bar, and bar_create_window below already does.
  bar->adid = adid;
  bar->dsid = display_space_id(did);
  bar->sid = mission_control_index(bar->dsid);
  bar->shown = bar_manager_bar_belongs_on_space(&g_bar_manager,
                                                bar,
                                                bar->dsid      );
  g_bar_manager.bar_needs_update = true;
  bar_create_window(bar);
  return bar;
}

void bar_destroy(struct bar *bar) {
  window_close(&bar->window);
  free(bar);
}
