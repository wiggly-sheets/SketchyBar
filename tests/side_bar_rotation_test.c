/* Side rotation seam: a rotated item swaps its stack and cross extents. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_stubs.h"
#include "side_bar_rotation_fixture.h"

static int failures;

void expect(bool condition, const char* what) {
  if (condition) return;
  fprintf(stderr, "FAIL %s\n", what);
  failures++;
}

/* Geometry fixture item: registered on g_bar_manager with a pre-seeded fake
   window slot, so bar_item_get_window() returns it and bar_calculate_bounds
   never opens an SLS window. */
struct bar_item* add_geo_item(const char* label, int padding_left,
                                     int padding_right) {
  struct bar_item* item = calloc(1, sizeof(struct bar_item));
  bar_item_init(item, NULL);
  text_set_string(&item->label, string_copy((char*)label), true);
  item->background.padding_left = padding_left;
  item->background.padding_right = padding_right;
  item->popup.drawing = false;
  item->windows = malloc(sizeof(struct window*));
  item->windows[0] = window_create();
  item->num_windows = 1;
  g_bar_manager.bar_items = realloc(g_bar_manager.bar_items,
                                    sizeof(struct bar_item*)
                                    * (g_bar_manager.bar_item_count + 1));
  g_bar_manager.bar_items[g_bar_manager.bar_item_count++] = item;
  return item;
}

bool near(CGFloat a, CGFloat b) { return fabs((double)a - (double)b) < 0.5; }

static bool test_animation_update(void* target, int value) { return false; }

bool tracking_animation_update(void* target, int value) {
  if (target) *(int*)target = value;
  return true;
}



static void build_fixture(struct fixture* fx) {
  struct bar_item* geo_a = add_geo_item("ABC", 2, 5);
  geo_a->label.shadow.enabled = true;
  geo_a->label.shadow.offset = (CGPoint) { -4, 0 };
  struct bar_item* geo_b = add_geo_item("A", 0, 0);
  struct bar_item* geo_c = add_geo_item("AB", 3, 2);
  geo_c->custom_width = bar_item_get_length(geo_c, false) + 40;
  geo_c->has_const_width = true;
  struct bar_item* geo_d = add_geo_item("X", 0, 0);

  fx->geo_a = geo_a;
  fx->geo_b = geo_b;
  fx->geo_c = geo_c;
  fx->geo_d = geo_d;

  struct bar* bar = &fx->bar;
  bar->shown = true;
  bar->sid = 1;
  bar->adid = 1;
  bar->did = 4242;
  bar->window.origin = (CGPoint) { 100, 200 };
  bar->window.frame.size = (CGSize) { 34, 600 };
}

static void leg_upright_extents(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item item = { 0 };
  bar_item_init(&item, NULL);
  text_set_string(&item.label, string_copy("ABC"), true);

  int64_t length = bar_item_get_length(&item, true);
  int64_t height = bar_item_get_height(&item);

  int64_t upright_along = 0, upright_cross = 0;
  bar_item_side_extents(&item, false, &upright_along, &upright_cross);

  int64_t rotated_along = 0, rotated_cross = 0;
  bar_item_side_extents(&item, true, &rotated_along, &rotated_cross);

  expect(length > 0 && height > 0, "the item has a length and a height");
  expect(upright_along == height, "upright items stack by their height");
  expect(rotated_along == length, "rotated items stack by their length");
  expect(rotated_cross == height, "rotated items centre by their height");
  expect(rotated_along != upright_along || length == height,
         "rotation changes how much stack the item takes");

  // The bar draws into a bitmap context, which is y up, so a positive rotation
  // turns a label that reads left to right into one that reads bottom to top.
  CGAffineTransform turn = CGAffineTransformMakeRotation(90 * M_PI / 180.);
  CGPoint right = CGPointApplyAffineTransform(CGPointMake(1, 0), turn);
  fx->length = length;
  fx->height = height;
  fx->right = right;
  expect(fabs(right.x) < 1e-9 && right.y > 0.9,
         "a positive rotation turns right into up");
}

