#include "event.h"
#include "bar_manager.h"
#include "animation.h"
#include "custom_events.h"
#include "hotload.h"
#include "hover.h"
#include "misc/helpers.h"

static bool g_space_reconcile_pending;

static void event_distributed_notification(void* context) {
  bar_manager_handle_notification(&g_bar_manager, context);
}

static void event_application_front_switched(void* context) {
  bar_manager_handle_front_app_switch(&g_bar_manager, context);
}

static void event_space_changed(void* context) {
  if (g_space_reconcile_pending) return;
  g_space_reconcile_pending = true;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 16 * NSEC_PER_MSEC),
                 dispatch_get_main_queue(), ^{
    g_space_reconcile_pending = false;
    struct event event = { NULL, SPACE_RECONCILE };
    event_post(&event);
  });
}

static void event_space_reconcile(void* context) {
  bar_manager_handle_space_change(&g_bar_manager, false);
}

static void event_display_changed(void* context) {
  bar_manager_handle_display_change(&g_bar_manager);
}

static void event_display_membership_changed(void* context) {
  bar_manager_display_changed(&g_bar_manager);
}

static void event_menu_bar_hidden_changed(void* context) {
  bar_manager_resize(&g_bar_manager);
  g_bar_manager.bar_needs_update = true;
  bar_manager_refresh(&g_bar_manager, false);
  bar_manager_handle_menu_bar_reveal(&g_bar_manager);
}

static void event_menu_bar_reveal_changed(void* context) {
  bar_manager_handle_menu_bar_reveal(&g_bar_manager);
}

static void event_system_woke(void* context) {
  bar_manager_handle_system_woke(&g_bar_manager);
}

static void event_system_will_sleep(void* context) {
  bar_manager_handle_system_will_sleep(&g_bar_manager);
}

static void event_shell_refresh(void* context) {
  bar_manager_update(&g_bar_manager, false);
}

static void event_animator_refresh(void* context) {
  bar_manager_animator_refresh(&g_bar_manager, (uint64_t)context);
}

static void event_mach_message(void* context) {
  handle_message_mach(context);
}

// Converts a screen point to the item's local (draw) coordinates. On a
// rotated side bar the reference the slider hit-tests against is local, so
// the point must be inverse-rotated; popup members and groups are exempt
// exactly as in bar_draw.
static CGPoint event_point_in_window_coords(struct bar_item* bar_item, struct window* window, CGPoint point) {
  CGPoint point_in_window = { point.x - window->origin.x,
                              point.y - window->origin.y };
  uint32_t slot = bar_item_get_window_slot(bar_item, window);
  if (slot == 0) return point_in_window;

  struct bar_geometry geometry = bar_manager_resolve_geometry(
                      &g_bar_manager,
                      bar_manager_find_bar_by_slot(&g_bar_manager, slot));
  return bar_rotation_local_point(bar_item, window, &geometry, point_in_window);
}

