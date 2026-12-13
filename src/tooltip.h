#pragma once
#include "text.h"
#include "window.h"

struct bar_item;

struct tooltip {
  struct bar_item* host;
  // Arrangement index of the host window the tooltip was shown for,
  // derived at show time while the anchor still equals that window's
  // origin. Stored because a later relayout moves the window and the
  // origin match would fail; 0 = unresolved (legacy/fallback paths).
  uint32_t adid;
  CGRect anchor;

  struct text text;
  struct window window;
};

void tooltip_init(struct tooltip* tooltip);
void tooltip_destroy(struct tooltip* tooltip);
void tooltip_show(struct tooltip* tooltip, struct bar_item* host, CGRect anchor);
void tooltip_hide(struct tooltip* tooltip);
