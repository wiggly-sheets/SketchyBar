#pragma once
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"

#include "test_stubs.h"

struct fixture {
  struct bar bar;
  struct bar_item* geo_a;
  struct bar_item* geo_b;
  struct bar_item* geo_c;
  struct bar_item* geo_d;
  struct bar_item* vy1;
  struct bar_item* cen_c;
  struct bar_item* vgrp;
  struct bar_item* geo_vgm1;
  struct bar_item* geo_vgm2;
  struct bar_item* group_member;
  struct bar_item* geo_r4;
  struct bar_item* cen_cr1;
  struct window* win_a;
  struct window* win_b;
  struct window* win_c;
  struct window* win_d;
  struct window* win_r4;
  struct window* win_cen_c;
  struct window* win_cr1;
  struct window* win_vgm1;
  struct window* win_vgm2;
  struct bar_geometry rtl_geo;
  CGPoint shadow_a;
  CGPoint right;
  int64_t length;
  int64_t height;
  int64_t len_a;
  int64_t len_b;
  int64_t len_c;
  CGFloat vgroup_length;
  CGFloat vgrp_bg_cross;
  CGFloat vgrp_bg_cross2;
};

struct bar_item* add_geo_item(const char* label, int padding_left, int padding_right);
bool near(CGFloat a, CGFloat b);
void expect(bool condition, const char* what);
bool tracking_animation_update(void* target, int value);
void leg_popup_destroy(struct fixture* fx);
void leg_popup_vertical_bracket(struct fixture* fx);
void leg_chained_cancellation(void);
