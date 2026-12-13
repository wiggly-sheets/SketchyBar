#pragma once
#include "bar.h"
#include "bar_item.h"
#include "animation.h"
#include "tooltip.h"
#include "display_selection.h"
#include "display_layout.h"
#include "bar_geometry.h"

struct volume_info;

#define CLOCK_CALLBACK(name) void name(CFRunLoopTimerRef timer, void *context)
typedef CLOCK_CALLBACK(clock_callback);

#define DISPLAY_MAIN_PATTERN 0
#define DISPLAY_ALL_PATTERN  UINT32_MAX

#define TOPMOST_LEVEL_WINDOW 'w'
#define TOPMOST_LEVEL_MENU   'm'
#define TOPMOST_LEVEL_ALL    'a'

// Mask bit for a 1-based sid/adid index. Indices at or past 32 have no
// representable bit and yield 0 instead of an out-of-range shift.
static inline uint32_t bar_mask_for_index(uint32_t index) {
  return index < 32 ? (1u << index) : 0;
}

// In-place removal of one element, then shrink. Returns the new array
// pointer, or NULL when the last element was removed.
static inline void* bar_array_remove_at(void* array, uint32_t index,
                                        uint32_t count, size_t elem_size) {
  if (!array || index >= count) return array;
  if (count > 1) {
    memmove((char*)array + (size_t)index * elem_size,
            (char*)array + (size_t)(index + 1) * elem_size,
            (size_t)(count - index - 1) * elem_size);
  }
  if (count == 1) {
    free(array);
    return NULL;
  }
  return realloc(array, (size_t)(count - 1) * elem_size);
}

struct bar_manager {
  CFRunLoopTimerRef clock;
  // Cursor-bridge poll while the pointer rests between a popup host and the
  // popup; owned by hover.c.
  CFRunLoopTimerRef bridge_timer;
  CFRunLoopTimerContext bridge_timer_context;

  bool frozen;
  bool sleeps;
  bool shadow;
  bool sticky;
  bool font_smoothing;
  bool any_bar_hidden;
  bool needs_ordering;
  bool might_need_clipping;
  bool bar_needs_update;
  bool bar_needs_resize;
  bool display_recovery_scheduled;

  struct display_selection topmost;
  char topmost_level;
  struct display_selection show_in_fullscreen;

  uint32_t displays;
  char position;
  // Degrees the bar items turn by on a side bar; 0 leaves them upright.
  int label_rotation;

  int margin;
  uint32_t blur_radius;
  uint32_t notch_width;
  uint32_t notch_offset;
  uint32_t notch_display_height;
  uint32_t active_adid;
  uint32_t space_change_adid;

  struct bar** bars;
  uint32_t bar_count;
  uint32_t active_displays;

  struct bar_item** bar_items;
  struct bar_item default_item;
  uint32_t bar_item_count;

  struct background background;
  struct custom_events custom_events;

  struct animator animator;
  struct tooltip tooltip;
  struct image current_artwork;
};

void bar_manager_init(struct bar_manager* bar_manager);
void bar_manager_begin(struct bar_manager* bar_manager);
void bar_manager_reset(struct bar_manager* bar_manager);

struct bar_item* bar_manager_create_item(struct bar_manager* bar_manager);
void bar_manager_remove_item(struct bar_manager* bar_manager, struct bar_item* bar_item);
void bar_manager_move_item(struct bar_manager* bar_manager, struct bar_item* item, struct bar_item* reference, bool before);
void bar_manager_handle_notification(struct bar_manager* bar_manager, struct notification* notification);

void bar_manager_animator_refresh(struct bar_manager* bar_manager, uint64_t time);
void bar_manager_update(struct bar_manager* bar_manager, bool forced);
void bar_manager_update_space_components(struct bar_manager* bar_manager, bool forced);
bool bar_manager_set_margin(struct bar_manager* bar_manager, int margin);
bool bar_manager_set_y_offset(struct bar_manager* bar_manager, int y_offset);
bool bar_manager_set_bar_height(struct bar_manager* bar_manager, int height);
bool bar_manager_set_background_blur(struct bar_manager* bar_manager, uint32_t radius);
bool bar_manager_position_valid(char pos);
bool bar_manager_set_position(struct bar_manager* bar_manager, char pos);
bool bar_manager_set_label_rotation(struct bar_manager* bar_manager, int degrees);
bool bar_manager_set_spaces(struct bar_manager* bar_manager, bool value);
bool bar_manager_set_spaces_for_all_displays(struct bar_manager* bar_manager, bool value);
bool bar_manager_set_displays(struct bar_manager* bar_manager, uint32_t displays);
bool bar_manager_set_hidden(struct bar_manager* bar_manager, uint32_t sid, bool hidden);
bool bar_manager_set_topmost(struct bar_manager* bar_manager, char level, uint32_t selector, bool topmost);
bool bar_manager_topmost_active(struct bar_manager* bar_manager, uint32_t selector);
bool bar_manager_show_in_fullscreen_active(struct bar_manager* bar_manager, uint32_t selector);
bool bar_manager_set_sticky(struct bar_manager *bar_manager, bool sticky);
bool bar_manager_set_shadow(struct bar_manager* bar_manager, bool shadow);
bool bar_manager_set_font_smoothing(struct bar_manager* bar_manager, bool smoothing);
bool bar_manager_set_show_in_fullscreen(struct bar_manager* bar_manager, uint32_t selector, bool show_in_fullscreen);
bool bar_manager_bar_belongs_on_space(struct bar_manager* bar_manager, struct bar* bar, uint64_t dsid);
uint32_t bar_manager_window_level(struct bar_manager* bar_manager, struct bar* bar);

