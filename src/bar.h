#pragma once
#include "bar_item.h"
#include "misc/helpers.h"
#include "window.h"

#define BAR_CONFIG_MAX 4

struct bar {
  bool shown;
  bool hidden;
  bool mouse_over;

  uint32_t sid;
  uint64_t dsid;
  uint32_t did;
  uint32_t adid;
  uint32_t config;
  // The level bar_order_item_windows last applied to the bar's windows.
  uint32_t window_level;

  struct window window;
};

struct bar *bar_create(uint32_t did, uint32_t adid, uint32_t config);

static inline uint32_t bar_window_slot(struct bar* bar) {
  return (bar->adid - 1) * BAR_CONFIG_MAX + bar->config + 1;
}
void bar_destroy(struct bar* bar);
void bar_set_hidden(struct bar* bar, bool hidden);
void bar_calculate_bounds(struct bar* bar);
void bar_resize(struct bar* bar);
void bar_draw(struct bar* bar, bool forced);
void bar_order_item_windows(struct bar* bar);
void bar_update_window_level(struct bar* bar);

bool bar_draws_item(struct bar* bar, struct bar_item* bar_item);
CGPoint bar_rotation_local_point(struct bar_item* bar_item, struct window* window, const struct bar_geometry* geometry, CGPoint point_in_window);

void bar_change_space(struct bar* bar, uint64_t dsid);
