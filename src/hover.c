#include "hover.h"
#include "bar_item.h"
#include "misc/helpers.h"
#include "misc/extern.h"
#include "window.h"

// Exit events cannot be judged from geometry alone. Their location can lag
// behind the pointer, and another application's window can overlap the edge
// of the bar (e.g. the resize border of a window placed right below it), so a
// point inside the bar frame can already be over a foreign window. Ask the
// window server which window is under the cursor right now, and resolve the
// bar or popup it belongs to. Returns whether that window is ours; the cursor
// position is written to point.
static bool bar_manager_cursor_surface(struct bar_manager* bar_manager, CGPoint* point, struct bar** bar_out, struct popup** popup_out) {
  *bar_out = NULL;
  *popup_out = NULL;

  CGEventRef event = CGEventCreate(NULL);
  if (event) {
    *point = CGEventGetLocation(event);
    CFRelease(event);
  }

  CGPoint window_point;
  uint32_t wid = 0;
  int wcid = 0;
  bool own_window;
  if (SLSFindWindowAndOwner(g_connection, 0, 1, 0, point,
                            &window_point, &wid, &wcid) != kCGErrorSuccess) {
    wid = 0;
    own_window = bar_manager_get_bar_by_point(bar_manager, *point)
                 || bar_manager_get_popup_by_point(bar_manager, *point);
  } else {
    own_window = wcid == g_connection;
  }
  if (!own_window) return false;

  if (wid) {
    *bar_out = bar_manager_get_bar_by_wid(bar_manager, wid);
    if (!*bar_out)
      *popup_out = bar_manager_get_popup_by_wid(bar_manager, wid);

    struct bar_item* bar_item = NULL;
    struct window* item_window = NULL;
    if (!*bar_out && !*popup_out)
      bar_item = bar_manager_get_item_by_wid(bar_manager, wid, &item_window);
    if (bar_item && bar_item->parent) {
      *popup_out = &bar_item->parent->popup;
    } else if (bar_item && item_window) {
      // Item windows overflow the bar frame (shadow, y_offset reserve), so
      // the point-in-bar fallback below can miss them; resolve the bar from
      // the item window's arrangement index instead.
      uint32_t slot = bar_item_get_window_slot(bar_item, item_window);
      if (slot > 0)
        *bar_out = bar_manager_find_bar_by_slot(bar_manager, slot);
    }
  }

  if (!*bar_out && !*popup_out) {
    *bar_out = bar_manager_get_bar_by_point(bar_manager, *point);
    if (!*bar_out)
      *popup_out = bar_manager_get_popup_by_point(bar_manager, *point);
  }
  return true;
}

static void bar_manager_set_mouse_over(struct bar_manager* bar_manager, struct bar* bar, struct popup* popup) {
  bar_manager_clear_mouse_over(bar_manager);
  if (bar) bar->mouse_over = true;
  else if (popup) popup->mouse_over = true;
}

// The popup of a bar item usually sits a few points away from its host, and
// a window placed right below the bar can overlap its edge. On the way from
// the host into the popup the pointer then crosses a strip that is over no
// window of ours. Treat the strip from the host to the popup (column on
// horizontal bars, row on side bars) as part of the popup.
static struct popup* bar_manager_popup_bridge_at_point(struct bar_manager* bar_manager, CGPoint point) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (!bar_item->drawing || !bar_item->popup.drawing) continue;

    char position = bar_manager->configs[bar_item->config].position;
    bool vertical_bar = position == BAR_SIDE_LEFT
                        || position == BAR_SIDE_RIGHT;

    struct popup* popup = &bar_item->popup;
    if (popup->slot < 1) continue;

    // Peek, not get: this polling path must not create a window for a
    // slot whose bar is gone.
    struct window* host = bar_item_peek_window(bar_item, popup->slot);
    if (!host) continue;

    CGRect popup_frame = { popup->window.origin, popup->window.frame.size };
    CGRect host_frame = { host->origin, host->frame.size };
    CGRect bridge;
    if (vertical_bar) {
      // Side-bar popups sit beside the host: bridge runs along x between
      // host and popup edges, across the popup height.
      CGFloat left = fmin(host_frame.origin.x, popup_frame.origin.x);
      CGFloat right = fmax(CGRectGetMaxX(host_frame), CGRectGetMaxX(popup_frame));
      bridge = (CGRect) { { left, popup_frame.origin.y },
                          { right - left, popup_frame.size.height } };
    } else {
      CGFloat top = fmin(CGRectGetMinY(host_frame), CGRectGetMinY(popup_frame));
      CGFloat bottom = fmax(CGRectGetMaxY(host_frame),
                            CGRectGetMaxY(popup_frame));
      bridge = (CGRect) { { popup_frame.origin.x, top },
                          { popup_frame.size.width, bottom - top } };
    }
    if (CGRectContainsPoint(bridge, point)) return popup;
  }
  return NULL;
}

