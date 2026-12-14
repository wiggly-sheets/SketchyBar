#include <stddef.h>

#include "bar_manager.h"
#include "bar.h"
#include "bar_item.h"
#include "event.h"
#include "misc/env_vars.h"
#include "misc/helpers.h"
#include "wifi.h"
#include "volume.h"
#include "power.h"
#include "media.h"
#include "app_windows.h"
#include "hover.h"
#include "workspace.h"

static CLOCK_CALLBACK(clock_handler) {
  struct event event = { NULL, SHELL_REFRESH };
  event_post(&event);
}

void bar_manager_init(struct bar_manager* bar_manager) {
  bar_manager->bridge_timer = NULL;
  bar_manager->bridge_timer_context = (CFRunLoopTimerContext) { 0, NULL, NULL, NULL, NULL };
  bar_manager->font_smoothing = false;
  bar_manager->any_bar_hidden = false;
  bar_manager->needs_ordering = false;
  bar_manager->bar_needs_update = false;
  bar_manager->bars = NULL;
  bar_manager->bar_count = 0;
  bar_manager->bar_items = NULL;
  bar_manager->bar_item_count = 0;
  bar_manager->displays = DISPLAY_ALL_PATTERN;
  struct bar_config* config = &bar_manager->configs[0];
  config->position = BAR_SIDE_TOP;
  config->label_rotation = 0;
  bar_manager->shadow = false;
  config->blur_radius = 0;
  config->margin = 0;
  bar_manager->config_count = 1;
  bar_manager->active_config = 0;
  bar_manager->frozen = false;
  bar_manager->sleeps = false;
  bar_manager->display_recovery_scheduled = false;
  bar_manager->topmost = (struct display_selection) {0};
  bar_manager->topmost_level = TOPMOST_LEVEL_ALL;
  config->notch_width = 200;
  config->notch_offset = 0;
  config->notch_display_height = 0;
  bar_manager_update_active_display(bar_manager);
  bar_manager->space_change_adid = 0;
  bar_manager->might_need_clipping = false;

  bar_manager->sticky = true;

  bar_manager->show_in_fullscreen = (struct display_selection) {0};

  image_init(&bar_manager->current_artwork);
  background_init(&config->background);
  config->background.bounds.size.height = 25;
  config->background.overrides_height = true;
  config->background.padding_left = 20;
  config->background.padding_right = 20;

  color_set_hex(&config->background.border_color, 0xffff0000);
  color_set_hex(&config->background.color, 0x44000000);

  bar_item_init(&bar_manager->default_item, NULL);
  bar_item_set_name(&bar_manager->default_item, string_copy("defaults"));
  custom_events_init(&bar_manager->custom_events);

  animator_init(&bar_manager->animator);
  tooltip_init(&bar_manager->tooltip);

  int shell_refresh_frequency = 1;

  bar_manager->clock = CFRunLoopTimerCreate(NULL,
                                            CFAbsoluteTimeGetCurrent()
                                            + shell_refresh_frequency,
                                            shell_refresh_frequency,
                                            0,
                                            0,
                                            clock_handler,
                                            NULL                      );

  CFRunLoopAddTimer(CFRunLoopGetMain(),
                    bar_manager->clock,
                    kCFRunLoopCommonModes);
}

void bar_manager_sort(struct bar_manager* bar_manager, struct bar_item** ordering, uint32_t count) {
  int index = 0;
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    for (int j = 0; j < count; j++) {
      if (bar_manager->bar_items[i] == ordering[j]
          && bar_manager->bar_items[i] != ordering[index]) {
        bar_manager->bar_items[i] = ordering[index];
        index++;
        bar_item_needs_update(bar_manager->bar_items[i]);
        break;
      }
      else if (bar_manager->bar_items[i] == ordering[j]
               && bar_manager->bar_items[i] == ordering[index]) {
        index++;
        break;
      }
    }
  }
  bar_manager->needs_ordering = true;
}

int bar_manager_get_item_index_for_name(struct bar_manager* bar_manager, char* name) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    if (strcmp(bar_manager->bar_items[i]->name, name) == 0) {
      return i;
    }
  }
  return -1;
}

static int bar_manager_get_item_index_by_address(struct bar_manager* bar_manager, struct bar_item* bar_item) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    if (bar_manager->bar_items[i] == bar_item) {
      return i;
    }
  }
  return -1;
}

void bar_manager_move_item(struct bar_manager* bar_manager, struct bar_item* item, struct bar_item* reference, bool before) {
  // Moving an item relative to itself would leave a slot of the list unset.
  // An item or reference outside the list would corrupt the ordering.
  if (bar_manager->bar_item_count <= 0 || item == reference) return;
  int item_index = bar_manager_get_item_index_by_address(bar_manager, item);
  int reference_index = bar_manager_get_item_index_by_address(bar_manager, reference);
  if (item_index < 0 || reference_index < 0) return;

  struct bar_item* moved = item;
  memmove(&bar_manager->bar_items[item_index],
          &bar_manager->bar_items[item_index + 1],
          sizeof(struct bar_item*)*(bar_manager->bar_item_count - item_index - 1));
  if (item_index < reference_index) reference_index--;
  int insert_index = before ? reference_index : reference_index + 1;
  memmove(&bar_manager->bar_items[insert_index + 1],
          &bar_manager->bar_items[insert_index],
          sizeof(struct bar_item*)*(bar_manager->bar_item_count - insert_index - 1));
  bar_manager->bar_items[insert_index] = moved;

  bar_manager->needs_ordering = true;
}