static void leg_vertical_rotated(struct fixture* fx) {
  struct bar_item* geo_a = fx->geo_a;
  struct bar_item* geo_b = fx->geo_b;
  struct bar_item* geo_c = fx->geo_c;
  struct bar_item* geo_d = fx->geo_d;
  struct bar* bar = &fx->bar;
  /* Output geometry through bar_calculate_bounds. Vertical
     rotated solver: thickness is the full background height (base
     parity; the bar paddings only start the stack), the shadow sits on
     the stack axis
     (origin.y shifted up by shadow.x, height grown by both extents), and
     items stack along y by extent plus the previous item's padding_right.
     0ca2f7e left_right
     (src/bar.c left_right) inits the left stack at max(bar padding_left,0)
     then adds each item's own padding_left; the unified solver preserves
     this pre-step, so the first item sits at bar padding + own padding. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 90;
  bar_manager_active_config(&g_bar_manager)->background.bounds.size.height = 44;
  bar_manager_active_config(&g_bar_manager)->background.padding_left = 7;
  bar_manager_active_config(&g_bar_manager)->background.padding_right = 3;


  struct bar_geometry geo = bar_manager_resolve_geometry(&g_bar_manager, bar);
  expect(geo.vertical && geo.rotated, "side geometry is vertical and rotated");
  expect(geo.thickness == 44,
         "side geometry thickness is full height");

  CGPoint shadow_a = bar_item_calculate_shadow_offsets(geo_a);
  fx->shadow_a = shadow_a;
  expect(near(shadow_a.x, 4) && near(shadow_a.y, 0), "geo a shadow offsets");

  int64_t len_a = bar_item_get_length(geo_a, true);
  int64_t len_b = bar_item_get_length(geo_b, true);
  int64_t len_c = bar_item_get_length(geo_c, true);
  expect(len_c == geo_c->custom_width, "const width item length is custom width");
  fx->len_a = len_a;
  fx->len_b = len_b;
  fx->len_c = len_c;

  bar_calculate_bounds(bar);

  struct window* win_a = geo_a->windows[0];
  struct window* win_b = geo_b->windows[0];
  struct window* win_c = geo_c->windows[0];
  struct window* win_d = geo_d->windows[0];
  fx->win_a = win_a;
  fx->win_b = win_b;
  fx->win_c = win_c;
  fx->win_d = win_d;
  /* Rotated frames keep the shadow on the stack axis: width is the bare
     thickness, height is length plus both shadow extents, and origin.y is
     shifted up by shadow.x so the content starts at the stack position. */
  CGFloat content_a = bar->window.origin.y + bar_manager_active_config(&g_bar_manager)->background.padding_left
                      + geo_a->background.padding_left;
  expect(near(win_a->origin.y + shadow_a.x, content_a),
         "vertical first item content starts at bar padding plus own padding_left");
  expect(near(win_a->origin.x, 100),
        "vertical first item x is the bar origin");
  expect(near(win_a->frame.size.width, 44),
        "vertical rotated width is the bare strip thickness");
  expect(near(win_a->frame.size.height, len_a + shadow_a.x + shadow_a.y),
        "vertical rotated height holds length plus both shadow extents");
  expect(win_a->origin.y + win_a->frame.size.height
         >= content_a + len_a + shadow_a.y,
         "vertical rotated frame keeps the trailing shadow inside");
  expect(near(win_b->origin.y, win_a->origin.y + shadow_a.x + len_a + 5),
        "vertical stack advances by extent plus padding_right");
  expect(near(win_b->origin.x, 100), "vertical second item x has no shadow term");
  expect(near(win_c->origin.y,
              win_b->origin.y + len_b + geo_b->background.padding_right
              + geo_c->background.padding_left),
         "vertical const item follows previous extent plus own padding_left");
  expect(near(win_c->frame.size.height, len_c),
         "vertical const item height is custom width");
  expect(near(win_d->origin.y, win_c->origin.y + len_c + 2),
         "vertical advance after const item uses custom width plus padding_right");
}

static void leg_horizontal(struct fixture* fx) {
  struct bar_item* geo_a = fx->geo_a;
  struct bar_item* geo_b = fx->geo_b;
  struct bar_item* geo_c = fx->geo_c;
  struct window* win_a = fx->win_a;
  struct window* win_b = fx->win_b;
  struct window* win_c = fx->win_c;
  struct window* win_d = fx->win_d;
  CGPoint shadow_a = fx->shadow_a;
  int64_t len_a = fx->len_a;
  int64_t len_b = fx->len_b;
  int64_t len_c = fx->len_c;
  struct bar* bar = &fx->bar;
  /* Horizontal solver on the same items: stack along x by item length, and a
     const-width item advances by length minus its padding_left, matching
     bar_layout_stack's const_along branch. 0ca2f7e top_bottom
     (src/bar.c top_bottom) has the same init-plus-own-padding
     pre-step and const advance; the unified solver preserves both. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  bar->window.frame.size = (CGSize) { 800, 25 };

  len_a = bar_item_get_length(geo_a, true);
  len_b = bar_item_get_length(geo_b, true);
  len_c = bar_item_get_length(geo_c, true);
  fx->len_a = len_a;
  fx->len_b = len_b;
  fx->len_c = len_c;

  bar_calculate_bounds(bar);

  expect(near(win_a->origin.x,
              bar->window.origin.x + bar_manager_active_config(&g_bar_manager)->background.padding_left
              + geo_a->background.padding_left - shadow_a.x),
         "horizontal first item x is bar padding plus own padding_left minus shadow");
  expect(near(win_a->origin.y, 200), "horizontal first item y is bar origin");
  expect(near(win_a->frame.size.width, len_a + shadow_a.x + shadow_a.y),
         "horizontal first item width is its length plus shadow");
  expect(near(win_b->origin.x, win_a->origin.x + len_a + 5 + shadow_a.x),
         "horizontal stack advances by length plus padding_right");
  expect(near(win_c->origin.x,
              win_b->origin.x + len_b + geo_b->background.padding_right
              + geo_c->background.padding_left),
         "horizontal const item follows previous length plus own padding_left");
  expect(near(win_c->frame.size.width, len_c),
         "horizontal const item width is custom width");
  expect(near(win_d->origin.x, win_c->origin.x + len_c - 3),
         "horizontal advance after const item is custom width minus padding_left");
}

static void leg_const_width_bases(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar* bar = &fx->bar;
  /* Const width across bases. Merge-base (6284ee8 bar.c:411-423) had
     explicit has_const_width branches on the left_right advance; the branch
     (0ca2f7e bar.c:530-533) removed them and advances by
     bar_item_display_height from bar_item_side_extents(bar_item, rotated,
     ...) = bar_item_get_length(bar_item, true), which returns custom_width
     only when it exceeds content length. The current solver intentionally
     keeps the branch 0ca2f7e behavior for a vertical bar (advance = along) and
     the 0ca2f7e top_bottom get_length(false) basis for a horizontal one, where
     a const item below content length steps by custom_width while the frame
     keeps display length. */
  struct bar_item* geo_e = add_geo_item("ABCDE", 2, 4);
  int64_t content_e = bar_item_get_length(geo_e, false);
  geo_e->custom_width = content_e - 1;
  geo_e->has_const_width = true;
  struct bar_item* geo_f = add_geo_item("A", 3, 0);

  struct bar_geometry hgeo = bar_manager_resolve_geometry(&g_bar_manager, bar);
  CGFloat extent_along = 0, extent_cross = 0, extent_advance = 0;
  bar_manager_item_extent(geo_e, &hgeo, &extent_along, &extent_cross, &extent_advance);
  expect(near(extent_along, content_e),
         "horizontal extent along is display length when custom below content");
  expect(near(extent_advance, geo_e->custom_width),
         "horizontal advance extent is custom width when custom below content");

  bar_calculate_bounds(bar);
  struct window* win_e = geo_e->windows[0];
  struct window* win_f = geo_f->windows[0];
  expect(near(win_e->frame.size.width, content_e),
         "horizontal const-below-content frame width is display length");
  expect(near(win_f->origin.x - win_e->origin.x,
              (CGFloat)geo_e->custom_width
              - geo_e->background.padding_left
              + geo_f->background.padding_left),
         "horizontal advance after const-below-content item is custom based");

  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_geometry vgeo = bar_manager_resolve_geometry(&g_bar_manager, bar);
  bar_manager_item_extent(geo_e, &vgeo, &extent_along, &extent_cross, &extent_advance);
  expect(near(extent_along, bar_item_get_height(geo_e))
         && near(extent_advance, bar_item_get_height(geo_e)),
         "vertical upright extent ignores const width for along and advance");
  expect(near(extent_cross, content_e),
         "vertical upright cross is display length");
}

