#include "bar.h"
#include "bar_manager.h"
#include "event.h"
#include "display.h"
#include "display_nsscreen.h"
#include "misc/helpers.h"
#include "window.h"
#include "workspace.h"

#include <math.h>

bool bar_draws_item(struct bar* bar, struct bar_item* bar_item) {
    if (!bar_item->drawing || !bar->shown || bar->hidden) return false;
    if (bar_item->config != bar->config) return false;

    if (((bar_item->associated_display > 0
          && (!(bar_item->associated_display & bar_mask_for_index(bar->adid))))
        || (bar_item->associated_to_active_display
            && (bar->adid != g_bar_manager.active_adid)))
        && !bar_item->ignore_association)
      return false;

    if (bar_item->associated_space > 0
        && (!(bar_item->associated_space & bar_mask_for_index(bar->sid))
            && !bar_item->ignore_association)
        && (bar_item->type != BAR_COMPONENT_SPACE)        )
      return false;

    if (bar_item->position == SLOT_POPUP
        && (!bar_item->parent
            || !bar_item->parent->popup.drawing
            || !popup_on_bar(&bar_item->parent->popup, bar_window_slot(bar))))
      return false;

    return true;
}

static void bar_calculate_popup_anchor_for_bar_item(struct bar* bar, struct bar_item* bar_item, const struct bar_geometry* geometry) {
  // Single popup identity is popup->slot. Placed popups anchor only on
  // their bar. Unplaced popups (script-opened via popup.drawing, which
  // sets no target) adopt the bar being laid out when the host draws
  // there — preferring the active bar when the host draws everywhere,
  // and re-adopting when the placed bar is gone or no longer draws the
  // host (stale hover/click placement).
  if (bar_item->popup.slot > 0
      && bar_window_slot(bar) != bar_item->popup.slot) {
    struct bar* placed = bar_manager_find_bar_by_slot(&g_bar_manager,
                                                      bar_item->popup.slot);
    if (placed && bar_draws_item(placed, bar_item)) return;
  }
  if (bar_window_slot(bar) != bar_item->popup.slot
      && bar->adid != g_bar_manager.active_adid) {
    struct bar* active = bar_manager_find_bar(&g_bar_manager,
                                              g_bar_manager.active_adid,
                                              bar_item->config);
    if (active && active != bar && bar_draws_item(active, bar_item)) return;
  }
  struct window* window = bar_item_get_window(bar_item, bar_window_slot(bar));

  // Geometry resolved by the caller (bar_calculate_bounds) and threaded
  // through solver + anchor on this path; other entry points (draw,
  // tooltip, nested popup) resolve their own. This wrapper is the single
  // cell_size assignment site on the bar popup path (axis-based, 0ca2f7e
  // bar.c behavior), before bounds sizing.
  CGFloat cell_size = geometry->vertical ? window->frame.size.width
                                         : window->frame.size.height;
  if (!bar_item->popup.overrides_cell_size)
    bar_item->popup.cell_size = (uint32_t)cell_size;

  popup_measure_bounds(&bar_item->popup, bar);

  CGRect host_frame = { window->origin, window->frame.size };
  CGPoint anchor = popup_anchor_for_item(bar_item,
                                         host_frame,
                                         geometry,
                                         display_bounds(bar->did),
                                         bar_item->popup.background.bounds.size,
                                         bar_item->popup.align                  );
  popup_set_anchor(&bar_item->popup, anchor, bar_window_slot(bar));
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
    if (g_bar_manager.configs[bar->config].position == BAR_SIDE_TOP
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

  windows_order_items(&bar->window,
                      g_bar_manager.bar_items,
                      g_bar_manager.bar_item_count,
                      bar_window_slot(bar),
                      (int)level,
                      true);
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
      struct window* window = bar_item_peek_window(bar_item, bar_window_slot(bar));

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

// Shared by the draw transform and its inverse in
// bar_rotation_local_point: both must agree on this inset exactly.
static double bar_item_rotation_origin_x(struct bar_item* bar_item) {
  CGPoint shadow_offsets = bar_item_calculate_shadow_offsets(bar_item);
  return (max(shadow_offsets.y, 0) - max(shadow_offsets.x, 0)) / 2.;
}

// Inverse of the draw transform in bar_draw, for pointer events on a
// rotated item. Forward: translate to the window centre, rotate by
// geometry->rotation, translate by (-(origin_x + length/2), -height/2),
// then draw local point q. So q = T + R(-theta) * (p - C) with
// T = (origin_x + length/2, height/2) and C the window centre.
// At 90 R(-90) maps (dx, dy) to (dy, -dx); at 270 R(-270) maps it to
// (-dy, dx). origin_x is the draw path's (shadow_y - shadow_x)/2.
// Point coordinates are window coordinates (y down from the window
// origin, event.c), but the draw transform runs in bitmap coordinates
// (y up), so dy is negated before the inverse rotation; dx points right
// in both systems and is unchanged. Thus a window-down point at 90 maps
// to local -x (the label reads bottom-to-top) and at 270 to local +x.
CGPoint bar_rotation_local_point(struct bar_item* bar_item, struct window* window, const struct bar_geometry* geometry, CGPoint point_in_window) {
  if (!geometry->rotated
      || bar_item->position == SLOT_POPUP
      || bar_item->type == BAR_COMPONENT_GROUP) {
    return point_in_window;
  }

  double length = bar_item_get_length(bar_item, true);
  double height = bar_item_get_height(bar_item);
  double origin_x = bar_item_rotation_origin_x(bar_item);
  double tx = origin_x + length / 2.;
  double ty = height / 2.;
  double dx = point_in_window.x - window->frame.size.width / 2.;
  double dy = -(point_in_window.y - window->frame.size.height / 2.);

  if (geometry->rotation == 270)
    return (CGPoint) { tx - dy, ty + dx };
  return (CGPoint) { tx + dy, ty - dx };
}

void bar_draw(struct bar* bar, bool forced) {
  if (bar->sid < 1 || bar->adid < 1) return;

  if (g_bar_manager.might_need_clipping)
    bar_check_for_clip_updates(bar);

  if (g_bar_manager.bar_needs_update
      && bar->window.surface
      && bar->window.surface->context) {
    struct background background = g_bar_manager.configs[bar->config].background;
    background.bounds = bar->window.frame;
    background.bounds.origin.y -= background.y_offset;
    background.shadow.enabled = false;
    background.enabled = true;
    CGContextClearRect(bar->window.surface->context, bar->window.frame);
    background_draw(&background, bar->window.surface->context);
  }

  struct bar_geometry geometry = bar_manager_resolve_geometry(&g_bar_manager, bar);

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];
    struct window* window = bar_item_peek_window(bar_item, bar_window_slot(bar));

    if (!bar_draws_item(bar, bar_item)){
      if (window && !CGPointEqualToPoint(window->origin, g_nirvana)) {
        window_move(window, g_nirvana);
      }

      if (bar->config == bar_item->config)
        bar_item_remove_associated_bar(bar_item, bar->adid);
      continue;
    }

    if (!window) window = bar_item_get_window(bar_item, bar_window_slot(bar));
    if (!window) continue;

    bar_item_append_associated_bar(bar_item, bar->adid);

    if (bar_item->popup.drawing
        && popup_on_bar(&bar_item->popup, bar_window_slot(bar)))
      popup_draw(&bar_item->popup);

    if (g_bar_manager.bar_needs_update) {
      // background_clip_bar erases along the axis the bar runs on, so a side
      // bar needs the vertical distance from the bar window instead.
      CGFloat dx = geometry.vertical ? 0
                                      : window->origin.x - bar->window.origin.x;
      CGFloat dy = geometry.vertical ? window->origin.y - bar->window.origin.y
                                      : 0;
      bar_item_clip_bar(bar_item, dx, dy, bar);
    }

    bool resized = window_apply_frame(window, forced);
    if (!resized && !bar_item->needs_update) continue;

    // Every item window tracks the mouse, not only subscribed ones: these
    // windows cover the bar window, so the global mouse state can only be
    // resolved from their entered and exited events.
    window_assign_mouse_tracking_area(window, window->frame);

    // A refused window has no surface, and a zero-size surface has no
    // context; nothing can be drawn into either.
    if (!window->surface || !window->surface->context) continue;
    CGContextRef item_context = window->surface->context;
    CGContextClearRect(item_context, window->frame);

    // Popup members are laid out unrotated by the popup grid, and the
    // rotation origin uses the bar strip, not the popup cell, so only bar
    // items rotate.
    if (geometry.rotated
        && bar_item->position != SLOT_POPUP
        && bar_item->type != BAR_COMPONENT_GROUP) {
      // The item is laid out unrotated and then turned around its own centre,
      // so a label runs along the strip instead of across it. The frame
      // carries both shadow extents on the stack axis (see the
      // solver), so inset by their difference to keep content and shadow
      // exactly inside; the cross axis centres through the rotation itself.
      double length = bar_item_get_length(bar_item, true);
      double height = bar_item_get_height(bar_item);
      // Invariant across 90/270: at 270 the content reaches the frame top
      // from its trailing edge, which yields the same inset formula; the
      // sign-aware part is leading_shadow in the solver (shadow_y at 270),
      // where the frame origin shifts up by the leading extent.
      double origin_x = bar_item_rotation_origin_x(bar_item);

      CGContextSaveGState(item_context);
      CGContextTranslateCTM(item_context, window->frame.size.width / 2.,
                                          window->frame.size.height / 2.);
      CGContextRotateCTM(item_context,
                         geometry.rotation * M_PI / 180.);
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

  if (g_bar_manager.bar_needs_update && bar->window.surface) {
    if (bar->window.surface->context)
      CGContextFlush(bar->window.surface->context);
    window_flush(&bar->window);
  }
}

static void bar_layout_stack(struct bar* bar, const struct bar_geometry* geometry) {
  struct bar_config* cfg = &g_bar_manager.configs[bar->config];
  bool vertical = geometry->vertical;
  int64_t bar_length = vertical ? (int64_t)bar->window.frame.size.height
                                : (int64_t)bar->window.frame.size.width;

  uint32_t center_length = bar_manager_length_for_bar_side(&g_bar_manager,
                                                           bar,
                                                           SLOT_CENTER,
                                                           geometry   );

  int64_t left_first = max(cfg->background.padding_left, 0);
  int64_t right_first = bar_length
                        - max(cfg->background.padding_right, 0);
  int64_t center_first = (bar_length - (int64_t)center_length) / 2;

  // The notch splits a horizontal bar. A vertical bar has no notch, so both
  // centre anchors start from the same centred position and differ only in
  // the direction they grow.
  int64_t center_right_first = center_first;
  int64_t center_left_first = center_first;
  if (!vertical) {
    int64_t notch_width = workspace_display_notch_height(bar->did) > 0
                          ? (int64_t)cfg->notch_width
                          : 0;
    center_right_first = (bar_length + notch_width) / 2;
    center_left_first = (bar_length - notch_width) / 2;
  }

  int64_t* next_position = NULL;

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (!bar_draws_item(bar, bar_item)
        || bar_item->type == BAR_COMPONENT_GROUP
        || bar_item->position == SLOT_POPUP) {
      continue;
    }

    CGFloat along = 0;
    CGFloat cross = 0;
    CGFloat advance = 0;
    bar_manager_item_extent(bar_item, geometry, &along, &cross, &advance);

    int64_t* stack = NULL;
    bool rtl = false;
    if (bar_item->position == SLOT_LEFT) stack = &left_first;
    else if (bar_item->position == SLOT_CENTER) stack = &center_first;
    else if (bar_item->position == SLOT_RIGHT) stack = &right_first, rtl = true;
    else if (bar_item->position == SLOT_CENTER_RIGHT) stack = &center_right_first;
    else if (bar_item->position == SLOT_CENTER_LEFT) stack = &center_left_first, rtl = true;
    else continue;
    next_position = stack;

    if (rtl) {
      *next_position = min(*next_position - (int64_t)along
                           - bar_item->background.padding_right,
                           bar_length - (int64_t)along);
    } else {
      *next_position += max(-*next_position,
                            (int64_t)bar_item->background.padding_left);
    }

    bar_item->graph.rtl = rtl;

    CGPoint shadow_offsets = bar_item_calculate_shadow_offsets(bar_item);
    CGFloat shadow_x = max(shadow_offsets.x, 0);

    CGRect frame;
    if (vertical) {
      int64_t content_height = (int64_t)bar_item_get_height(bar_item);
      CGFloat shadow_y = max(shadow_offsets.y, 0);
      CGFloat content_x;
      if (geometry->rotated) {
        // Rotated, local x runs along the stack, so BOTH shadow extents
        // belong there and the window width is the bare strip thickness
        // (plus the y_offset reserve, below). The cross axis centres
        // automatically by the rotation. At 270 local +x runs down the
        // stack, so the leading shadow is shadow_y, not shadow_x. Local y
        // (carrying y_offset) maps to the cross
        // axis, so y_offset reserves width, not height: at 90 a positive
        // offset shifts content -x, at 270 it shifts +x.
        CGFloat leading_shadow = geometry->rotation == 270 ? shadow_y : shadow_x;
        CGFloat cross_shift = geometry->rotation == 270
                              ? max(-bar_item->y_offset, 0)
                              : max(bar_item->y_offset, 0);
        content_x = 0;
        frame = (CGRect) {{bar->window.origin.x - cross_shift,
                           bar->window.origin.y + *next_position - leading_shadow},
                          {geometry->thickness + (CGFloat)abs(bar_item->y_offset),
                           along + shadow_x + shadow_y}};
      } else {
        content_x = max((geometry->thickness - cross) / 2., 0.) + shadow_x;

        // The shadow is drawn outside the content, so the window has to be
        // wide enough to hold it or the strip edge clips it. content_x
        // holds centring and shadow. Centring clamps at >= 0 together
        // with thickness
        // in bar_manager_resolve_geometry: intentional delta vs 0ca2f7e raw
        // negative padding, prevents negative-origin artifacts with CGFloat
        // bounds.
        frame = (CGRect) {{bar->window.origin.x - shadow_x,
                           bar->window.origin.y + *next_position
                           - max(-bar_item->y_offset, 0)},
                          {geometry->thickness + shadow_offsets.x
                           + shadow_offsets.y,
                           along + (CGFloat)abs(bar_item->y_offset)}};
      }
      bar_item_calculate_bounds(bar_item,
                                (CGFloat)content_height,
                                content_x,
                                (CGFloat)content_height / 2.);
    } else {
      bar_item_calculate_bounds(bar_item,
                                bar->window.frame.size.height
                                - (CGFloat)(cfg->background.border_width + 1),
                                shadow_x,
                                bar->window.frame.size.height / 2);

      frame = (CGRect) {{bar->window.origin.x + *next_position - shadow_x,
                         bar->window.origin.y},
                        {along + shadow_offsets.x + shadow_offsets.y,
                         bar->window.frame.size.height}};
    }

    window_set_frame(bar_item_get_window(bar_item, bar_window_slot(bar)), frame);

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item, geometry);

    // Advance follows 0ca2f7e per axis (git show 0ca2f7e:src/bar.c top_bottom
    // const branches 386-397; left_right advance 530-533): horizontal
    // const items step by custom_width (the advance extent) while the frame
    // above kept display length. Vertical items step by the side_extents
    // along value, which already honours const width only when custom_width
    // exceeds content length; that per-axis difference is intentional. RTL
    // const mirrors LTR: placement subtracted display length, so add it
    // back minus the advance basis.
    bool const_along = !vertical && bar_item->has_const_width;
    if (rtl) {
      *next_position += const_along
                        ? (int64_t)along
                          + bar_item->background.padding_right
                          - (int64_t)advance
                        : -(int64_t)bar_item->background.padding_left;
    } else {
      *next_position += const_along
                        ? (int64_t)advance - bar_item->background.padding_left
                        : (int64_t)advance + bar_item->background.padding_right;
    }
  }

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    if (bar_item->type != BAR_COMPONENT_GROUP
        || bar_item->position == SLOT_POPUP
        || !bar_draws_item(bar, bar_item)) {
      continue;
    }

    uint32_t cross_mid = vertical
                         ? (uint32_t)(geometry->thickness / 2)
                         : (uint32_t)(bar->window.frame.size.height / 2);
    group_calculate_bounds(bar_item->group, bar, cross_mid, geometry->vertical);
    window_set_frame(bar_item_get_window(bar_item->group->members[0],
                                         bar_window_slot(bar)        ),
                     bar_item->group->bounds                           );

    if (bar_item->popup.drawing)
      bar_calculate_popup_anchor_for_bar_item(bar, bar_item, geometry);
  }
}

