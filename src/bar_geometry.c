#include "bar_geometry.h"
#include "bar_manager.h"
#include "bar.h"

// along/cross are display extents: horizontal along is the item length,
// vertical upright along is its height, vertical rotated along is its
// length (via bar_item_side_extents, whose flag means "length runs along
// the stack"). advance is the stack-step basis. Documented delta: the
// merge-base (6284ee8 bar.c:411-423) had explicit const-width branches on
// the vertical advance; the branch HEAD (0ca2f7e bar.c:530-533) removed
// them and advances by the side_extents along value, which honours const
// width only when custom_width > content length. This keeps the branch HEAD
// behavior for a vertical bar (advance == along) and the HEAD top_bottom
// get_length(false) basis for a horizontal one, where a const item below
// content length packs tighter while its frame keeps display length.

void bar_manager_item_extent(struct bar_item* bar_item, const struct bar_geometry* geometry, CGFloat* along, CGFloat* cross, CGFloat* advance) {
  int64_t stack_extent = 0;
  int64_t strip_extent = 0;
  bool length_along = !geometry->vertical || geometry->rotated;
  bar_item_side_extents(bar_item,
                        length_along,
                        &stack_extent,
                        &strip_extent);
  *along = (CGFloat)stack_extent;
  *cross = (CGFloat)strip_extent;
  *advance = geometry->vertical ? (CGFloat)stack_extent
                                : (CGFloat)bar_item_get_length(bar_item, false);
}

struct bar_geometry bar_manager_resolve_geometry(struct bar_manager* bar_manager, struct bar* bar) {
  bool vertical = bar_manager->position == BAR_SIDE_LEFT
                  || bar_manager->position == BAR_SIDE_RIGHT;
  int rotation = ((bar_manager->label_rotation % 360) + 360) % 360;
  bool rotated = vertical && (rotation == 90 || rotation == 270);
  CGFloat thickness = bar_manager->background.bounds.size.height;
  CGFloat cross_inset = 0;
  if (vertical) {
    // HEAD (bar.c left_right, git show HEAD:src/bar.c:496-499) used the same
    // height minus both paddings with a >= 0 clamp, so defaults (height 25,
    // 20+20) already gave a zero-width strip and zero-width item windows.
    // Keep that formula but cap the padding sum at height - 1 so the strip
    // stays at least 1pt wide (height 0 stays 0). Cross inset still clamps
    // at >= 0 only.
    int64_t height = (int64_t)bar_manager->background.bounds.size.height;
    int64_t padding = (int64_t)bar_manager->background.padding_left
                      + bar_manager->background.padding_right;
    int64_t max_padding = height > 0 ? height - 1 : 0;
    if (padding > max_padding) padding = max_padding;
    int64_t strip = height - padding;
    thickness = strip > 0 ? (CGFloat)strip : 0;
    cross_inset = bar_manager->background.padding_left > 0
                  ? (CGFloat)bar_manager->background.padding_left
                  : 0;
  } else if (bar) {
    thickness = bar->window.frame.size.height;
  }
  return (struct bar_geometry) { vertical,
                                    rotated,
                                    thickness,
                                    cross_inset,
                                    (enum bar_side)bar_manager->position,
                                    rotation };
}

uint32_t bar_manager_length_for_bar_side(struct bar_manager* bar_manager, struct bar* bar, char slot, const struct bar_geometry* geometry) {
  uint32_t total_length = 0;
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (bar_item->position == slot
        && bar_item->type != BAR_COMPONENT_GROUP
        && bar_draws_item(bar, bar_item)        ) {
      CGFloat along = 0;
      CGFloat cross = 0;
      CGFloat advance = 0;
      bar_manager_item_extent(bar_item, geometry, &along, &cross, &advance);

      // On a side bar the width is the cross-axis size, so it never stands in
      // for stack space and the paddings always apply. The total sums the
      // advance extent, matching HEAD: horizontal get_length(false) basis,
      // vertical side_extents along value (see bar_manager_item_extent).
      int padding = (!geometry->vertical && bar_item->has_const_width)
                    ? 0
                    : bar_item->background.padding_left
                      + bar_item->background.padding_right;

      total_length += (uint32_t)advance + padding;
    }
  }
  return total_length;
}