static void leg_rtl(struct fixture* fx) {
  struct bar* bar = &fx->bar;
  /* Legs. RTL is triggered by item slot (SLOT_RIGHT /
     SLOT_CENTER_LEFT, src/bar.c), not by bar position: the same
     rtl placement and advance run on any bar-> */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  bar->window.frame.size = (CGSize) { 800, 25 };

  struct bar_item* geo_r1 = add_geo_item("ABC", 4, 6);
  geo_r1->position = SLOT_RIGHT;
  struct bar_item* geo_r2 = add_geo_item("A", 3, 1);
  geo_r2->position = SLOT_RIGHT;
  struct bar_item* geo_r3 = add_geo_item("AB", 2, 5);
  geo_r3->position = SLOT_RIGHT;
  geo_r3->custom_width = bar_item_get_length(geo_r3, false) + 30;
  geo_r3->has_const_width = true;
  struct bar_item* geo_r4 = add_geo_item("A", 4, 2);
  geo_r4->position = SLOT_RIGHT;
  fx->geo_r4 = geo_r4;

  struct bar_geometry rtl_geo = bar_manager_resolve_geometry(&g_bar_manager, bar);
  fx->rtl_geo = rtl_geo;
  CGFloat along_r3 = 0, cross_r3 = 0, advance_r3 = 0;
  bar_manager_item_extent(geo_r3, &rtl_geo, &along_r3, &cross_r3, &advance_r3);
  expect(near(along_r3, geo_r3->custom_width)
         && near(advance_r3, geo_r3->custom_width),
         "horizontal const extent along and advance are custom width");

  int64_t len_r1 = bar_item_get_length(geo_r1, true);
  int64_t len_r2 = bar_item_get_length(geo_r2, true);
  int64_t len_r4 = bar_item_get_length(geo_r4, true);

  bar_calculate_bounds(bar);

  struct window* win_r1 = geo_r1->windows[0];
  struct window* win_r2 = geo_r2->windows[0];
  struct window* win_r3 = geo_r3->windows[0];
  struct window* win_r4 = geo_r4->windows[0];
  fx->win_r4 = win_r4;
  /* src/bar.c right_first = bar_length - padding_right; placement
     min(next - along - padding_right, bar_length - along). */
  expect(near(win_r1->origin.x,
              bar->window.origin.x + (int64_t)bar->window.frame.size.width
              - bar_manager_active_config(&g_bar_manager)->background.padding_right - len_r1
              - geo_r1->background.padding_right),
         "rtl first item placed from right edge minus own padding_right");
  expect(near(win_r1->frame.size.width, len_r1),
         "rtl first item frame width is its length");
  expect(near(win_r1->origin.x - win_r2->origin.x,
              (CGFloat)(geo_r1->background.padding_left + geo_r2->background.padding_right)
              + len_r2),
         "rtl advance steps left by padding_left then next placement");
  expect(near(win_r2->origin.x - win_r3->origin.x,
              (CGFloat)(geo_r2->background.padding_left + geo_r3->background.padding_right)
              + along_r3),
         "rtl const item placed by display along");
  /* src/bar.c rtl const advance: along + padding_right - advance. */
  expect(near(win_r3->origin.x - win_r4->origin.x,
              advance_r3 - along_r3 - geo_r3->background.padding_right
              + len_r4 + geo_r4->background.padding_right),
         "rtl advance after const item differs by advance extent");
}

