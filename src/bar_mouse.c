#include "bar_manager.h"
#include "bar.h"

// Hit-testing and the global mouse state live here; bar_manager.c keeps
// lifetime and dispatch.
struct bar_item* bar_manager_get_item_by_point(struct bar_manager* bar_manager, CGPoint point, struct window** window_out) {
  // A bracket frame spans its members, so a bracket listed before a member
  // would capture the member's click. Non-group items win first; groups
  // are only hit where no member contains the point.
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < bar_manager->bar_item_count; i++) {
      struct bar_item* bar_item = bar_manager->bar_items[i];
      if (!bar_item->drawing) continue;
      if (pass == 0 && bar_item->type == BAR_COMPONENT_GROUP) continue;
      if (pass == 1 && bar_item->type != BAR_COMPONENT_GROUP) continue;

      for (int adid = 1; adid <= bar_item->num_windows; adid++) {
        struct window* window = bar_item_peek_window(bar_item, adid);
        if (!window) continue;

        CGRect frame = window->frame;
        frame.origin = window->origin;
        if (cgrect_contains_point(&frame, &point)) {
          if (window_out) *window_out = window;
          return bar_item;
        }
      }
    }
  }
  return NULL;
}

struct bar_item* bar_manager_get_item_by_wid(struct bar_manager* bar_manager, uint32_t wid, struct window** window_out) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (!bar_item->drawing) continue;

    for (int adid = 1; adid <= bar_item->num_windows; adid++) {
      struct window* window = bar_item_peek_window(bar_item, adid);
      if (!window) continue;

      if (window->id == wid) {
        if (window_out) *window_out = window;
        return bar_item;
      }
    }
  }
  return NULL;
}

struct bar* bar_manager_get_bar_by_wid(struct bar_manager* bar_manager, uint32_t wid) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (bar_manager->bars[i] && bar_manager->bars[i]->window.id == wid) {
      return bar_manager->bars[i];
    }
  }
  return NULL;
}

bool bar_manager_mouse_over_any_bar(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (bar_manager->bars[i] && bar_manager->bars[i]->mouse_over) return true;
  }
  return false;
}

struct popup* bar_manager_get_popup_by_wid(struct bar_manager* bar_manager, uint32_t wid) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (!bar_item->drawing || !bar_item->popup.drawing) {
      continue;
    }

    struct window* window = &bar_item->popup.window;

    if (window->id == wid) {
      return &bar_item->popup;
    }
  }
  return NULL;
}

struct popup* bar_manager_get_popup_by_point(struct bar_manager* bar_manager, CGPoint point) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (!bar_item->drawing || !bar_item->popup.drawing) {
      continue;
    }

    struct window* window = &bar_item->popup.window;

    CGRect frame = window->frame;
    frame.origin = window->origin;

    if (CGRectContainsPoint(frame, point)) return &bar_item->popup;
  }
  return NULL;

}

struct bar* bar_manager_get_bar_by_point(struct bar_manager* bar_manager, CGPoint point) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (!bar_manager->bars[i]) continue;
    struct window* window = &bar_manager->bars[i]->window;

    CGRect frame = window->frame;
    frame.origin = window->origin;

    if (CGRectContainsPoint(frame, point)) return bar_manager->bars[i];
  }
  return NULL;
}

bool bar_manager_mouse_over_any_popup(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    struct bar_item* bar_item = bar_manager->bar_items[i];
    if (!bar_item->drawing || !bar_item->popup.drawing) {
      continue;
    }
    if (bar_item->popup.mouse_over) return true;
  }
  return false;
}

void bar_manager_handle_mouse_entered_global(struct bar_manager* bar_manager) {
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_MOUSE_ENTERED_GLOBAL,
                                    NULL                                   );
}

void bar_manager_clear_mouse_over(struct bar_manager* bar_manager) {
  for (int i = 0; i < bar_manager->bar_count; i++) {
    if (bar_manager->bars[i]) bar_manager->bars[i]->mouse_over = false;
  }
  for (int i = 0; i < bar_manager->bar_item_count; i++) {
    bar_manager->bar_items[i]->popup.mouse_over = false;
  }
}

void bar_manager_handle_mouse_exited_global(struct bar_manager* bar_manager) {
  // The pointer is over no bar and no popup, whichever window reported it.
  bar_manager_clear_mouse_over(bar_manager);
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_MOUSE_EXITED_GLOBAL,
                                    NULL                                  );

  bar_manager_handle_mouse_exited(bar_manager, NULL);
}

void bar_manager_handle_mouse_scrolled_global(struct bar_manager* bar_manager, int scroll_delta, uint32_t adid, uint32_t modifier) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  char delta_ver_str[32];
  snprintf(delta_ver_str, 32, "%d", scroll_delta);
  env_vars_set(&env_vars,
               string_copy("SCROLL_DELTA"),
               string_copy(delta_ver_str));

  char info_str[256];
  snprintf(info_str, 256, "{\n"
                          "\t\"delta\": %d,\n"
                          "\t\"modifier\": \"%s\",\n"
                          "\t\"modfier_code\": %u\n"
                          "}\n",
                          scroll_delta,
                          get_modifier_description(modifier),
                          modifier                           );

  env_vars_set(&env_vars, string_copy("INFO"), string_copy(info_str));

  char adid_str[32];
  snprintf(adid_str, 32, "%u", adid);
  env_vars_set(&env_vars,
               string_copy("DID"),
               string_copy(adid_str));

  env_vars_set(&env_vars,
               string_copy("MODIFIER"),
               string_copy(get_modifier_description(modifier)));

  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_MOUSE_SCROLLED_GLOBAL,
                                    &env_vars                               );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_mouse_entered(struct bar_manager* bar_manager, struct bar_item* bar_item, struct window* window) {
  if (!bar_item) return;
  bar_item_mouse_entered(bar_item, window);
}

void bar_manager_handle_mouse_exited(struct bar_manager* bar_manager, struct bar_item* bar_item) {
  if (!bar_item) {
    for (int i = 0; i < bar_manager->bar_item_count; i++)
      bar_item_mouse_exited(bar_manager->bar_items[i]);
  } else {
    bar_item_mouse_exited(bar_item);
  }
}