void bar_manager_remove_item(struct bar_manager* bar_manager, struct bar_item* bar_item) {
  int item_index = bar_item
                   ? bar_manager_get_item_index_by_address(bar_manager, bar_item)
                   : -1;
  if (bar_manager->bar_item_count <= 0 || item_index < 0) return;

  if (bar_item->position == SLOT_POPUP) {
    for (int i = 0; i < bar_manager->bar_item_count; i++) {
      popup_remove_item(&bar_manager->bar_items[i]->popup, bar_item);
    }
  }
  bar_manager->bar_items = bar_array_remove_at(bar_manager->bar_items,
                                               (uint32_t)item_index,
                                               bar_manager->bar_item_count,
                                               sizeof(struct bar_item*));
  bar_manager->bar_item_count--;

  animator_cancel_within(&bar_manager->animator, bar_item, sizeof(struct bar_item));
  bar_item_destroy(bar_item, true);
  // The ordering chain ran through the removed item's windows.
  bar_manager->needs_ordering = true;
}

bool bar_manager_set_margin(struct bar_config* cfg, int margin) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  if (cfg->margin == margin) return false;
  cfg->margin = margin;
  bar_manager->bar_needs_resize = true;
  return true;
}

bool bar_manager_set_y_offset(struct bar_config* cfg, int y_offset) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  if (cfg->background.y_offset == y_offset) return false;
  cfg->background.y_offset = y_offset;
  bar_manager->bar_needs_resize = true;
  return true;
}

bool bar_manager_set_bar_height(struct bar_config* cfg, int height) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  bar_manager->bar_needs_resize |= background_set_height(&cfg->background, height);
  return bar_manager->bar_needs_resize;
}

bool bar_manager_set_background_blur(struct bar_config* cfg, uint32_t radius) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  if (cfg->blur_radius == radius) return false;
  cfg->blur_radius = radius;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (bar_manager->bars[i]->config != (uint32_t)(cfg - bar_manager->configs)) continue;
    window_set_blur_radius(&bar_manager->bars[i]->window, radius);
  }
  return false;
}

static char* format_bar_position(char position) {
  if (position == BAR_SIDE_BOTTOM) return "bottom";
  if (position == BAR_SIDE_LEFT) return "left";
  if (position == BAR_SIDE_RIGHT) return "right";
  return "top";
}

bool bar_manager_position_valid(char pos) {
  return pos == BAR_SIDE_TOP
      || pos == BAR_SIDE_BOTTOM
      || pos == BAR_SIDE_LEFT
      || pos == BAR_SIDE_RIGHT;
}

bool bar_manager_set_position(struct bar_manager* bar_manager, char pos) {
  if (!bar_manager_position_valid(pos)) return false;
  bool hide_all;
  uint32_t adid_mask;
  bar_manager_snapshot_hidden(bar_manager, &hide_all, &adid_mask);
  for (uint32_t i = 0; i < bar_manager->config_count; i++) {
    if (bar_manager->configs[i].position == pos) {
      bar_manager->active_config = i;
      return false;
    }
  }
  if (bar_manager->config_count >= BAR_CONFIG_MAX) return false;

  struct bar_config* active = bar_manager_active_config(bar_manager);
  uint32_t new_index = bar_manager->config_count;
  struct bar_config* created = &bar_manager->configs[new_index];
  created->label_rotation = active->label_rotation;
  created->margin = active->margin;
  created->blur_radius = active->blur_radius;
  created->notch_width = active->notch_width;
  created->notch_offset = active->notch_offset;
  created->notch_display_height = active->notch_display_height;
  background_init(&created->background);
  background_copy(&created->background, &active->background);
  created->position = pos;
  bar_manager->config_count++;
  bar_manager->active_config = new_index;

  struct display_target targets[32];
  uint32_t target_count = bar_manager_target_displays(bar_manager, targets);
  for (uint32_t i = 0; i < target_count; i++) {
    bar_manager->bars = (struct bar **) realloc(
                              bar_manager->bars,
                              sizeof(struct bar *) * (bar_manager->bar_count + 1));
    bool hidden = hide_all
                  || (targets[i].adid >= 1 && targets[i].adid <= 32
                      && (adid_mask & (1u << (targets[i].adid - 1))));
    bar_manager->bars[bar_manager->bar_count++] = bar_manager_create_bar(bar_manager, targets[i], new_index, hidden);
  }
  bar_manager_recompute_any_bar_hidden(bar_manager);

  bar_manager->bar_needs_resize = true;
  // Only a top bar is lifted over the menu bar strip, so the level can change.
  bar_manager->needs_ordering = true;
  return true;
}

bool bar_manager_set_label_rotation(struct bar_manager* bar_manager, int degrees) {
  // Normalize modulo 360 and accept only quarter turns: extent swapping and
  // the shadow inset are derived for 90/270 (see bar_layout_stack).
  int normalized = ((degrees % 360) + 360) % 360;
  if (normalized != 0 && normalized != 90 && normalized != 270) return false;
  struct bar_config* cfg = bar_manager_active_config(bar_manager);
  if (cfg->label_rotation == normalized) return false;
  cfg->label_rotation = normalized;
  // Turning the items changes how much stack each one takes.
  bar_manager->bar_needs_resize = true;
  bar_manager->needs_ordering = true;
  return true;
}

