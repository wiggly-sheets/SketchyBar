#include "group.h"
#include "bar.h"
#include "bar_manager.h"

// Axis comes from the container (vertical param): a side bar stacks along
// y, a vertical popup stacks along y, everything else along x.
static struct bar_item* group_get_first_member(struct group* group, struct bar* bar, bool vertical) {
  if (group->num_members == 1) return NULL;

  int min = INT32_MAX;
  struct bar_item* first_item = NULL;

  for (int i = 1; i < group->num_members; i++) {
    struct bar_item* member = group->members[i];
    if (bar_draws_item(bar, member)) {
      struct window* window = bar_item_peek_window(member, bar_window_slot(bar));
      if (!window) continue;
      int origin = vertical ? window->origin.y : window->origin.x;
      if (origin < min) {
        min = origin;
        first_item = member;
      }
    }
  }

  return first_item;
}

static struct bar_item* group_get_last_member(struct group* group, struct bar* bar, bool vertical) {
  if (group->num_members == 1) return NULL;

  int max = INT32_MIN;
  struct bar_item* last_item = NULL;

  for (int i = 1; i < group->num_members; i++) {
    struct bar_item* member = group->members[i];
    if (bar_draws_item(bar, member)) {
      struct window* window = bar_item_peek_window(member, bar_window_slot(bar));
      if (!window) continue;
      int end = vertical ? window->origin.y + window->frame.size.height
                         : window->origin.x + window->frame.size.width;
      if (end > max) {
        max = end;
        last_item = member;
      }
    }
  }

  return last_item;
}

struct group* group_create() {
  struct group* group = malloc(sizeof(struct group));
  memset(group, 0, sizeof(struct group));
  return group;
}

void group_init(struct group* group) {
  group->num_members = 0;
  group->members = NULL;
}

static bool group_is_item_member(struct group* group, struct bar_item* item) {
  for (uint32_t i = 0; i < group->num_members; i++) {
    if (group->members[i] == item) return true;
  }
  return false;
}

void group_add_member(struct group* group, struct bar_item* item) {
  if (group_is_item_member(group, item)) return;
  if (item->group && item->group->members && item->group->members[0] == item) {
    for (int i = 1; i < item->group->num_members; i++) {
      group_add_member(group, item->group->members[i]);
    }
  } else {
    if (group->num_members > 0 && group->members[0])
      item->config = group->members[0]->config;
    group->num_members++;
    group->members = realloc(group->members,
                             sizeof(struct bar_item*)*group->num_members);
    group->members[group->num_members - 1] = item;
    item->group = group;
  }
}

static uint32_t group_get_length_ex(struct group* group, bool vertical, bool popup_container) {
  int len = group->last_window->origin.x
            + group->last_window->frame.size.width
            + group->last_item->background.padding_right
            + group->first_item->background.padding_left
            - group->first_window->origin.x;

  if (vertical) {
    // Bar rows carry padding_left/right along the stack; popup rows
    // stack by cell height only, so popup groups add no along pads.
    len = group->last_window->origin.y
          + group->last_window->frame.size.height
          - group->first_window->origin.y;
    if (!popup_container) {
      len += group->last_item->background.padding_right
             + group->first_item->background.padding_left;
    }
  }

  return max(len, 0);
}

void group_remove_member(struct group* group, struct bar_item* bar_item) {
  if (!group_is_item_member(group, bar_item)) return;
  if (bar_item->group == group) bar_item->group = NULL;
  if (group->num_members == 1) {
    free(group->members);
    group->members = NULL;
    group->num_members = 0;
    return;
  }
  uint32_t index = 0;
  while (index < group->num_members && group->members[index] != bar_item) index++;
  group->members = bar_array_remove_at(group->members,
                                         index,
                                         group->num_members,
                                         sizeof(struct bar_item*));
  group->num_members--;
}

void group_destroy(struct group* group) {
  for (int i = 0; i < group->num_members; i++) {
    // A member may have moved to a newer group; only clear our own pointer.
    if (group->members[i]->group == group) group->members[i]->group = NULL;
  }
  if (group->members) free(group->members);
  free(group);
}