void bar_calculate_bounds(struct bar* bar) {
  if (bar->sid < 1 || bar->adid < 1) return;

  struct bar_geometry geometry = bar_manager_resolve_geometry(&g_bar_manager, bar);
  bar_layout_stack(bar, &geometry);
}


static CGRect bar_get_frame(struct bar *bar) {
  struct bar_config* cfg = &g_bar_manager.configs[bar->config];
  bool has_notch = workspace_display_notch_height(bar->did) > 0;
  int notch_offset = has_notch ? cfg->notch_offset : 0;
  int notch_display_height = has_notch
                             ? cfg->notch_display_height
                             : 0;


  CGRect bounds = display_bounds(bar->did);
  CGPoint origin = bounds.origin;

  if (cfg->position == BAR_SIDE_LEFT
      || cfg->position == BAR_SIDE_RIGHT) {
    bounds.size.height -= 2*cfg->background.y_offset;

    origin.x += (cfg->position == BAR_SIDE_RIGHT
                 ? (bounds.size.width
                    - cfg->background.bounds.size.height
                    - cfg->margin)
                 : cfg->margin);

    origin.y += cfg->background.y_offset;

    if (display_menu_bar_visible()
        && !display_selection_matches(&g_bar_manager.topmost, bar)) {
      CGRect menu = display_menu_bar_rect(bar->did);
      origin.y += menu.size.height;
      bounds.size.height -= menu.size.height;
    }

    return (CGRect) {{origin.x, origin.y},
                     {cfg->background.bounds.size.height,
                      bounds.size.height                          }};
  } else {
    bounds.size.width -= 2*cfg->margin;
    CGPoint origin = bounds.origin;
    origin.x += cfg->margin;
    // The notch is at the top, so it only shifts the bar that lives there.
    // y_offset moves the content vertically on every bar (README); the top
    // branch lost it while keeping the doubled offset for a bottom bar.
    if (cfg->position == BAR_SIDE_TOP)
      origin.y += cfg->background.y_offset + notch_offset;

    if (cfg->position == BAR_SIDE_BOTTOM) {
      // The Dock reserves space at the bottom of the display, and a bar there
      // would otherwise sit underneath it.
      int dock_offset = 0;
      if (!display_selection_matches(&g_bar_manager.topmost, bar)) {
        int dock_inset = display_nsscreen_bottom_inset(bar->did);
        if (dock_inset > 0) dock_offset = dock_inset;
      }

      origin.y = CGRectGetMaxY(bounds)
                 - cfg->background.bounds.size.height
                 - 2*(cfg->background.y_offset) - dock_offset;
    } else if (display_menu_bar_visible()
               && !display_selection_matches(&g_bar_manager.topmost, bar)) {
      CGRect menu = display_menu_bar_rect(bar->did);
      origin.y += menu.size.height;
    }


    if (notch_display_height > 0 && cfg->position == BAR_SIDE_TOP) {
      return (CGRect) {{origin.x, origin.y},
                        {bounds.size.width,
                        cfg->notch_display_height}};
    }

    return (CGRect) {{origin.x, origin.y},
                      {bounds.size.width,
                      cfg->background.bounds.size.height}};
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
  if (!bar->window.id) return;
  window_set_blur_radius(&bar->window, g_bar_manager.configs[bar->config].blur_radius);
  if (!g_bar_manager.shadow) window_disable_shadow(&bar->window);
}

void bar_change_space(struct bar* bar, uint64_t dsid) {
  if (bar->adid < 1) return;

  for (uint32_t i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];
    bar_item_change_space(bar_item, dsid, bar_window_slot(bar));
  }

  window_send_to_space(&bar->window, dsid);

  // The tooltip window is not an item window, so the loop above misses
  // it; move it here, the single dsid-change entry point, when it
  // belongs to this bar. Callers gate on !sticky (sticky windows live
  // on the pseudo-space and must not be moved to a managed space).
  if (g_bar_manager.tooltip.window.id
      && bar_manager_tooltip_bar(&g_bar_manager) == bar)
    window_send_to_space(&g_bar_manager.tooltip.window, dsid);
}

struct bar *bar_create(uint32_t did, uint32_t adid, uint32_t config) {
  struct bar *bar = malloc(sizeof(struct bar));
  memset(bar, 0, sizeof(struct bar));
  bar->hidden = false;
  bar->mouse_over = false;
  bar->did = did;
  // adid has to land before anything evaluates a display selector against this
  // bar, and bar_create_window below already does.
  bar->adid = adid;
  bar->config = config;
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