// No window of ours reports the pointer leaving the bridge, so poll the
// cursor while it rests there. The timer lives in bar_manager (one per
// manager) so hotload can stop it in bar_manager_destroy.
void bar_manager_bridge_watch_stop(struct bar_manager* bar_manager) {
  if (!bar_manager->bridge_timer) return;
  CFRunLoopTimerInvalidate(bar_manager->bridge_timer);
  CFRelease(bar_manager->bridge_timer);
  bar_manager->bridge_timer = NULL;
}

static void bar_manager_bridge_watch_tick(CFRunLoopTimerRef timer, void* context) {
  struct bar_manager* bar_manager = (struct bar_manager*)context;
  CGPoint point = CGPointZero;
  struct bar* bar;
  struct popup* popup;
  bool own_window = bar_manager_cursor_surface(bar_manager, &point, &bar, &popup);

  if (!own_window && bar_manager_popup_bridge_at_point(bar_manager, point)) return;
  bar_manager_bridge_watch_stop(bar_manager);

  // The watch only runs while the pointer counts as inside a popup, so a
  // departure to a foreign window is a global exit, even if the popup or its
  // host was removed in the meantime. Own window resolving to no bar/popup
  // (window removed mid-watch) mirrors bar_manager_global_mouse_exited:
  // clear via the global exit instead of silently dropping the flags.
  if (own_window && (bar || popup)) bar_manager_set_mouse_over(bar_manager, bar, popup);
  else if (!own_window
           || bar_manager_mouse_over_any_bar(bar_manager)
           || bar_manager_mouse_over_any_popup(bar_manager)) {
    bar_manager_handle_mouse_exited_global(bar_manager);
  }
  // No transaction is opened on this path; windows are unfrozen by the
  // event or dispatch block that owns it.
}

static void bar_manager_bridge_watch_start(struct bar_manager* bar_manager) {
  if (bar_manager->bridge_timer) return;
  bar_manager->bridge_timer_context.info = bar_manager;
  bar_manager->bridge_timer = CFRunLoopTimerCreate(NULL,
                                        CFAbsoluteTimeGetCurrent() + 0.05,
                                        0.05,
                                        0,
                                        0,
                                        bar_manager_bridge_watch_tick,
                                        &bar_manager->bridge_timer_context);
  CFRunLoopAddTimer(CFRunLoopGetMain(), bar_manager->bridge_timer, kCFRunLoopCommonModes);
}

// The bar and popup windows sit behind the item and bracket windows that
// cover them, so the pointer often enters or leaves the bar through an item
// window alone. Resolve the global mouse state for those events as well,
// otherwise mouse.exited.global never fires after the pointer leaves
// through an item.
static void bar_manager_global_mouse_entered_from_item(struct bar_manager* bar_manager, struct bar* bar, struct popup* popup) {
  if (bar_manager_mouse_over_any_bar(bar_manager)
      || bar_manager_mouse_over_any_popup(bar_manager)) {
    return;
  }
  if (!bar && !popup) return;

  bar_manager_set_mouse_over(bar_manager, bar, popup);
  bar_manager_handle_mouse_entered_global(bar_manager);
}

