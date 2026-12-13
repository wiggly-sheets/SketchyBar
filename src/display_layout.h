#pragma once
#include <stdbool.h>
#include <stdint.h>

struct bar_manager;
struct bar;

struct display_target {
  uint32_t did;
  uint32_t adid;
};

// Display-layout cluster (display_layout.c): the display build/reconcile entry
// points keep their bar_manager names because message.c and the event dispatch
// in bar_manager.c call them.
uint32_t bar_manager_target_displays(struct bar_manager* bar_manager, struct display_target targets[32]);
void bar_manager_reconcile_bars(struct bar_manager* bar_manager);
void bar_manager_teardown_dying_bar(struct bar_manager* bar_manager, struct bar* bar);
void bar_manager_apply_display_layout(struct bar_manager* bar_manager, bool rebuild);
bool bar_manager_update_shown(struct bar_manager* bar_manager);
bool bar_manager_handle_space_change(struct bar_manager* bar_manager, bool forced);