bool bar_manager_set_displays(struct bar_manager* bar_manager, uint32_t displays) {
  if (bar_manager->displays == displays) return false;
  bar_manager->displays = displays;

  // Reconcile keeps bars (and their item windows) whose display and
  // arrangement index are unchanged; only unmatched bars are destroyed and
  // new targets created. It also resets bar association, which the old
  // full reset did before recreating every bar. Kept bars need a resize:
  // under the main pattern a kept bar can move to a new display.
  bar_manager_reconcile_bars(bar_manager);
  bar_manager_update_shown(bar_manager);
  bar_manager->bar_needs_resize = true;
  return true;
}

bool bar_manager_set_shadow(struct bar_manager* bar_manager, bool shadow) {
  if (bar_manager->shadow == shadow) return false;
  bar_manager->shadow = shadow;
  bar_manager_reset(bar_manager);
  return true;
}

bool bar_manager_set_notch_width(struct bar_config* cfg, uint32_t width) {
  if (cfg->notch_width == width) return false;

  cfg->notch_width = width;
  return true;
}

bool bar_manager_set_notch_offset(struct bar_config* cfg, uint32_t offset) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  if (cfg->notch_offset == offset) return false;

  cfg->notch_offset = offset;
  bar_manager->bar_needs_resize = true;
  return true;
}

bool bar_manager_set_notch_display_height(struct bar_config* cfg, uint32_t offset) {
  struct bar_manager* bar_manager = (struct bar_manager *)((char *)cfg - offsetof(struct bar_manager, configs));
  if (cfg->notch_display_height == offset) return false;

  cfg->notch_display_height = offset;
  bar_manager->bar_needs_resize = true;
  return true;
}

bool bar_manager_set_font_smoothing(struct bar_manager* bar_manager, bool smoothing) {
  if (bar_manager->font_smoothing == smoothing) return false;
  bar_manager->font_smoothing = smoothing;
  return true;
}

uint32_t bar_manager_window_level(struct bar_manager* bar_manager, struct bar* bar) {
  if (!display_selection_matches(&bar_manager->topmost, bar))
    return kCGBackstopMenuLevel;

  if (bar_manager->topmost_level == TOPMOST_LEVEL_MENU)
    return kCGMainMenuWindowLevel;

  return bar_manager->topmost_level == TOPMOST_LEVEL_WINDOW
         ? kCGFloatingWindowLevel
         : kCGStatusWindowLevel;
}

bool bar_manager_topmost_active(struct bar_manager* bar_manager, uint32_t selector) {
  return display_selection_covers(bar_manager, &bar_manager->topmost, selector);
}

bool bar_manager_show_in_fullscreen_active(struct bar_manager* bar_manager, uint32_t selector) {
  return display_selection_covers(bar_manager, &bar_manager->show_in_fullscreen, selector);
}

bool bar_manager_bar_belongs_on_space(struct bar_manager* bar_manager, struct bar* bar, uint64_t dsid) {
  return SLSSpaceGetType(g_connection, dsid) != 4
         || display_selection_matches(&bar_manager->show_in_fullscreen, bar);
}

// Re-evaluates bar visibility against the spaces that are on screen right now.
// Without this a selector change only takes effect on the next space change.

bool bar_manager_set_show_in_fullscreen(struct bar_manager* bar_manager, uint32_t selector, bool show_in_fullscreen) {
  struct display_selection previous = bar_manager->show_in_fullscreen;
  display_selection_apply(bar_manager,
                          &bar_manager->show_in_fullscreen,
                          selector,
                          show_in_fullscreen               );

  if (display_selection_equal(&previous, &bar_manager->show_in_fullscreen))
    return false;

  bar_manager_update_shown(bar_manager);
  return true;
}

struct bar* bar_manager_find_bar_by_adid(struct bar_manager* bar_manager, uint32_t adid) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    // Slots can be NULL mid-reset; never dereference them.
    if (bar_manager->bars[i] && bar_manager->bars[i]->adid == adid)
      return bar_manager->bars[i];
  }
  return NULL;
}

struct bar* bar_manager_find_bar(struct bar_manager* bar_manager, uint32_t adid, uint32_t config) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (bar_manager->bars[i]
        && bar_manager->bars[i]->adid == adid
        && bar_manager->bars[i]->config == config)
      return bar_manager->bars[i];
  }
  return NULL;
}

struct bar* bar_manager_find_bar_by_slot(struct bar_manager* bar_manager, uint32_t slot) {
  if (slot < 1) return NULL;
  return bar_manager_find_bar(bar_manager,
                              (slot - 1) / BAR_CONFIG_MAX + 1,
                              (slot - 1) % BAR_CONFIG_MAX);
}