static void leg_rtl_const_below(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* geo_r4 = fx->geo_r4;
  struct window* win_r4 = fx->win_r4;
  struct bar_geometry rtl_geo = fx->rtl_geo;
  struct bar* bar = &fx->bar;
  /* RTL const-below-content: custom_width < content length splits frame
     from advance. bar_manager_item_extent (src/bar_geometry.c):
     horizontal along = get_length(true) (display length, content wins),
     advance = get_length(false) (custom_width). Placement subtracts
     along; rtl const advance adds along+padding_right-advance. 0ca2f7e top_bottom const branch has the same split. */
  struct bar_item* geo_r5 = add_geo_item("ABCDE", 2, 5);
  geo_r5->position = SLOT_RIGHT;
  int64_t content_r5 = bar_item_get_length(geo_r5, false);
  geo_r5->custom_width = (uint32_t)(content_r5 - 7);
  geo_r5->has_const_width = true;
  struct bar_item* geo_r6 = add_geo_item("A", 3, 1);
  geo_r6->position = SLOT_RIGHT;

  CGFloat along_r5 = 0, cross_r5 = 0, advance_r5 = 0;
  bar_manager_item_extent(geo_r5, &rtl_geo, &along_r5, &cross_r5, &advance_r5);
  expect(near(along_r5, content_r5) && near(advance_r5, geo_r5->custom_width)
         && advance_r5 < along_r5,
         "const below content splits display along from custom advance");

  int64_t len_r6 = bar_item_get_length(geo_r6, true);

  bar_calculate_bounds(bar);

  struct window* win_r5 = geo_r5->windows[0];
  struct window* win_r6 = geo_r6->windows[0];
  expect(near(win_r5->frame.size.width, content_r5),
         "rtl const below content frame width is display length");
  expect(near(win_r4->origin.x - win_r5->origin.x,
              (CGFloat)(geo_r4->background.padding_left
                        + geo_r5->background.padding_right) + along_r5),
         "rtl const below content placed by display along");
  expect(near(win_r5->origin.x - win_r6->origin.x,
              advance_r5 - along_r5 - geo_r5->background.padding_right
              + len_r6 + geo_r6->background.padding_right),
         "rtl advance after const below content uses custom advance");
}

static void leg_centre_horizontal(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar* bar = &fx->bar;
  /* Centre stacks (src/bar.c): SLOT_CENTER anchors at
     (bar_length - center_length)/2, CENTER_RIGHT at (bar_length +
     notch_width)/2, CENTER_LEFT (rtl) at (bar_length - notch_width)/2.
     Fake did 4242 has no notch, so both side anchors are bar_length/2.
     Non-rtl pre-step adds own padding_left. */
  struct bar_item* cen_c = add_geo_item("AB", 2, 4);
  fx->cen_c = cen_c;
  cen_c->position = SLOT_CENTER;
  struct bar_item* cen_cl1 = add_geo_item("ABC", 1, 6);
  cen_cl1->position = SLOT_CENTER_LEFT;
  struct bar_item* cen_cl2 = add_geo_item("X", 3, 1);
  cen_cl2->position = SLOT_CENTER_LEFT;
  struct bar_item* cen_cr1 = add_geo_item("A", 5, 2);
  cen_cr1->position = SLOT_CENTER_RIGHT;
  fx->cen_cr1 = cen_cr1;
  struct bar_item* cen_cr2 = add_geo_item("AB", 2, 0);
  cen_cr2->position = SLOT_CENTER_RIGHT;

  int64_t len_cen_c = bar_item_get_length(cen_c, true);
  int64_t len_cl1 = bar_item_get_length(cen_cl1, true);
  int64_t len_cl2 = bar_item_get_length(cen_cl2, true);
  int64_t len_cr1 = bar_item_get_length(cen_cr1, true);
  int64_t center_length_h = len_cen_c + cen_c->background.padding_left
                            + cen_c->background.padding_right;
  int64_t center_first_h = ((int64_t)bar->window.frame.size.width
                            - center_length_h) / 2;
  expect(center_first_h > 0, "horizontal center anchor positive for fixture");

  bar_calculate_bounds(bar);

  struct window* win_cen_c = cen_c->windows[0];
  struct window* win_cl1 = cen_cl1->windows[0];
  struct window* win_cl2 = cen_cl2->windows[0];
  struct window* win_cr1 = cen_cr1->windows[0];
  fx->win_cen_c = win_cen_c;
  fx->win_cr1 = win_cr1;
  struct window* win_cr2 = cen_cr2->windows[0];
  expect(near(win_cen_c->origin.x,
              bar->window.origin.x + center_first_h
              + cen_c->background.padding_left),
         "center item starts at centered anchor plus own padding_left");
  expect(near(win_cr1->origin.x,
              bar->window.origin.x + (int64_t)bar->window.frame.size.width / 2
              + cen_cr1->background.padding_left),
         "center-right item starts at bar midpoint plus own padding_left");
  expect(near(win_cr2->origin.x - win_cr1->origin.x,
              (CGFloat)(len_cr1 + cen_cr1->background.padding_right
                        + cen_cr2->background.padding_left)),
         "center-right advance is length plus pads");
  expect(near(win_cl1->origin.x,
              bar->window.origin.x + (int64_t)bar->window.frame.size.width / 2
              - len_cl1 - cen_cl1->background.padding_right),
         "center-left rtl item placed left of midpoint");
  expect(near(win_cl1->origin.x - win_cl2->origin.x,
              (CGFloat)(cen_cl1->background.padding_left
                        + cen_cl2->background.padding_right) + len_cl2),
         "center-left advance steps left by padding_left");
}

