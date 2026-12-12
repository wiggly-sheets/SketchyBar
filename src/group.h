#pragma once
#include "bar_item.h"

struct bar;

struct group {
  CGRect bounds;

  struct window* first_window;
  struct window* last_window;

  struct bar_item* first_item;
  struct bar_item* last_item;

  uint32_t num_members;
  struct bar_item** members;
};

struct group* group_create();
void group_init(struct group* group);
void group_set_name(struct group* group, char* _name);
void group_add_member(struct group* group, struct bar_item* item);
void group_remove_member(struct group* group, struct bar_item* bar_item);
uint32_t group_get_length(struct group* group, struct bar* bar, bool vertical);

// cross_centre is the container cross-axis centre (bar strip centre for bar
// groups, cell centre for popup groups), consumed by the horizontal branch
// only: the vertical branch ignores it and centres in the first window
// width. vertical follows the container (bar side for bars,
// !popup->horizontal for popups), never the global.
void group_calculate_bounds(struct group* group, struct bar* bar, uint32_t cross_centre, bool vertical);
// Container-aware form: popup_container selects popup padding/frame
// terms in the vertical branch (along-axis pads 0, cross span is the
// member frame union). The wrapper above keeps bar-container terms.
void group_calculate_bounds_ex(struct group* group, struct bar* bar, uint32_t cross_centre, bool vertical, bool popup_container);
void group_destroy(struct group* group);

void group_serialize(struct group* group, char* indent, FILE* rsp);