bool bar_manager_set_hidden(struct bar_manager *bar_manager, uint32_t adid, bool hidden) {
  // Bars exist only for selected arrangement indices, so bars[] is not
  // indexed by adid-1 (sparse setups like display=2,3 would hit the wrong
  // slot); find the bar by adid. Unmatched adid is a no-op: no state
  // reset, no popup close, no refresh claim.
  if (adid > 0 && !bar_manager_find_bar_by_adid(bar_manager, adid)) return false;

  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (adid == 0 || bar_manager->bars[i]->adid == adid)
      bar_set_hidden(bar_manager->bars[i], hidden);
  }

  // Aggregate over every bar: a targeted write must not report only that
  // bar's state while other bars stay hidden.
  bar_manager->any_bar_hidden = false;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    bar_manager->any_bar_hidden |= bar_manager->bars[i]->hidden;
  }

  if (hidden) {
    // Scope the close to the targeted bar: a targeted hide must not
    // close popups open on other displays. adid == 0 (no target) hides
    // every bar, so every popup closes. Same for the tooltip window.
    for (int i = 0; i < bar_manager->bar_item_count; i++) {
      struct popup* popup = &bar_manager->bar_items[i]->popup;
      if (!popup->drawing) continue;
      if (adid == 0
          || (popup->slot >= 1
              && (popup->slot - 1) / BAR_CONFIG_MAX + 1 == adid))
        popup_set_drawing(popup, false);
    }
    if (bar_manager->tooltip.window.id) {
      struct bar* tooltip_bar = bar_manager_tooltip_bar(bar_manager);
      if (adid == 0 || (tooltip_bar && tooltip_bar->adid == adid))
        tooltip_hide(&bar_manager->tooltip);
    }
  }

  bar_manager->bar_needs_update = true;
  return true;
}

bool bar_manager_set_topmost(struct bar_manager *bar_manager, char level, uint32_t selector, bool topmost) {
  if (selector == DISPLAY_SELECTOR_NONE) return false;

  struct display_selection previous = bar_manager->topmost;
  char previous_level = bar_manager->topmost_level;

  display_selection_apply(bar_manager, &bar_manager->topmost, selector, topmost);

  // The level is one setting for every display where topmost is on. A scoped
  // write that turns topmost on sets it, and one that turns it off leaves it.
  if (topmost) bar_manager->topmost_level = level;

  if (display_selection_equal(&previous, &bar_manager->topmost)
      && previous_level == bar_manager->topmost_level)
    return false;

  // The frame depends on the topmost match (menu bar / dock insets in
  // bar_get_frame), so resize; the level itself is applied per bar without
  // recreating any window. Association needs no reset: no item-to-bar
  // assignment changes, and the resize redraw rebuilds it where it differs.
  bar_manager->bar_needs_resize = true;
  for (int i = 0; i < bar_manager->bar_count; i++)
    bar_update_window_level(bar_manager->bars[i]);
  return true;
}

// Resolve the bar a visible tooltip belongs to from the slot stored
// at show time. The caller passes that slot explicitly when showing
// the tooltip (fresh show: the host window's slot; re-show: the slot
// stored when the tooltip was shown). Identity must not be
// re-derived from the anchor origin later: a relayout moves the host
// window, and its origin can sit outside every bar frame either way
// (shadow/y_offset overflow), so containment would miss it. Point
// containment remains only as a fallback for slot == 0 (unresolved).
struct bar* bar_manager_tooltip_bar(struct bar_manager* bar_manager) {
  // Stored slot is authoritative: a dead bar resolves NULL here rather
  // than falling through to point containment, which could name a
  // different bar and misdirect space/hide actions. All callers
  // already handle NULL. Point fallback only for unresolved slot 0.
  if (bar_manager->tooltip.slot > 0)
    return bar_manager_find_bar_by_slot(bar_manager,
                                        bar_manager->tooltip.slot);
  return bar_manager_get_bar_by_point(bar_manager,
                                      bar_manager->tooltip.anchor.origin);
}

bool bar_manager_set_sticky(struct bar_manager *bar_manager, bool sticky) {
  if (sticky == bar_manager->sticky) return false;

  bar_manager->sticky = sticky;
  // Move existing windows in place instead of destroying and recreating
  // every bar and item window. Windows created later read the new setting
  // in window_open, so only live windows need the move: each bar and its
  // per-display item windows, plus each popup window on its target bar.
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    window_set_all_spaces(&bar->window, sticky, bar->dsid);
    for (int j = 0; j < bar_manager->bar_item_count; j++) {
      struct window* window = bar_item_peek_window(bar_manager->bar_items[j],
                                                   bar_window_slot(bar));
      if (window) window_set_all_spaces(window, sticky, bar->dsid);
    }
  }
  for (int j = 0; j < bar_manager->bar_item_count; j++) {
    struct popup* popup = &bar_manager->bar_items[j]->popup;
    struct bar* popup_bar = popup->slot
                              ? bar_manager_find_bar_by_slot(bar_manager,
                                                             popup->slot)
                              : NULL;
    window_set_all_spaces(&popup->window, sticky, popup_bar ? popup_bar->dsid : 0);
  }
  // A visible tooltip window was opened under the old setting; move it
  // with the rest, resolving its display through the host window slot
  // (bar_manager_tooltip_bar). With no bar resolved there is no dsid to
  // move to, so hide it on sticky-off instead of leaving it on the
  // pseudo-space.
  if (bar_manager->tooltip.window.id) {
    struct bar* tooltip_bar = bar_manager_tooltip_bar(bar_manager);
    if (tooltip_bar) {
      window_set_all_spaces(&bar_manager->tooltip.window, sticky, tooltip_bar->dsid);
    } else if (!sticky) {
      tooltip_hide(&bar_manager->tooltip);
    } else {
      window_set_all_spaces(&bar_manager->tooltip.window, sticky, 0);
    }
  }
  bar_manager->needs_ordering = true;
  bar_manager->bar_needs_update = true;
  return true;
}