static void leg_centre_vertical(struct fixture* fx) {
  struct bar_item* cen_c = fx->cen_c;
  struct bar_item* cen_cr1 = fx->cen_cr1;
  struct window* win_cen_c = fx->win_cen_c;
  struct window* win_cr1 = fx->win_cr1;
  struct bar* bar = &fx->bar;
  /* Vertical centre anchors coincide (src/bar.c, no notch split):
     upright along is item height, centre length sums height plus pads. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  bar->window.frame.size = (CGSize) { 34, 600 };

  int64_t center_length_v = bar_item_get_height(cen_c)
                            + cen_c->background.padding_left
                            + cen_c->background.padding_right;
  int64_t center_first_v = ((int64_t)bar->window.frame.size.height
                            - center_length_v) / 2;
  expect(center_first_v > 0, "vertical center anchor positive for fixture");

  bar_calculate_bounds(bar);

  expect(near(win_cen_c->origin.y,
              bar->window.origin.y + center_first_v
              + cen_c->background.padding_left),
         "vertical center item starts at centered anchor plus own padding_left");
  expect(near(win_cr1->origin.y,
              bar->window.origin.y + center_first_v
              + cen_cr1->background.padding_left),
         "vertical center-right anchor equals center anchor");
}

static void leg_rotated_y_offset(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 90;
  struct bar* bar = &fx->bar;
  /* Rotated y_offset: local y carries y_offset and rotation maps it to
     the cross axis, so the reserve lands on frame width, not height, and
     frame y is not shifted. Twin items isolate the term. */
  struct bar_item* vy1 = add_geo_item("AB", 1, 4);
  fx->vy1 = vy1;
  struct bar_item* vy2 = add_geo_item("ABC", 2, 0);
  vy2->y_offset = -6;

  int64_t len_vy1 = bar_item_get_length(vy1, true);
  int64_t len_vy2 = bar_item_get_length(vy2, true);

  bar_calculate_bounds(bar);

  struct window* win_vy1 = vy1->windows[0];
  struct window* win_vy2 = vy2->windows[0];
  expect(near(win_vy2->origin.y - win_vy1->origin.y,
              (CGFloat)(len_vy1 + vy1->background.padding_right
                        + vy2->background.padding_left)),
         "rotated y_offset does not shift frame y");
  expect(near(win_vy2->frame.size.height, len_vy2),
         "rotated y_offset adds nothing to frame height");
  expect(near(win_vy2->frame.size.width, win_vy1->frame.size.width + 6),
         "rotated y_offset reserves abs(y_offset) on frame width");
  expect(near(win_vy1->frame.size.height, len_vy1),
         "vertical item without y_offset keeps frame height length");
}

static void leg_group_horizontal(struct fixture* fx) {
  struct bar* bar = &fx->bar;
  /* Group pass via public bar_calculate_bounds only (src/bar.c):
     members lay out in the main stack, then the bracket window takes
     group bounds. All windows pre-seeded, so no SLS open. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  bar->window.frame.size = (CGSize) { 800, 25 };

  struct bar_item* grp = add_geo_item("G", 0, 0);
  grp->type = BAR_COMPONENT_GROUP;
  grp->group = group_create();
  group_init(grp->group);
  group_add_member(grp->group, grp);
  struct bar_item* geo_gm1 = add_geo_item("AB", 2, 3);
  group_add_member(grp->group, geo_gm1);
  struct bar_item* geo_gm2 = add_geo_item("A", 4, 1);
  group_add_member(grp->group, geo_gm2);

  bar_calculate_bounds(bar);

  struct window* win_grp = grp->windows[0];
  struct window* win_gm1 = geo_gm1->windows[0];
  struct window* win_gm2 = geo_gm2->windows[0];
  expect(near(grp->group->bounds.origin.x,
              win_gm1->origin.x - geo_gm1->background.padding_left),
         "group bounds start at first member minus its padding_left");
  expect(near(grp->group->bounds.origin.y, win_gm1->origin.y),
         "group bounds y is first member y");
  expect(near(grp->group->bounds.size.width,
              win_gm2->origin.x + win_gm2->frame.size.width
              + geo_gm2->background.padding_right
              + geo_gm1->background.padding_left - win_gm1->origin.x),
         "group bounds width spans members plus outer pads");
  expect(near(grp->group->bounds.size.height, win_gm1->frame.size.height),
         "group bounds height is first member height");
  expect(near(win_grp->origin.x, grp->group->bounds.origin.x)
         && near(win_grp->origin.y, grp->group->bounds.origin.y)
         && near(win_grp->frame.size.width, grp->group->bounds.size.width)
         && near(win_grp->frame.size.height, grp->group->bounds.size.height),
         "group pass frames bracket window at group bounds");
}

static void leg_vertical_group(struct fixture* fx) {
  struct bar* bar = &fx->bar;
  /* Vertical group leg via public bar_calculate_bounds only. Solver
     group pass (src/bar.c) now calls group_calculate_bounds with
     vertical=true; group.c vertical branch: bounds origin y is first
     member y minus its padding_left, size height is group length plus
     bracket shadow (group length spans members plus outer pads along y).
     Bracket background: width is the configured height only
     (background_configured_height, src/group.c; bounds fields are
     derived output overwritten each layout, src/background.h),
     height is group length;
     background_calculate_bounds stores origin at (bg_x, centre_y -
     height/2) with centre_y = max(shadow.y,0) + group_length/2. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  bar->window.frame.size = (CGSize) { 34, 600 };

  const CGFloat vgrp_bg_cross = 20;
  fx->vgrp_bg_cross = vgrp_bg_cross;
  struct bar_item* vgrp = add_geo_item("G", 0, 0);
  vgrp->type = BAR_COMPONENT_GROUP;
  background_set_height(&vgrp->background, (uint32_t)vgrp_bg_cross);
  vgrp->group = group_create();
  group_init(vgrp->group);
  group_add_member(vgrp->group, vgrp);
  struct bar_item* geo_vgm1 = add_geo_item("AB", 2, 3);
  group_add_member(vgrp->group, geo_vgm1);
  struct bar_item* geo_vgm2 = add_geo_item("A", 4, 1);
  group_add_member(vgrp->group, geo_vgm2);
  fx->vgrp = vgrp;
  fx->geo_vgm1 = geo_vgm1;
  fx->geo_vgm2 = geo_vgm2;

  CGPoint shadow_vgrp = bar_item_calculate_shadow_offsets(vgrp);

  bar_calculate_bounds(bar);

  struct window* win_vgrp = vgrp->windows[0];
  struct window* win_vgm1 = geo_vgm1->windows[0];
  struct window* win_vgm2 = geo_vgm2->windows[0];
  fx->win_vgm1 = win_vgm1;
  fx->win_vgm2 = win_vgm2;
  CGFloat vgroup_length = win_vgm2->origin.y + win_vgm2->frame.size.height
                          + geo_vgm2->background.padding_right
                          + geo_vgm1->background.padding_left
                          - win_vgm1->origin.y;
  fx->vgroup_length = vgroup_length;
  expect(near(vgrp->group->bounds.origin.y,
              win_vgm1->origin.y - geo_vgm1->background.padding_left),
         "vertical group bounds start at first member minus padding_left");
  expect(near(vgrp->group->bounds.origin.x, win_vgm1->origin.x),
         "vertical group bounds x is first member x");
  expect(near(vgrp->group->bounds.size.height,
              vgroup_length + shadow_vgrp.x + shadow_vgrp.y),
         "vertical group bounds height is group length plus shadow");
  expect(near(vgrp->group->bounds.size.width, win_vgm1->frame.size.width),
         "vertical group bounds width is first member width");
  expect(near(win_vgrp->origin.y, vgrp->group->bounds.origin.y)
         && near(win_vgrp->frame.size.height, vgrp->group->bounds.size.height),
         "vertical group pass frames bracket window at group bounds");
  expect(near(vgrp->background.bounds.size.width, vgrp_bg_cross),
         "vertical bracket bg width comes from configured height first call");
  expect(near(vgrp->background.bounds.size.height, vgroup_length),
         "vertical bracket bg height is group length");
  expect(near(vgrp->background.bounds.origin.x,
              (win_vgm1->frame.size.width - vgrp_bg_cross) / 2),
         "vertical bracket bg x centres configured width in member width");
  expect(near(vgrp->background.bounds.origin.y,
              shadow_vgrp.y > 0 ? shadow_vgrp.y : 0),
         "vertical bracket bg y is shadow-centred group origin");
}

static void leg_vertical_group_second_call(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* vgrp = fx->vgrp;
  struct bar_item* geo_vgm1 = fx->geo_vgm1;
  struct bar_item* geo_vgm2 = fx->geo_vgm2;
  struct window* win_vgm1 = fx->win_vgm1;
  struct window* win_vgm2 = fx->win_vgm2;
  CGFloat vgroup_length = fx->vgroup_length;
  CGFloat vgrp_bg_cross = fx->vgrp_bg_cross;
  struct bar* bar = &fx->bar;
  /* Two-call (P0): first call overwrites bounds.size.height with group
     length (derived). Second call must still read configured height H,
     never the derived bounds height. */
  bar_calculate_bounds(bar);
  vgroup_length = win_vgm2->origin.y + win_vgm2->frame.size.height
                  + geo_vgm2->background.padding_right
                  + geo_vgm1->background.padding_left
                  - win_vgm1->origin.y;
  fx->vgroup_length = vgroup_length;
  expect(fabs(vgroup_length - vgrp_bg_cross) > 1,
         "vertical group length differs from configured height (discriminating)");
  expect(near(vgrp->background.bounds.size.width, vgrp_bg_cross),
         "vertical bracket bg width stays configured H on second call");
  expect(near(vgrp->background.bounds.size.height, vgroup_length),
         "vertical bracket bg height is derived group length on second call");
}