static void event_mouse_up(void* context) {
  CGPoint point = CGEventGetLocation(context);
  uint32_t wid = get_wid_from_cg_event(context);
  CGEventType type = CGEventGetType(context);
  uint32_t mouse_button_code = CGEventGetIntegerValueField(context, kCGMouseEventButtonNumber);
  uint32_t modifier_keys = CGEventGetFlags(context);

  struct window* window = NULL;
  struct bar_item* bar_item = bar_manager_get_item_by_wid(&g_bar_manager,
                                                          wid,
                                                          &window        );

  // macOS 27 brings the clicked window to the front of its level even though
  // it carries kCGSPreventsActivationTagBit (#850): a click on the empty bar
  // or on a bracket lifts that background window above the item windows, and
  // the ordering chain alone does not survive it. Remember whether this click
  // hit a background window so the bar can be restacked below.
  bool background_click = !bar_item || bar_item->type == BAR_COMPONENT_GROUP;

  if (!bar_item || bar_item->type == BAR_COMPONENT_GROUP) {
    bar_item = bar_manager_get_item_by_point(&g_bar_manager, point, &window);
  }

  struct bar* bar = bar_manager_get_bar_by_wid(&g_bar_manager, wid);
  struct popup* popup = bar_manager_get_popup_by_wid(&g_bar_manager, wid);

  if (background_click && popup) {
    popup->needs_ordering = true;
    popup_draw(popup);
  } else if (background_click) {
    struct bar* clicked = bar ? bar
                              : bar_manager_get_bar_by_point(&g_bar_manager, point);
    if (clicked) bar_order_item_windows(clicked);
  }

  if (!bar_item && !popup && !bar) return;

  CGPoint point_in_window_coords = CGPointZero;
  if (bar_item && window) {
    point_in_window_coords = event_point_in_window_coords(bar_item, window, point);

    uint32_t slot = bar_item_get_window_slot(bar_item, window);
    if (slot > 0) popup_set_slot(&bar_item->popup, slot);
  }

  bar_item_on_click(bar_item,
                    type,
                    mouse_button_code,
                    modifier_keys,
                    point_in_window_coords);

  if (bar_item && bar_item->needs_update)
    bar_manager_refresh(&g_bar_manager, false);
}

static void event_mouse_dragged(void* context) {
  CGPoint point = CGEventGetLocation(context);
  uint32_t wid = get_wid_from_cg_event(context);

  struct window* window = NULL;
  struct bar_item* bar_item = bar_manager_get_item_by_wid(&g_bar_manager,
                                                          wid,
                                                          &window        );

  if (!bar_item || !bar_item->has_slider) return;

  CGPoint point_in_window_coords = CGPointZero;
  if (bar_item && window)
    point_in_window_coords = event_point_in_window_coords(bar_item, window, point);

  bar_item_on_drag(bar_item, point_in_window_coords);

  if (bar_item->needs_update)
    bar_manager_refresh(&g_bar_manager, false);
}

static void event_mouse_entered(void* context) {
  bar_manager_handle_mouse_entered_window(&g_bar_manager,
                                            get_wid_from_cg_event(context),
                                            CGEventGetLocation(context)  );
}

static void event_mouse_exited(void* context) {
  bar_manager_handle_mouse_exited_window(&g_bar_manager,
                                           get_wid_from_cg_event(context),
                                           CGEventGetLocation(context)  );
}

#define SCROLL_TIMEOUT 150000000
static struct scroll_info {
  uint64_t timestamp;
  // Accumulated along the axis the bar runs on (see event_mouse_scrolled).
  int delta;
  CGPoint point;
  uint32_t wid;
  uint32_t modifier;
} g_scroll_info[2];

static char event_scroll_position(uint32_t wid, CGPoint point) {
  struct bar* scroll_bar = bar_manager_get_bar_by_wid(&g_bar_manager, wid);
  struct bar_item* bar_item = bar_manager_get_item_by_wid(&g_bar_manager,
                                                          wid,
                                                          NULL           );
  if (!bar_item || bar_item->type == BAR_COMPONENT_GROUP)
    bar_item = bar_manager_get_item_by_point(&g_bar_manager, point, NULL);
  struct popup* scroll_popup = bar_manager_get_popup_by_wid(&g_bar_manager, wid);
  struct bar* popup_bar = scroll_popup && scroll_popup->slot >= 1
                          ? bar_manager_find_bar_by_slot(&g_bar_manager,
                                                         scroll_popup->slot)
                          : NULL;
  if (scroll_bar) {
    return g_bar_manager.configs[scroll_bar->config].position;
  } else if (bar_item) {
    return g_bar_manager.configs[bar_item->config].position;
  } else if (popup_bar) {
    return g_bar_manager.configs[popup_bar->config].position;
  }
  return bar_manager_active_config(&g_bar_manager)->position;
}