void bar_manager_freeze(struct bar_manager *bar_manager) {
  bar_manager->frozen = true;
}

void bar_manager_unfreeze(struct bar_manager *bar_manager) {
  bar_manager->frozen = false;
}

// associated_bar stores 1 << (adid - 1) (bar_item_append_associated_bar,
// bar_item.c) while the display/space masks use bar_mask_for_index ==
// 1 << adid. Shifting the mask down here is the single conversion site;
// every predicate below reads drawn-on through this helper.
static bool bar_item_drawn_on_bar(struct bar_item* bar_item, uint32_t adid) {
  return (bar_item->associated_bar & (bar_mask_for_index(adid) >> 1)) != 0;
}

static bool bar_manager_bar_needs_redraw(struct bar_manager* bar_manager, struct bar* bar) {
  if (bar_manager->bar_needs_update) return true;

  uint32_t bar_mask = bar_mask_for_index(bar->adid);
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    bool draws_item = bar_draws_item(bar, bar_item);

    bool regular_update = bar_item->needs_update
                          && draws_item;

    if (regular_update) return true;

    bool disabled_item_drawn_on_bar = !bar_item->drawing
                                      && (bar_item->associated_bar != 0);

    if (disabled_item_drawn_on_bar) return true;

    if (bar_item->ignore_association) continue;

    bool not_drawn_on_associated_display =
      (draws_item
       && (bar_item->associated_display > 0)
       && (bar_item->associated_display & bar_mask)
       && !bar_item_drawn_on_bar(bar_item, bar->adid))
      || (draws_item
          && bar_item->associated_to_active_display
          && bar_manager->active_adid == bar->adid
          && !bar_item_drawn_on_bar(bar_item, bar->adid));

    if (not_drawn_on_associated_display) return true;

    bool drawn_on_non_associated_display =
      (!bar_item->associated_to_active_display
       && (bar_item->associated_display > 0)
       && !(bar_item->associated_display & bar_mask)
       && bar_item_drawn_on_bar(bar_item, bar->adid))
      || (bar_item->drawing
       && bar_item->associated_to_active_display
       && bar_item_drawn_on_bar(bar_item, bar->adid)
       && (bar->adid != bar_manager->active_adid));

    if (drawn_on_non_associated_display) return true;

    if (bar_item->type == BAR_COMPONENT_SPACE) continue;

    bool drawn_on_non_associated_space = bar_item->associated_space > 0
                                         && !(bar_item->associated_space
                                              & bar_mask_for_index(bar->sid))
                                         && bar_item_drawn_on_bar(bar_item, bar->adid);

    if (drawn_on_non_associated_space) return true;

    bool not_drawn_on_associated_space = draws_item
                                         && bar_item->associated_space > 0
                                         && (bar_item->associated_space
                                             & bar_mask_for_index(bar->sid))
                                         && !bar_item_drawn_on_bar(bar_item, bar->adid);

    if (not_drawn_on_associated_space) return true;

  }
  return false;
}

static void bar_manager_clear_needs_update(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_item_count; i++)
    bar_manager->bar_items[i]->needs_update = false;

  bar_manager->needs_ordering = false;
  bar_manager->bar_needs_update = false;
}

void bar_manager_reset_bar_association(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_item_count; i++)
    bar_item_reset_associated_bar(bar_manager->bar_items[i]);
}

void bar_manager_refresh(struct bar_manager* bar_manager, bool forced) {
  // Nothing can be drawn while asleep or while the display list is empty.
  if (bar_manager->frozen || bar_manager->sleeps
      || !display_active_display_count()) return;
  if (forced) {
    bar_manager_reset_bar_association(bar_manager);
    for (int j = 0; j < bar_manager->bar_item_count; j++) {
      bar_item_needs_update(bar_manager->bar_items[j]);
    }
  }

  if (forced || bar_manager->bar_needs_resize) bar_manager_resize(bar_manager);

  for (int i = 0; i < bar_manager->bar_count; ++i) {
    if (forced
        || bar_manager_bar_needs_redraw(bar_manager, bar_manager->bars[i])) {
      bar_calculate_bounds(bar_manager->bars[i]);
      bar_draw(bar_manager->bars[i], false);
      if (bar_manager->needs_ordering) {
        bar_order_item_windows(bar_manager->bars[i]);
      }
    }
  }

  bar_manager_clear_needs_update(bar_manager);
}

// The level of a bar depends on whether the menu bar is revealed on its
// space, so re-apply the levels and the window order without redrawing.
void bar_manager_handle_menu_bar_reveal(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_count; ++i)
    bar_update_window_level(bar_manager->bars[i]);
}

void bar_manager_resize(struct bar_manager* bar_manager) {
  if (bar_manager->sleeps || !display_active_display_count()) return;
  for (int i = 0; i < bar_manager->bar_count; ++i)
    bar_resize(bar_manager->bars[i]);

  bar_manager->bar_needs_resize = false;
}