// Called for every exit from one of our windows. Moves the hover state to
// the bar or popup under the cursor, or sends mouse.exited.global and
// returns true when the cursor is over neither. The cursor position is
// written to point.
static bool bar_manager_global_mouse_exited(struct bar_manager* bar_manager, CGPoint* point) {
  struct bar* bar;
  struct popup* popup;
  bool own_window = bar_manager_cursor_surface(bar_manager, point, &bar, &popup);

  if (own_window) bar_manager_bridge_watch_stop(bar_manager);
  else {
    popup = bar_manager_popup_bridge_at_point(bar_manager, *point);
    if (popup) bar_manager_bridge_watch_start(bar_manager);
    else bar_manager_bridge_watch_stop(bar_manager);
  }

  if (!bar && !popup) {
    if (!bar_manager_mouse_over_any_bar(bar_manager)
        && !bar_manager_mouse_over_any_popup(bar_manager)) {
      return false;
    }
    bar_manager_handle_mouse_exited_global(bar_manager);
    return true;
  }

  bar_manager_set_mouse_over(bar_manager, bar, popup);
  return false;
}

void bar_manager_handle_mouse_entered_window(struct bar_manager* bar_manager, uint32_t wid, CGPoint point) {
  // An entry that is handled after the pointer already left again must not
  // mark the bar as hovered: no exit would follow to clear it.
  struct bar* cursor_bar;
  struct popup* cursor_popup;
  bool own_window = bar_manager_cursor_surface(bar_manager, &point, &cursor_bar, &cursor_popup);

  struct bar* bar = bar_manager_get_bar_by_wid(bar_manager, wid);
  if (bar) {
    // Handle global mouse entered event
    if (own_window
        && !bar->mouse_over
        && !bar_manager_mouse_over_any_popup(bar_manager)) {
      bar->mouse_over = true;
      bar_manager_handle_mouse_entered_global(bar_manager);
    }
    return;
  }

  struct popup* popup = bar_manager_get_popup_by_wid(bar_manager, wid);
  if (popup) {
    // Handle global mouse entered event
    if (own_window
        && !popup->mouse_over
        && !bar_manager_mouse_over_any_bar(bar_manager)) {
      popup->mouse_over = true;
      bar_manager_handle_mouse_entered_global(bar_manager);
    }
    return;
  }

  struct window* window = NULL;
  struct bar_item* bar_item = bar_manager_get_item_by_wid(bar_manager,
                                                          wid,
                                                          &window        );

  if (bar_item && window) {
    uint32_t slot = bar_item_get_window_slot(bar_item, window);
    if (slot > 0) popup_set_slot(&bar_item->popup, slot);
  }

  if (bar_item && own_window) {
    bar_manager_global_mouse_entered_from_item(bar_manager, cursor_bar, cursor_popup);
    bar_item_mouse_entered(bar_item, window);
  }
}

void bar_manager_handle_mouse_exited_window(struct bar_manager* bar_manager, uint32_t wid, CGPoint point) {
  struct popup* popup = NULL;
  if (bar_manager_get_bar_by_wid(bar_manager, wid)
      || (popup = bar_manager_get_popup_by_wid(bar_manager, wid))) {
    bool exited = bar_manager_global_mouse_exited(bar_manager, &point);

    // Leaving a popup for the bar exits its host, unless the pointer is
    // back on the host itself.
    if (!exited && popup
        && !bar_manager_get_popup_by_point(bar_manager, point)
        && bar_manager_get_bar_by_point(bar_manager, point)) {
      bool has_complex_mask
              = popup->host->update_mask & (UPDATE_MOUSE_EXITED
                                            | UPDATE_EXITED_GLOBAL);
      if (has_complex_mask
          && bar_manager_get_item_by_point(bar_manager, point, NULL)
              != popup->host) {
        bar_manager_handle_mouse_exited(bar_manager, popup->host);
      }
    }
    return;
  }

  struct bar_item* bar_item = bar_manager_get_item_by_wid(bar_manager,
                                                          wid,
                                                          NULL          );
  if (!bar_item) return;

  // mouse.exited.global already sends mouse.exited to every item.
  bool exited = bar_manager_global_mouse_exited(bar_manager, &point);
  if (exited) return;

  // A queued exit can arrive after a global exit already notified every item.
  if (!bar_item->mouse_over) return;

  if (bar_item->update_mask & UPDATE_EXITED_GLOBAL
      && bar_manager_get_popup_by_point(bar_manager, point)
         == &bar_item->popup) {
    return;
  }
  bar_manager_handle_mouse_exited(bar_manager, bar_item);
}