static void leg_vertical_group_reconfig(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* vgrp = fx->vgrp;
  struct bar* bar = &fx->bar;
  /* Reconfig: setter writes configured_height only; next layout and
     serialize must report the new height, not derived bounds. */
  const CGFloat vgrp_bg_cross2 = 26;
  fx->vgrp_bg_cross2 = vgrp_bg_cross2;
  background_set_height(&vgrp->background, (uint32_t)vgrp_bg_cross2);
  bar_calculate_bounds(bar);
  expect(near(vgrp->background.bounds.size.width, vgrp_bg_cross2),
         "vertical bracket bg width follows reconfigured height");

  FILE* rsp = tmpfile();
  expect(rsp != NULL, "serialize temp file opens");
  if (rsp) {
    background_serialize(&vgrp->background, "", rsp, false);
    fflush(rsp);
    rewind(rsp);
    char serialized[4096];
    size_t readn = fread(serialized, 1, sizeof(serialized) - 1, rsp);
    serialized[readn] = '\0';
    fclose(rsp);
    expect(strstr(serialized, "\"height\": 26") != NULL,
           "vertical bracket bg serialize reports configured height");
  }
}

static void leg_group_horizontal_relayout(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_TOP;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* vgrp = fx->vgrp;
  struct bar_item* geo_vgm1 = fx->geo_vgm1;
  struct bar_item* geo_vgm2 = fx->geo_vgm2;
  struct window* win_vgm1 = fx->win_vgm1;
  struct window* win_vgm2 = fx->win_vgm2;
  CGFloat vgroup_length = fx->vgroup_length;
  CGFloat vgrp_bg_cross2 = fx->vgrp_bg_cross2;
  struct bar* bar = &fx->bar;
  /* Horizontal re-layout after the vertical one: the bracket background's
     bounds.height now holds the derived vertical group length. group.c
     horizontal branch passes background_configured_height as the
     height argument, so the derived bracket height must be the configured
     26, not the stale group length left by the vertical pass. */
  bar->window.frame.size = (CGSize) { 800, 25 };
  expect(fabs(vgroup_length - vgrp_bg_cross2) > 1,
         "vertical group length differs from reconfigured height (discriminating)");

  bar_calculate_bounds(bar);

  CGFloat hgroup_length = win_vgm2->origin.x + win_vgm2->frame.size.width
                          + geo_vgm2->background.padding_right
                          + geo_vgm1->background.padding_left
                          - win_vgm1->origin.x;
  expect(near(vgrp->background.bounds.size.height, vgrp_bg_cross2),
         "horizontal bracket bg height is configured height, not vertical group length");
  expect(near(vgrp->background.bounds.size.width, hgroup_length),
         "horizontal bracket bg width is horizontal group length");

  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar->window.frame.size = (CGSize) { 34, 600 };
}