struct bar_item* bar_manager_create_item(struct bar_manager* bar_manager) {
  bar_manager->bar_items = (struct bar_item**) realloc(
                 bar_manager->bar_items,
                 sizeof(struct bar_item*) * (bar_manager->bar_item_count + 1));

  bar_manager->bar_item_count += 1;
  struct bar_item* bar_item = bar_item_create();
  bar_item_init(bar_item, &bar_manager->default_item);
  bar_item->config = bar_manager->active_config;
  bar_manager->bar_items[bar_manager->bar_item_count - 1] = bar_item;
  bar_manager->needs_ordering = true;
  return bar_item;
}

void bar_manager_update_space_components(struct bar_manager* bar_manager, bool forced) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (bar_item->type != BAR_COMPONENT_SPACE) continue;

    if (!bar_item->overrides_association) {
      uint32_t space = get_set_bit_position(bar_item->associated_space);
      uint32_t space_did = display_id_for_space(space);
      int arrangement = space_did ? display_arrangement(space_did) : 0;
      // Arrangement 0 (display missing mid-reconfiguration) and indices
      // past 31 have no safe mask bit; fall back to the sentinel bit 30
      // already used when the space has no display.
      bar_item->associated_display = (arrangement >= 1 && arrangement <= 31)
                                       ? (1u << arrangement)
                                       : (1u << 30);
    }
    for (int j = 0; j < bar_manager->bar_count; j++) {
      struct bar* bar = bar_manager->bars[j];
      if (bar->config != bar_item->config) continue;
      uint32_t did = bar->adid;

      if ((bar_mask_for_index(did)) & bar_item->associated_display) {
        uint32_t sid = bar->sid;
        if (sid == 0) continue;
        if ((!bar_item->selected || forced)
            && bar_item->associated_space & bar_mask_for_index(sid)) {
          bar_item->selected = true;
          bar_item->updates = true;
          env_vars_set(&bar_item->signal_env_vars,
                       string_copy("SELECTED"),
                       string_copy("true")             );
        }
        else if ((bar_item->selected || forced)
                 && !(bar_item->associated_space & bar_mask_for_index(sid))) {
          bar_item->selected = false;
          bar_item->updates = true;
          env_vars_set(&bar_item->signal_env_vars,
                       string_copy("SELECTED"),
                       string_copy("false")            );
        }
        else {
          bar_item->updates = false;
        }
      }
    }
  }
}

void bar_manager_animator_refresh(struct bar_manager* bar_manager, uint64_t time) {
  bar_manager_freeze(bar_manager);
  if (animator_update(&bar_manager->animator, time)) {
    bar_manager_unfreeze(bar_manager);

    if (bar_manager->bar_needs_resize) bar_manager_resize(bar_manager);
    bar_manager_refresh(bar_manager, false);
  }
  bar_manager_unfreeze(bar_manager);
}

void bar_manager_update(struct bar_manager* bar_manager, bool forced) {
  if ((bar_manager->frozen && !forced) || bar_manager->sleeps) return;

  if (forced) {
    bar_manager_handle_space_change(bar_manager, true);
    forced_network_event();
    forced_volume_event();
    forced_brightness_event();
    forced_power_event();
    forced_front_app_event();
    forced_media_change_event();
    forced_space_windows_event();
  }

  bool needs_refresh = false;
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    bar_item_update(bar_item, NULL, forced, NULL);

    if (bar_item->has_alias
        && bar_item_is_shown(bar_item)
        && alias_update(&bar_item->alias, false)) {
      bar_item_needs_update(bar_item);
      needs_refresh = true;
    }
  }

  if (needs_refresh || forced) bar_manager_refresh(bar_manager, forced);
}

static void bar_manager_begin_with_snapshot(struct bar_manager* bar_manager, bool hide_all, uint32_t adid_mask);

void bar_manager_reset(struct bar_manager* bar_manager) {
  bool hide_all;
  uint32_t adid_mask;
  bar_manager_snapshot_hidden(bar_manager, &hide_all, &adid_mask);
  bar_manager_reset_bar_association(bar_manager);
  // Phase 1: auxiliary teardown for every bar while bars[] is still
  // fully valid. Teardown resolves other bars through bars[] (tooltip
  // adid, popup identity); interleaving it with destroy/NULL below
  // would dereference NULL slots from later iterations.
  for (int i = 0; i < bar_manager->bar_count; i++) {
    bar_manager_teardown_dying_bar(bar_manager, bar_manager->bars[i]);
  }
  // Phase 2: remove item windows, destroy, NULL slots.
  for (int i = 0; i < bar_manager->bar_count; i++) {
    for (int j = 0; j < bar_manager->bar_item_count; j++) {
      struct bar_item* bar_item = bar_manager->bar_items[j];
      bar_item_remove_window(bar_item, bar_window_slot(bar_manager->bars[i]));
    }
    bar_destroy(bar_manager->bars[i]);
    bar_manager->bars[i] = NULL;
  }
  bar_manager->bar_count = 0;

  bar_manager_begin_with_snapshot(bar_manager, hide_all, adid_mask);
}