static void event_deliver_scroll(struct scroll_info* scroll, bool continuous) {
  uint32_t wid = scroll->wid;
  int scroll_delta = scroll->delta;
  uint32_t modifier_keys = scroll->modifier;
  scroll->delta = 0;

  struct bar* scroll_bar = bar_manager_get_bar_by_wid(&g_bar_manager, wid);
  struct bar_item* bar_item = bar_manager_get_item_by_wid(&g_bar_manager,
                                                          wid,
                                                          NULL           );
  if (!bar_item || bar_item->type == BAR_COMPONENT_GROUP)
    bar_item = bar_manager_get_item_by_point(&g_bar_manager, scroll->point, NULL);
  struct popup* scroll_popup = bar_manager_get_popup_by_wid(&g_bar_manager, wid);

  if (!bar_item) {
    if (scroll_bar) {
      // Handle global mouse scrolled event
      if (scroll_bar->mouse_over
          && !bar_manager_mouse_over_any_popup(&g_bar_manager)) {
        bar_manager_handle_mouse_scrolled_global(&g_bar_manager,
                                                 scroll_delta,
                                                 scroll_bar->adid,
                                                 modifier_keys,
                                                 continuous      );
      }
      return;
    }

    if (scroll_popup) {
      // Handle global mouse scrolled event
      if (scroll_popup->mouse_over
          && !bar_manager_mouse_over_any_bar(&g_bar_manager)) {
        bar_manager_handle_mouse_scrolled_global(&g_bar_manager,
                                                 scroll_delta,
                                                 scroll_popup->slot >= 1 ? (scroll_popup->slot - 1) / BAR_CONFIG_MAX + 1 : 0,
                                                 modifier_keys,
                                                 continuous      );
      }
      return;
    }
  }

  bar_item_on_scroll(bar_item, scroll_delta, modifier_keys, continuous);

  if (bar_item && bar_item->needs_update)
    bar_manager_refresh(&g_bar_manager, false);
}

static void event_mouse_scrolled(void* context) {
  CGPoint point = CGEventGetLocation(context);
  uint32_t wid = get_wid_from_cg_event(context);
  char position = event_scroll_position(wid, point);
  bool vertical = position == BAR_SIDE_LEFT
                  || position == BAR_SIDE_RIGHT;
  // CGEventTypes.h: Axis1 is the vertical wheel, Axis2 the horizontal one.
  // Read the wheel along the bar's axis: a side bar takes the vertical wheel
  // (no horizontal gesture needed, CHANGELOG 2.30.0). A horizontal bar
  // prefers the horizontal wheel but falls back to the vertical one, so a
  // normal mouse wheel still scrolls it.
  int axis1 = (int)CGEventGetIntegerValueField(context,
                                              kCGScrollWheelEventDeltaAxis1);
  int axis2 = (int)CGEventGetIntegerValueField(context,
                                              kCGScrollWheelEventDeltaAxis2);
  int scroll_delta = vertical ? axis1 : (axis2 ? axis2 : axis1);
  // Continuous means pixel-based scrolling, not necessarily trackpad hardware.
  bool continuous = CGEventGetIntegerValueField(context,
                      kCGScrollWheelEventIsContinuous) != 0;
  uint64_t event_time = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
  struct scroll_info* other = &g_scroll_info[!continuous];

  // A mode that stops producing events must not strand an eligible batch.
  if (other->timestamp + 2*SCROLL_TIMEOUT < event_time) {
    other->delta = 0;
  } else if (other->delta
             && other->timestamp + SCROLL_TIMEOUT <= event_time) {
    event_deliver_scroll(other, !continuous);
    other->timestamp = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
  }

  struct scroll_info* current = &g_scroll_info[continuous];
  if (current->timestamp + 2*SCROLL_TIMEOUT < event_time)
    current->delta = 0;

  // Another mode may flush this batch after the pointer has moved.
  current->point = point;
  current->wid = wid;
  current->modifier = CGEventGetFlags(context);
  current->delta += scroll_delta;
  if (current->timestamp + SCROLL_TIMEOUT > event_time) return;

  current->timestamp = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
  event_deliver_scroll(current, continuous);
}


static void event_volume_changed(void* context) {
  bar_manager_handle_volume_change(&g_bar_manager, context);
}