static void leg_group_h0(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar* bar = &fx->bar;
  /* H=0: no override, so the bracket background spans the group's cross
     size on every call (never fed back from group_length). */
  struct bar_item* vgrp0 = add_geo_item("G", 0, 0);
  vgrp0->type = BAR_COMPONENT_GROUP;
  background_set_height(&vgrp0->background, 0);
  vgrp0->group = group_create();
  group_init(vgrp0->group);
  group_add_member(vgrp0->group, vgrp0);
  struct bar_item* geo_vgm3 = add_geo_item("AB", 2, 3);
  group_add_member(vgrp0->group, geo_vgm3);
  struct bar_item* geo_vgm4 = add_geo_item("A", 4, 1);
  group_add_member(vgrp0->group, geo_vgm4);

  bar_calculate_bounds(bar);
  expect(vgrp0->background.bounds.size.width > 0
         && near(vgrp0->background.bounds.size.width,
                 vgrp0->group->bounds.size.width),
         "vertical bracket bg width matches group cross span with zero height (call 1)");
  CGFloat first_width = vgrp0->background.bounds.size.width;
  bar_calculate_bounds(bar);
  expect(near(vgrp0->background.bounds.size.width, first_width),
         "vertical bracket bg width stable with zero height (call 2)");
}

static void leg_default_side_bar(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* vy1 = fx->vy1;
  struct bar* bar = &fx->bar;
  /* Default side bar (bar_manager_resolve_geometry vertical branch):
     base parity uses the full background height across the strip, so
     default 20/20 padding on a 25pt bar keeps a 25pt item window instead
     of collapsing to 1pt. The paddings only start the stack along y. */
  bar_manager_active_config(&g_bar_manager)->background.bounds.size.height = 25;
  bar_manager_active_config(&g_bar_manager)->background.padding_left = 20;
  bar_manager_active_config(&g_bar_manager)->background.padding_right = 20;

  struct bar_geometry thin = bar_manager_resolve_geometry(&g_bar_manager, bar);
  /* cross_inset removed with bar_geometry change; thickness asserts cover it. */
  expect(thin.vertical && thin.thickness == 25,
         "side thickness is full height with 20/20 padding on 25pt bar");
  bar_calculate_bounds(bar);
  expect(near(vy1->windows[0]->frame.size.width, 25),
         "side item cross width is the full strip thickness");

  /* Rotated defaults take the same full height: no cross carve either. */
  bar_manager_active_config(&g_bar_manager)->label_rotation = 90;
  struct bar_geometry thin_rotated = bar_manager_resolve_geometry(&g_bar_manager, bar);
  expect(thin_rotated.rotated && thin_rotated.thickness == 25,
         "rotated side thickness is full height with default padding");
  bar_calculate_bounds(bar);
  expect(near(vy1->windows[0]->frame.size.width, 25),
         "rotated side item cross width is the full strip thickness");
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
}

static void leg_group_bracket_rotated(struct fixture* fx) {
  struct bar* bar = &fx->bar;
  /* Group brackets on a rotated side bar: the group solver already produces
     y-oriented bounds (vertical branch), which is why the draw path must not
     rotate a BAR_COMPONENT_GROUP window a second time. Headless tests cannot
     observe the CGContext transform, so assert the solver output it would
     double-transform. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 90;
  bar->window.frame.size = (CGSize) { 34, 600 };

  struct bar_item* bracket = add_geo_item("", 0, 0);
  bracket->type = BAR_COMPONENT_GROUP;
  bracket->group = group_create();
  group_add_member(bracket->group, bracket);
  struct bar_item* group_member = add_geo_item("AB", 2, 3);
  fx->group_member = group_member;
  group_add_member(bracket->group, group_member);

  group_calculate_bounds(bracket->group, bar,
                         (uint32_t)(bar_manager_active_config(&g_bar_manager)->background.bounds.size.height / 2),
                         true);
  expect(bracket->group->bounds.size.height > 0
         && near(bracket->group->bounds.origin.y,
                 group_member->windows[0]->origin.y
                 - group_member->background.padding_left),
         "vertical group bounds are y-oriented from the member window");
}

static void leg_minus90(struct fixture* fx) {
  struct bar_item* geo_a = fx->geo_a;
  struct window* win_a = fx->win_a;
  CGPoint shadow_a = fx->shadow_a;
  int64_t len_a = fx->len_a;
  struct bar* bar = &fx->bar;
  /* -90 (270): extents swap like 90, but the leading shadow is shadow_y
     (trailing local extent) and the frame shift follows it. geo_a has
     shadow_x=4, shadow_y=0, so origin.y + shadow_y is the stack position.
     The setter additionally rejects non-quarter turns and normalizes. */
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  bar->window.frame.size = (CGSize) { 34, 600 };

  struct bar_geometry neg90 = bar_manager_resolve_geometry(&g_bar_manager, bar);
  expect(neg90.rotated && neg90.rotation == 270,
         "minus 90 normalizes to 270 and counts as rotated");

  bar_calculate_bounds(bar);
  expect(near(win_a->frame.size.height, len_a + shadow_a.x + shadow_a.y),
         "minus 90 frame height holds length plus both shadow extents");
  expect(near(win_a->origin.y + shadow_a.y,
              bar->window.origin.y + bar_manager_active_config(&g_bar_manager)->background.padding_left
              + geo_a->background.padding_left),
         "minus 90 leading shadow margin is shadow_y");
}