void bar_manager_snapshot_hidden(struct bar_manager* bar_manager, bool* hide_all, uint32_t* adid_mask) {
  *hide_all = bar_manager->bar_count > 0;
  *adid_mask = 0;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    if (!bar) { *hide_all = false; continue; }
    if (!bar->hidden) *hide_all = false;
    if (bar->hidden && bar->adid >= 1 && bar->adid <= 32)
      *adid_mask |= 1u << (bar->adid - 1);
  }
}

void bar_manager_recompute_any_bar_hidden(struct bar_manager* bar_manager) {
  bar_manager->any_bar_hidden = false;
  for (int i = 0; i < bar_manager->bar_count; i++)
    if (bar_manager->bars[i])
      bar_manager->any_bar_hidden |= bar_manager->bars[i]->hidden;
}

struct bar* bar_manager_create_bar(struct bar_manager* bar_manager, struct display_target target, uint32_t config, bool hidden) {
  struct bar* bar = bar_create(target.did, target.adid, config);
  if (hidden) bar_set_hidden(bar, true);
  return bar;
}

void bar_manager_update_active_display(struct bar_manager* bar_manager) {
  bar_manager->active_adid = display_active_display_adid();
}

static void bar_manager_begin_with_snapshot(struct bar_manager* bar_manager, bool hide_all, uint32_t adid_mask) {
  struct display_target targets[32];
  uint32_t target_count = bar_manager_target_displays(bar_manager, targets);

  uint32_t total = target_count * bar_manager->config_count;
  bar_manager->bars = (struct bar **) realloc(
                              bar_manager->bars,
                              sizeof(struct bar *) * total);
  bar_manager->bar_count = 0;

  for (uint32_t c = 0; c < bar_manager->config_count; c++) {
    for (uint32_t i = 0; i < target_count; i++) {
      bool hidden = hide_all
                    || (targets[i].adid >= 1 && targets[i].adid <= 32
                        && (adid_mask & (1u << (targets[i].adid - 1))));
      struct bar* bar = bar_manager_create_bar(bar_manager, targets[i], c, hidden);
      bar_manager->bars[bar_manager->bar_count++] = bar;
    }
  }

  bar_manager_recompute_any_bar_hidden(bar_manager);
  bar_manager_update_active_display(bar_manager);
  bar_manager->needs_ordering = true;
}

void bar_manager_begin(struct bar_manager* bar_manager) {
  bool hide_all;
  uint32_t adid_mask;
  bar_manager_snapshot_hidden(bar_manager, &hide_all, &adid_mask);
  bar_manager_begin_with_snapshot(bar_manager, hide_all, adid_mask);
}


void bar_manager_custom_events_trigger(struct bar_manager* bar_manager, char* name, struct env_vars* env_vars) {
  uint64_t flag = custom_events_get_flag_for_name(&bar_manager->custom_events,
                                                  name                       );

  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (bar_item->update_mask & flag)
      bar_item_update(bar_item, name, false, env_vars);
  }
}


void bar_manager_display_changed(struct bar_manager* bar_manager) {
  // Display events arrive inside the CoreGraphics reconfiguration callback.
  // Closing or ordering windows there can block in SkyLight, so reconcile on a
  // later main-queue turn.
  if (bar_manager->display_recovery_scheduled) return;
  bar_manager->display_recovery_scheduled = true;
  dispatch_async(dispatch_get_main_queue(), ^{
    bar_manager->display_recovery_scheduled = false;
    bar_manager_apply_display_layout(bar_manager, false);
    // This block runs after event_execute already unfroze, and refresh ->
    // resize -> window_apply_frame freezes again (bool guard, not a
    // refcount), so the block must commit its own transaction.
    windows_unfreeze();
  });
}




#define ACTIVE_DISPLAY_POLL_INTERVAL_NS (100 * 1000 * 1000)

void bar_manager_poll_active_display(struct bar_manager* bar_manager) {
  // Resolving the active display is a window server round trip. Animation and
  // scroll events arrive many times per second, so poll at a fixed interval
  // and let the next event pick up the change.
  static uint64_t last_poll = 0;
  uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
  if (last_poll + ACTIVE_DISPLAY_POLL_INTERVAL_NS > now) return;
  last_poll = now;

  uint32_t aadid = display_active_display_adid();
  if (aadid != bar_manager->active_adid) {
    bar_manager_handle_display_change(bar_manager);
  }
}

void bar_manager_handle_display_change(struct bar_manager* bar_manager) {
  bar_manager_update_active_display(bar_manager);
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  char adid_str[3];
  snprintf(adid_str, 3, "%d", bar_manager->active_adid);
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(adid_str));

  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_DISPLAY_CHANGE,
                                    &env_vars                        );

  bar_manager_refresh(bar_manager, false);
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_system_will_sleep(struct bar_manager* bar_manager) {
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_SYSTEM_WILL_SLEEP,
                                    NULL                                );
  animator_destroy_display_link(&bar_manager->animator);
  bar_manager->sleeps = true;
}

void bar_manager_handle_system_woke(struct bar_manager* bar_manager) {
  if (bar_manager->sleeps) {
    bar_manager->sleeps = false;

    // Sometimes the system wake notification precedes the display layout
    // changes, so we queue a second wake event slightly later.
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{
      usleep(500000);
      dispatch_async(dispatch_get_main_queue(), ^{
        struct event event = { NULL, SYSTEM_WOKE };
        event_post(&event);
      });
    });
  }

  bar_manager_apply_display_layout(bar_manager, true);
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_SYSTEM_WOKE,
                                    NULL                          );
}

