#include "side_bar_rotation_fixture.h"

void leg_popup_destroy(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  struct bar* bar = &fx->bar;
  /* Popup-destroy regression: removing a host with two popup
     members must remove both members. Index iteration over the live
     popup list skipped the second member when removal compacted the
     list, leaving its parent pointing at the freed host; bar bounds
     then dereferenced parent->popup. After removal the host and member
     pointers are freed, so assert on addresses and manager state only,
     never dereference them. */
  {
    struct bar_item* popup_host = add_geo_item("H", 0, 0);
    struct bar_item* popup_member_a = add_geo_item("PA", 0, 0);
    struct bar_item* popup_member_b = add_geo_item("PB", 0, 0);
    popup_member_a->position = SLOT_POPUP;
    popup_member_b->position = SLOT_POPUP;
    popup_add_item(&popup_host->popup, popup_member_a);
    popup_add_item(&popup_host->popup, popup_member_b);
    expect(popup_host->popup.num_items == 2
           && popup_member_a->parent == popup_host
           && popup_member_b->parent == popup_host,
           "popup host lists both members before removal");

    uint32_t count_before = g_bar_manager.bar_item_count;
    bar_manager_remove_item(&g_bar_manager, popup_host);

    expect(g_bar_manager.bar_item_count == count_before - 3,
           "host removal removes both popup members");
    bool still_registered = false;
    for (uint32_t i = 0; i < g_bar_manager.bar_item_count; i++) {
      struct bar_item* item = g_bar_manager.bar_items[i];
      if (item == popup_host || item == popup_member_a
          || item == popup_member_b) still_registered = true;
    }
    expect(!still_registered, "no removed popup item stays registered");

    bool dangling_parent = false;
    for (uint32_t i = 0; i < g_bar_manager.bar_item_count; i++) {
      if (g_bar_manager.bar_items[i]->parent == popup_host) dangling_parent = true;
    }
    expect(!dangling_parent, "no survivor keeps the freed host as parent");

    /* Redraw path: bar bounds dereferences parent->popup for any
       surviving SLOT_POPUP item. */
    bar_calculate_bounds(bar);
  }
}