static void event_wifi_changed(void* context) {
  bar_manager_handle_wifi_change(&g_bar_manager, (char*)context);
}

static void event_brightness_changed(void* context) {
  bar_manager_handle_brightness_change(&g_bar_manager, *(float*)context);
}

static void event_power_source_changed(void* context) {
  bar_manager_handle_power_source_change(&g_bar_manager, (char*)context);
}

static void event_battery_changed(void* context) {
  bar_manager_handle_battery_change(&g_bar_manager, (char*)context);
}

static void event_media_changed(void* context) {
  bar_manager_handle_media_change(&g_bar_manager, (char*)context);
}

static void event_cover_changed(void* context) {
  bar_manager_handle_media_cover_change(&g_bar_manager, (CGImageRef)context);
}

static void event_space_windows_changed(void* context) {
  bar_manager_handle_space_windows_change(&g_bar_manager, (char*)context);
}

static void event_hotload(void* context) {
  bar_manager_destroy(&g_bar_manager);
  bar_manager_init(&g_bar_manager);
  bar_manager_begin(&g_bar_manager);
  exec_config_file();
}

typedef void callback_type(void*);
static callback_type* event_handler[] = {
  [APPLICATION_FRONT_SWITCHED] = event_application_front_switched,
  [SPACE_CHANGED]              = event_space_changed,
  [DISPLAY_ADDED]              = event_display_membership_changed,
  [DISPLAY_REMOVED]            = event_display_membership_changed,
  [DISPLAY_MOVED]              = event_display_membership_changed,
  [DISPLAY_RESIZED]            = event_display_membership_changed,
  [DISPLAY_CHANGED]            = event_display_changed,
  [MOUSE_UP]                   = event_mouse_up,
  [MOUSE_DRAGGED]              = event_mouse_dragged,
  [MOUSE_ENTERED]              = event_mouse_entered,
  [MOUSE_EXITED]               = event_mouse_exited,
  [MOUSE_SCROLLED]             = event_mouse_scrolled,
  [VOLUME_CHANGED]             = event_volume_changed,
  [WIFI_CHANGED]               = event_wifi_changed,
  [BRIGHTNESS_CHANGED]         = event_brightness_changed,
  [POWER_SOURCE_CHANGED]       = event_power_source_changed,
  [MEDIA_CHANGED]              = event_media_changed,
  [COVER_CHANGED]              = event_cover_changed,
  [DISTRIBUTED_NOTIFICATION]   = event_distributed_notification,
  [MENU_BAR_HIDDEN_CHANGED]    = event_menu_bar_hidden_changed,
  [MENU_BAR_REVEAL_CHANGED]    = event_menu_bar_reveal_changed,
  [SYSTEM_WOKE]                = event_system_woke,
  [SYSTEM_WILL_SLEEP]          = event_system_will_sleep,
  [SPACE_RECONCILE]            = event_space_reconcile,
  [SHELL_REFRESH]              = event_shell_refresh,
  [ANIMATOR_REFRESH]           = event_animator_refresh,
  [MACH_MESSAGE]               = event_mach_message,
  [HOTLOAD]                    = event_hotload,
  [SPACE_WINDOWS_CHANGED]      = event_space_windows_changed,
  [BATTERY_CHANGED]            = event_battery_changed,
};


static void event_execute(struct event* event) {
  if (!event) return;
  if (event->type < 0
      || event->type >= (enum event_type)(sizeof(event_handler)
                                           / sizeof(event_handler[0]))) {
    return;
  }
  if (!event_handler[event->type]) return;
  if (g_space_management_mode != 1 && event->type != SPACE_CHANGED) {
    bar_manager_poll_active_display(&g_bar_manager);
  }
  event_handler[event->type](event->context);
  windows_unfreeze();
}

void event_post(struct event* event) {
  if (event->type == EVENT_TYPE_UNKNOWN) return;

  if (pthread_main_np() == 0) {
    dispatch_sync(dispatch_get_main_queue(), ^{ event_execute(event); });
  } else event_execute(event); 
}