void bar_manager_handle_notification(struct bar_manager* bar_manager, struct notification* notification) {
  char* name = custom_events_get_name_for_notification(&bar_manager->custom_events, notification->name);
  if (!name) {
    notification_destroy(notification);
    return;
  }

  struct env_vars env_vars;
  env_vars_init(&env_vars);
  if (notification->info) env_vars_set(&env_vars,
                                       string_copy("INFO"),
                                       string_copy(notification->info));

  bar_manager_custom_events_trigger(bar_manager, name, &env_vars);
  env_vars_destroy(&env_vars);
  notification_destroy(notification);
}

void bar_manager_destroy(struct bar_manager* bar_manager) {
  bar_manager_bridge_watch_stop(bar_manager);
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (bar_item->event_port) {
      mach_send_message(bar_item->event_port, "k", 2, false);
    }
  }

  while (bar_manager->bar_item_count > 0) {
    bar_manager_remove_item(bar_manager, bar_manager->bar_items[0]);
  }

  if (bar_manager->bar_items) free(bar_manager->bar_items);
  for (int i = 0; i < bar_manager->bar_count; i++) {
    bar_destroy(bar_manager->bars[i]);
  }

  bar_item_destroy(&bar_manager->default_item, false);

  // After every item (and popup item) is gone: removal cancels animations.
  animator_destroy(&bar_manager->animator);

  custom_events_destroy(&bar_manager->custom_events);
  for (uint32_t i = 0; i < bar_manager->config_count; i++)
    background_destroy(&bar_manager->configs[i].background);
  tooltip_destroy(&bar_manager->tooltip);

  if (bar_manager->bars) free(bar_manager->bars);
  CFRunLoopRemoveTimer(CFRunLoopGetMain(),
                       bar_manager->clock,
                       kCFRunLoopCommonModes);

  CFRunLoopTimerInvalidate(bar_manager->clock);
  CFRelease(bar_manager->clock);
  image_destroy(&bar_manager->current_artwork);
}

// topmost reports a selector, so the level needs its own field. It is derived
// from topmost_level rather than stored a second time.
static char* format_topmost_level(struct bar_manager* bar_manager) {
  if (!bar_manager->topmost.enabled
      && !bar_manager->topmost.enabled_keywords) return ARGUMENT_COMMON_VAL_OFF;
  if (bar_manager->topmost_level == TOPMOST_LEVEL_MENU) return ARGUMENT_MENU;
  if (bar_manager->topmost_level == TOPMOST_LEVEL_WINDOW) return ARGUMENT_WINDOW;
  // "on" round-trips: the setter maps it to TOPMOST_LEVEL_ALL, while "all"
  // went through evaluate_boolean_state and turned topmost off.
  return ARGUMENT_COMMON_VAL_ON;
}

void bar_manager_serialize(struct bar_manager* bar_manager, FILE* rsp) {
  char indent[] = { "\t" };
  char topmost[256];
  char show_in_fullscreen[256];
  display_selection_format(&bar_manager->topmost,
                           topmost,
                           sizeof(topmost)       );
  display_selection_format(&bar_manager->show_in_fullscreen,
                           show_in_fullscreen,
                           sizeof(show_in_fullscreen)       );

  struct bar_config* active = bar_manager_active_config(bar_manager);
  char positions[128] = "";
  for (uint32_t i = 0; i < bar_manager->config_count; i++) {
    if (i > 0) strcat(positions, ", ");
    strcat(positions, "\"");
    strcat(positions, format_bar_position(bar_manager->configs[i].position));
    strcat(positions, "\"");
  }

  fprintf(rsp, "{\n"
               "%s\"position\": \"%s\",\n"
               "%s\"positions\": [%s],\n"
               "%s\"label_rotation\": %d,\n"
               "%s\"topmost\": \"%s\",\n"
               "%s\"topmost_level\": \"%s\",\n"
               "%s\"sticky\": \"%s\",\n"
               "%s\"hidden\": \"%s\",\n"
               "%s\"shadow\": \"%s\",\n"
               "%s\"font_smoothing\": \"%s\",\n"
               "%s\"show_in_fullscreen\": \"%s\",\n"
               "%s\"blur_radius\": %u,\n"
               "%s\"margin\": %d,\n",
               indent, format_bar_position(active->position),
               indent, positions,
               indent, active->label_rotation,
               indent, topmost,
               indent, format_topmost_level(bar_manager),
               indent, format_bool(bar_manager->sticky),
               indent, format_bool(bar_manager->any_bar_hidden),
               indent, format_bool(bar_manager->shadow),
               indent, format_bool(bar_manager->font_smoothing),
               indent, show_in_fullscreen,
               indent, active->blur_radius,
               indent, active->margin         );

  background_serialize(&active->background, indent, rsp, false);

  fprintf(rsp, ",\n%s\"items\": [\n", indent);
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    char* escaped_name = escape_string(bar_manager->bar_items[i]->name);
    fprintf(rsp, "%s\t \"%s\"", indent, escaped_name ? escaped_name : "(null)");
    free(escaped_name);
    if (i < bar_manager->bar_item_count - 1) fprintf(rsp, ",\n");
  }
  fprintf(rsp, "\n%s]\n}\n", indent);
}