static void leg_rotation_setter(void) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  expect(!bar_manager_set_label_rotation(&g_bar_manager, 45)
         && bar_manager_active_config(&g_bar_manager)->label_rotation == -90,
         "45 degree rotation rejected unchanged");
  expect(!bar_manager_set_label_rotation(&g_bar_manager, 180),
         "180 degree rotation rejected");
  expect(bar_manager_set_label_rotation(&g_bar_manager, -90)
         && bar_manager_active_config(&g_bar_manager)->label_rotation == 270,
         "minus 90 setter normalizes to 270");
  expect(bar_manager_set_label_rotation(&g_bar_manager, 450)
         && bar_manager_active_config(&g_bar_manager)->label_rotation == 90,
         "450 setter normalizes to 90");
  expect(bar_manager_set_label_rotation(&g_bar_manager, 360)
         && bar_manager_active_config(&g_bar_manager)->label_rotation == 0,
         "360 setter normalizes to 0");
}

static void leg_inverse_rotation(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = 0;
  struct bar_item* geo_a = fx->geo_a;
  struct window* win_a = fx->win_a;
  CGPoint shadow_a = fx->shadow_a;
  int64_t len_a = fx->len_a;
  struct bar* bar = &fx->bar;
  /* Inverse rotation for pointer events: bar_rotation_local_point must
     undo the draw transform about the window centre, reusing its origin_x.
     geo_a: shadow_x=4, shadow_y=0, so origin_x=-2. */
  win_a->frame.size = (CGSize) { 34, len_a + shadow_a.x + shadow_a.y };
  double tx = len_a / 2. - 2.;
  double ty = bar_item_get_height(geo_a) / 2.;
  CGPoint centre = { win_a->frame.size.width / 2.,
                     win_a->frame.size.height / 2. };

  bar_manager_active_config(&g_bar_manager)->label_rotation = 90;
  struct bar_geometry geo90 = bar_manager_resolve_geometry(&g_bar_manager, bar);
  CGPoint at90_down = bar_rotation_local_point(geo_a, win_a, &geo90,
                                               (CGPoint) { centre.x, centre.y + 10 });
  CGPoint at90_right = bar_rotation_local_point(geo_a, win_a, &geo90,
                                                (CGPoint) { centre.x + 10, centre.y });
  expect(near(at90_down.x, tx - 10) && near(at90_down.y, ty),
         "at 90 a window-down point maps to local -x (label reads bottom-to-top)");
  expect(near(at90_right.x, tx) && near(at90_right.y, ty - 10),
         "at 90 a window-right point maps to local -y");

  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  struct bar_geometry geo270 = bar_manager_resolve_geometry(&g_bar_manager, bar);
  CGPoint at270_down = bar_rotation_local_point(geo_a, win_a, &geo270,
                                                (CGPoint) { centre.x, centre.y + 10 });
  CGPoint at270_right = bar_rotation_local_point(geo_a, win_a, &geo270,
                                                 (CGPoint) { centre.x + 10, centre.y });
  expect(near(at270_down.x, tx + 10) && near(at270_down.y, ty),
         "at 270 a window-down point maps to local +x (label reads top-to-bottom)");
  expect(near(at270_right.x, tx) && near(at270_right.y, ty + 10),
         "at 270 a window-right point maps to local +y");

  char saved_slot = geo_a->position;
  geo_a->position = SLOT_POPUP;
  CGPoint popup_point = bar_rotation_local_point(geo_a, win_a, &geo90,
                                                 (CGPoint) { centre.x, centre.y + 10 });
  expect(near(popup_point.x, centre.x) && near(popup_point.y, centre.y + 10),
         "popup members are exempt from the inverse rotation");
  geo_a->position = saved_slot;
}

int main(void) {
  bar_manager_init(&g_bar_manager);
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;

  struct fixture fx = { 0 };
  build_fixture(&fx);

  leg_upright_extents(&fx);
  leg_vertical_rotated(&fx);
  leg_horizontal(&fx);
  leg_const_width_bases(&fx);
  leg_rtl(&fx);
  leg_rtl_const_below(&fx);
  leg_centre_horizontal(&fx);
  leg_centre_vertical(&fx);
  leg_rotated_y_offset(&fx);
  leg_group_horizontal(&fx);
  leg_vertical_group(&fx);
  leg_vertical_group_second_call(&fx);
  leg_vertical_group_reconfig(&fx);
  leg_group_horizontal_relayout(&fx);
  leg_group_h0(&fx);
  leg_default_side_bar(&fx);
  leg_group_bracket_rotated(&fx);
  leg_minus90(&fx);
  leg_rotation_setter();
  leg_inverse_rotation(&fx);
  leg_popup_destroy(&fx);
  leg_popup_vertical_bracket(&fx);
  leg_chained_cancellation();

  /* Keep one animation live across bar_manager_destroy: removing items
     cancels animations, so the animator must still be alive at that point
     (ASan catches the old destroy-first order). The animation is appended
     directly to avoid creating a display link in a test. */
  struct animation* live = animation_create();
  animation_setup(live, fx.group_member, test_animation_update, 0, 1, 100,
                  INTERP_FUNCTION_LINEAR);
  g_bar_manager.animator.animations
    = realloc(g_bar_manager.animator.animations, sizeof(struct animation*));
  g_bar_manager.animator.animations[0] = live;
  g_bar_manager.animator.animation_count = 1;
  bar_manager_destroy(&g_bar_manager);

  printf("length=%lld height=%lld direction=%s %s side-rotation\n",

         (long long)fx.length, (long long)fx.height,
         fx.right.y > 0.9 ? "up" : "down",
         failures ? "FAIL" : "PASS");
  return failures ? 1 : 0;
}