void leg_popup_vertical_bracket(struct fixture* fx) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  struct bar* bar = &fx->bar;
  /* Popup-vertical bracket: popup rows stack by cell height only, so
     along-axis pads are 0, and the cross span is the member frame
     union (padding_left offsets differ, second row wider). */
  {
    struct bar_item* popup_host = add_geo_item("PH", 0, 0);
    struct bar_item* popup_bracket = add_geo_item("PG", 0, 0);
    struct bar_item* popup_row_a = add_geo_item("A", 10, 9);
    struct bar_item* popup_row_b = add_geo_item("ABCDE", 2, 1);
    popup_row_b->custom_width = bar_item_get_length(popup_row_b, false) + 60;
    popup_row_b->has_const_width = true;

    popup_bracket->type = BAR_COMPONENT_GROUP;
    popup_bracket->position = SLOT_POPUP;
    popup_bracket->group = group_create();
    group_init(popup_bracket->group);
    group_add_member(popup_bracket->group, popup_bracket);
    popup_row_a->position = SLOT_POPUP;
    popup_row_b->position = SLOT_POPUP;
    popup_add_item(&popup_host->popup, popup_bracket);
    popup_add_item(&popup_host->popup, popup_row_a);
    popup_add_item(&popup_host->popup, popup_row_b);
    group_add_member(popup_bracket->group, popup_row_a);
    group_add_member(popup_bracket->group, popup_row_b);

    popup_host->popup.horizontal = false;
    popup_host->popup.drawing = true;
    popup_set_slot(&popup_host->popup, bar_window_slot(bar));
    popup_host->popup.anchor = (CGPoint){500, 600};

    struct bar** saved_bars = g_bar_manager.bars;
    uint32_t saved_bar_count = g_bar_manager.bar_count;
    uint32_t saved_active_adid = g_bar_manager.active_adid;
    g_bar_manager.bars = malloc(sizeof(struct bar*));
    g_bar_manager.bars[0] = bar;
    g_bar_manager.bar_count = 1;
    g_bar_manager.active_adid = 1;
    popup_calculate_bounds(&popup_host->popup, bar);
    free(g_bar_manager.bars);
    g_bar_manager.bars = saved_bars;
    g_bar_manager.bar_count = saved_bar_count;
    g_bar_manager.active_adid = saved_active_adid;

    struct window* win_row_a = popup_row_a->windows[0];
    struct window* win_row_b = popup_row_b->windows[0];
    CGPoint shadow_popup_bracket
      = bar_item_calculate_shadow_offsets(popup_bracket);
    CGFloat span_y = win_row_b->origin.y + win_row_b->frame.size.height
                     - win_row_a->origin.y;
    CGFloat min_x = win_row_a->origin.x < win_row_b->origin.x
                    ? win_row_a->origin.x : win_row_b->origin.x;
    CGFloat max_x = win_row_a->origin.x + win_row_a->frame.size.width;
    CGFloat right_b = win_row_b->origin.x + win_row_b->frame.size.width;
    if (right_b > max_x) max_x = right_b;
    expect(near(win_row_b->frame.size.width, popup_row_b->custom_width)
           && max_x - min_x > win_row_a->frame.size.width,
           "popup second row is wider (cross union discriminates)");
    expect(near(popup_bracket->group->bounds.origin.y, win_row_a->origin.y),
           "popup vertical bracket origin has no along padding");
    expect(near(popup_bracket->group->bounds.size.height,
                span_y + shadow_popup_bracket.x + shadow_popup_bracket.y),
           "popup vertical bracket length has no along pads");
    expect(near(popup_bracket->group->bounds.origin.x, min_x)
           && near(popup_bracket->group->bounds.size.width, max_x - min_x),
           "popup vertical bracket cross span unions member frames");
  }
}

void leg_chained_cancellation(void) {
  bar_manager_active_config(&g_bar_manager)->position = BAR_SIDE_LEFT;
  bar_manager_active_config(&g_bar_manager)->label_rotation = -90;
  /* Chained cancellation: removing a locked predecessor must promote
     its successor (waiting=false) so it runs and drains. */
  {
    int anim_target = -999;
    struct animation* first = animation_create();
    struct animation* second = animation_create();
    animation_setup(first, &anim_target, tracking_animation_update,
                    0, 111, 60, INTERP_FUNCTION_LINEAR);
    animation_setup(second, &anim_target, tracking_animation_update,
                    111, 222, 60, INTERP_FUNCTION_LINEAR);
    first->locked = true;
    first->next = second;
    second->previous = first;
    second->waiting = true;

    uint32_t base_count = g_bar_manager.animator.animation_count;
    double saved_clock = g_bar_manager.animator.clock;
    g_bar_manager.animator.animations
      = realloc(g_bar_manager.animator.animations,
                sizeof(struct animation*)*(base_count + 2));
    g_bar_manager.animator.animations[base_count] = first;
    g_bar_manager.animator.animations[base_count + 1] = second;
    g_bar_manager.animator.animation_count = base_count + 2;
    g_bar_manager.animator.clock = 1000;

    animator_cancel_locked(&g_bar_manager.animator,
                           &anim_target, tracking_animation_update);
    expect(!second->waiting && second->previous == NULL,
           "cancel locked predecessor promotes successor");
    expect(g_bar_manager.animator.animation_count == base_count + 1,
           "cancel locked predecessor removes only the predecessor");

    animator_update(&g_bar_manager.animator, 5000);
    expect(anim_target == 111, "promoted successor runs on next frame");

    animator_update(&g_bar_manager.animator, 6000);
    expect(anim_target == 222
           && g_bar_manager.animator.animation_count == base_count,
           "promoted successor finishes and drains");
    g_bar_manager.animator.clock = saved_clock;
  }
}