// Defined here (lifetime) and shared with display_layout.c.
struct bar* bar_manager_create_bar(struct bar_manager* bar_manager, struct display_target target);
void bar_manager_update_active_displays(struct bar_manager* bar_manager);
void bar_manager_reset_bar_association(struct bar_manager* bar_manager);

bool bar_manager_set_notch_width(struct bar_manager* bar_manager, uint32_t width);
bool bar_manager_set_notch_offset(struct bar_manager* bar_manager, uint32_t offset);
bool bar_manager_set_notch_display_height(struct bar_manager* bar_manager, uint32_t offset);
void bar_manager_sort(struct bar_manager* bar_manager, struct bar_item** ordering, uint32_t count);

struct bar_item* bar_manager_get_item_by_point(struct bar_manager* bar_manager, CGPoint point, struct window** window_out);
struct bar* bar_manager_get_bar_by_point(struct bar_manager* bar_manager, CGPoint point);
struct popup* bar_manager_get_popup_by_point(struct bar_manager* bar_manager, CGPoint point);
struct bar_item* bar_manager_get_item_by_wid(struct bar_manager* bar_manager, uint32_t wid, struct window** window_out);
struct popup* bar_manager_get_popup_by_wid(struct bar_manager* bar_manager, uint32_t wid);
struct bar* bar_manager_get_bar_by_wid(struct bar_manager* bar_manager, uint32_t wid);
struct bar* bar_manager_find_bar_by_adid(struct bar_manager* bar_manager, uint32_t adid);
struct bar* bar_manager_tooltip_bar(struct bar_manager* bar_manager);
int bar_manager_get_item_index_for_name(struct bar_manager* bar_manager, char* name);
bool bar_manager_mouse_over_any_popup(struct bar_manager* bar_manager);
bool bar_manager_mouse_over_any_bar(struct bar_manager* bar_manager);

void bar_manager_freeze(struct bar_manager* bar_manager);
void bar_manager_unfreeze(struct bar_manager* bar_manager);

void bar_manager_display_changed(struct bar_manager* bar_manager);
void bar_manager_display_resized(struct bar_manager* bar_manager, uint32_t did);
void bar_manager_display_moved(struct bar_manager* bar_manager, uint32_t did);
void bar_manager_display_removed(struct bar_manager* bar_manager, uint32_t did);
void bar_manager_display_added(struct bar_manager* bar_manager, uint32_t did);
void bar_manager_refresh(struct bar_manager* bar_manager, bool forced);
void bar_manager_resize(struct bar_manager* bar_manager);

void bar_manager_poll_active_display(struct bar_manager* bar_manager);
void bar_manager_clear_mouse_over(struct bar_manager* bar_manager);
void bar_manager_handle_mouse_entered_global(struct bar_manager* bar_manager);
void bar_manager_handle_mouse_exited_global(struct bar_manager* bar_manager);
void bar_manager_handle_mouse_scrolled_global(struct bar_manager* bar_manager, int scroll_delta, uint32_t did, uint32_t modifier);
void bar_manager_handle_mouse_entered(struct bar_manager* bar_manager, struct bar_item* bar_item, struct window* window);
void bar_manager_handle_mouse_exited(struct bar_manager* bar_manager, struct bar_item* bar_item);
void bar_manager_handle_front_app_switch(struct bar_manager* bar_manager, char* info);
void bar_manager_handle_display_change(struct bar_manager* bar_manager);
void bar_manager_handle_menu_bar_reveal(struct bar_manager* bar_manager);
void bar_manager_handle_system_woke(struct bar_manager* bar_manager);
void bar_manager_handle_system_will_sleep(struct bar_manager* bar_manager);
void bar_manager_handle_volume_change(struct bar_manager* bar_manager, struct volume_info* volume);
void bar_manager_handle_wifi_change(struct bar_manager* bar_manager, char* ssid);
void bar_manager_handle_brightness_change(struct bar_manager* bar_manager, float brightness);
void bar_manager_handle_power_source_change(struct bar_manager* bar_manager, char* state);
void bar_manager_handle_battery_change(struct bar_manager* bar_manager, char* state);
void bar_manager_handle_media_change(struct bar_manager* bar_manager, char* info);
void bar_manager_handle_media_cover_change(struct bar_manager* bar_manager, CGImageRef image);
void bar_manager_handle_space_windows_change(struct bar_manager* bar_manager, char* info);
void bar_manager_custom_events_trigger(struct bar_manager* bar_manager, char* name, struct env_vars* env_vars);

void bar_manager_destroy(struct bar_manager* bar_manager);

void bar_manager_serialize(struct bar_manager* bar_manager, FILE* rsp);