static void group_calculate_bounds_impl(struct group* group, struct bar* bar, uint32_t cross_centre, bool vertical, bool popup_container) {
  group->first_item = group_get_first_member(group, bar, vertical);
  group->first_window = bar_item_peek_window(group->first_item, bar_window_slot(bar));

  group->last_item = group_get_last_member(group, bar, vertical);
  group->last_window = bar_item_peek_window(group->last_item, bar_window_slot(bar));

  if (!group->first_window || !group->last_window) {
    group->bounds.origin = g_nirvana;
    return;
  }

  uint32_t group_length = group_get_length_ex(group, vertical, popup_container);
  CGPoint shadow_offsets = bar_item_calculate_shadow_offsets(group->members[0]);

  if (vertical) {
    int group_origin_y = group->first_window->origin.y;
    int cross_origin_x = group->first_window->origin.x;
    uint32_t cross_width = group->first_window->frame.size.width;
    // Cross span is the union of the member frames: popup rows offset by
    // padding_left and span by display width, and rotated bar members
    // differ in origin.x/width via y_offset, so the first-by-y member need
    // not hold either cross edge.
    {
      int cross_max_x = cross_origin_x + (int)cross_width;
      for (int i = 1; i < group->num_members; i++) {
        struct bar_item* member = group->members[i];
        if (!bar_draws_item(bar, member)) continue;
        struct window* member_window = bar_item_peek_window(member, bar_window_slot(bar));
        if (!member_window) continue;
        if (member_window->origin.x < cross_origin_x)
          cross_origin_x = member_window->origin.x;
        int member_right = member_window->origin.x
                           + member_window->frame.size.width;
        if (member_right > cross_max_x) cross_max_x = member_right;
      }
      cross_width = max(cross_max_x - cross_origin_x, 0);
    }
    if (!popup_container) {
      group_origin_y -= group->first_item->background.padding_left;
    }

    group->bounds = (CGRect){{cross_origin_x,
                              group_origin_y},
                             {cross_width,
                              group_length
                              + shadow_offsets.x
                              + shadow_offsets.y}};

    // Background bounds are local to the group window, by symmetry with the
    // horizontal branch below: centre the cross size in the window width,
    // start along-axis at the shadow term (background_calculate_bounds takes
    // a left edge x and a centre y; see src/background.c). An explicit
    // background.height overrides the cross size; otherwise match the member
    // group's cross span like a regular bracket background.
    struct background* background = &group->members[0]->background;
    CGFloat bg_width = background->overrides_height
                       ? (CGFloat)background_configured_height(background)
                       : group->bounds.size.width;
    CGFloat bg_x = max((group->bounds.size.width - bg_width) / 2, 0);
    background_calculate_bounds(&group->members[0]->background,
                                bg_x,
                                max(shadow_offsets.y, 0) + group_length / 2.f,
                                (uint32_t)bg_width,
                                group_length);
    return;
  }

  group->bounds = (CGRect){{group->first_window->origin.x
                            - group->first_item->background.padding_left,
                            group->first_window->origin.y},
                           {group_length
                            + shadow_offsets.x
                            + shadow_offsets.y,
                           group->first_window->frame.size.height}};

  // Explicit background.height overrides the height; otherwise match the
  // member group's height like a regular bracket background.
  struct background* background = &group->members[0]->background;
  uint32_t height = background->overrides_height
                    ? background_configured_height(background)
                    : group->bounds.size.height;
  background_calculate_bounds(background,
                              max(shadow_offsets.x, 0),
                              cross_centre + group->members[0]->y_offset,
                              group_length,
                              height);
}

void group_calculate_bounds(struct group* group, struct bar* bar, uint32_t cross_centre, bool vertical) {
  group_calculate_bounds_impl(group, bar, cross_centre, vertical, false);
}

void group_calculate_bounds_ex(struct group* group, struct bar* bar, uint32_t cross_centre, bool vertical, bool popup_container) {
  group_calculate_bounds_impl(group, bar, cross_centre, vertical, popup_container);
}

void group_serialize(struct group* group, char* indent, FILE* rsp) {
    int counter = 0;
    for (int i = 1; i < group->num_members; i++) {
      if (!group->members[i]) continue;
      if (counter++ > 0) fprintf(rsp, ",\n");
      char* escaped_name = escape_string(group->members[i]->name);
      fprintf(rsp, "%s\"%s\"", indent, escaped_name ? escaped_name : "(null)");
      free(escaped_name);
    }
}

