#pragma once
#include "misc/helpers.h"

struct bar;
struct bar_manager;
struct bar_item;

struct bar_geometry {
  bool vertical;
  bool rotated;
  CGFloat thickness;
  CGFloat cross_inset;
  enum bar_side side;
  // Normalized label rotation in degrees (0..359). Only 90 and 270 swap
  // the stack extents; other values are rejected by the setter.
  int rotation;
};

void bar_manager_item_extent(struct bar_item* bar_item, const struct bar_geometry* geometry, CGFloat* along, CGFloat* cross, CGFloat* advance);
struct bar_geometry bar_manager_resolve_geometry(struct bar_manager* bar_manager, struct bar* bar);
uint32_t bar_manager_length_for_bar_side(struct bar_manager* bar_manager, struct bar* bar, char slot, const struct bar_geometry* geometry);
