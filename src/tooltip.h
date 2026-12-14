#pragma once
#include "text.h"
#include "window.h"

struct bar_item;

struct tooltip {
  struct bar_item* host;
  // Window slot of the host window the tooltip was shown for,
  // passed explicitly by the caller at show time. Stored because a
  // later relayout moves the window; 0 = unresolved (legacy/fallback
  // paths).
  uint32_t slot;
  CGRect anchor;

  struct text text;
  struct window window;
};

void tooltip_init(struct tooltip* tooltip);
void tooltip_destroy(struct tooltip* tooltip);
void tooltip_show(struct tooltip* tooltip, struct bar_item* host,
                  CGRect anchor, uint32_t slot);
void tooltip_hide(struct tooltip* tooltip);
