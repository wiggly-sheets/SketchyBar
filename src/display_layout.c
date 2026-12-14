#include "bar_manager.h"
#include "bar.h"
#include "display.h"

bool bar_manager_update_shown(struct bar_manager* bar_manager) {
  bool changed = false;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    bool was_shown = bar->shown;
    bar->shown = bar_manager_bar_belongs_on_space(bar_manager,
                                                  bar,
                                                  display_space_id(bar->did));

    if (was_shown == bar->shown) continue;
    bar_manager->needs_ordering |= bar->shown;
    changed = true;
  }

  if (changed) {
    // bar_resize is what parks a hidden bar off screen, so a visibility change
    // only lands if the resize pass runs.
    bar_manager->bar_needs_resize = true;
    bar_manager->bar_needs_update = true;
  }

  return changed;
}

// The displays the bar configuration asks for, in arrangement order. Both the
// initial build and the display change reconciliation use this list, so they
// cannot disagree about where bars belong.
uint32_t bar_manager_target_displays(struct bar_manager* bar_manager, struct display_target targets[32]) {
  if (bar_manager->displays == DISPLAY_MAIN_PATTERN) {
    uint32_t did = display_main_display_id();
    // display_arrangement returns 0 while the main display is missing from the
    // managed list mid-reconfiguration; adid 0 indexes windows[-1].
    uint32_t adid = display_arrangement(did);
    targets[0] = (struct display_target){ did, adid > 0 ? adid : 1 };
    return 1;
  }

  uint32_t count = 0;
  uint32_t display_count = display_active_display_count();
  // Arrangement indices cap at 31: adid feeds 1 << adid masks elsewhere.
  for (uint32_t index = 1; index <= display_count && index <= 31; index++) {
    if (!(bar_manager->displays & 1u << (index - 1))) continue;
    targets[count++] = (struct display_target){
      display_arrangement_display_id(index),
      index
    };
  }
  return count;
}

// Auxiliary teardown for a bar about to be destroyed: close drawing
// popups anchored on its adid and hide its tooltip. Popup container
// windows and the tooltip window are not per-adid item windows, so the
// item-window removal loops at the call sites miss them and a new bar
// at the same adid would reuse stale window ids on the dead display's
// space (popup_draw only creates a window when !window.id). Shared by
// the reconcile destroy path and the full reset path, which destroy
// bars the same way. Item windows themselves are removed by callers.
void bar_manager_teardown_dying_bar(struct bar_manager* bar_manager, struct bar* bar) {
  if (!bar) return;
  for (int j = 0; j < bar_manager->bar_item_count; j++) {
    struct popup* popup = &bar_manager->bar_items[j]->popup;
    if (popup->drawing && popup_on_bar(popup, bar_window_slot(bar)))
      popup_set_drawing(popup, false);
  }
  if (bar_manager->tooltip.window.id
      && bar_manager_tooltip_bar(bar_manager) == bar)
    tooltip_hide(&bar_manager->tooltip);
}

// Brings the bars in line with the current display layout without tearing
// down bars whose display and arrangement index are unchanged. Item windows
// are stored per arrangement index, so a bar is only kept when both its
// display id and its arrangement index still match; every other bar is
// destroyed (with its item windows) before any new bar is created, so a new
// bar never inherits stale item windows at a reused arrangement index.
void bar_manager_reconcile_bars(struct bar_manager* bar_manager) {
  bool hide_all;
  uint32_t adid_mask;
  bar_manager_snapshot_hidden(bar_manager, &hide_all, &adid_mask);
  struct display_target targets[32];
  uint32_t target_count = bar_manager_target_displays(bar_manager, targets);
  uint32_t pair_count = target_count * bar_manager->config_count;
  struct bar* kept[BAR_CONFIG_MAX * 32] = { NULL };
  struct bar** dying = bar_manager->bar_count
                       ? malloc(sizeof(struct bar*) * bar_manager->bar_count)
                       : NULL;
  uint32_t dying_count = 0;

  bool main_pattern = bar_manager->displays == DISPLAY_MAIN_PATTERN;
  bar_manager_reset_bar_association(bar_manager);
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    bool matched = false;
    for (uint32_t c = 0; c < bar_manager->config_count; c++) {
      for (uint32_t j = 0; j < target_count; j++) {
        uint32_t pair_index = c * target_count + j;
        if (kept[pair_index] || targets[j].adid != bar->adid || c != bar->config) continue;
        // With display=main the single bar keeps its arrangement slot across
        // display changes, so its windows can stay. Rebuilding them blocks the
        // main thread on WindowServer while the bar draws nothing.
        if (targets[j].did != bar->did && !main_pattern) continue;
        uint32_t old_did = bar->did;
        bar->did = targets[j].did;
        // A kept bar can move displays; dsid must follow did, not only the
        // space-change path below.
        bar->dsid = display_space_id(bar->did);
        // Under the main pattern a did change strands non-sticky windows on
        // the old display's space, and pre-updating dsid here means the
        // space-change handler below never sees a dsid change to move them.
        // Move bar, item and popup windows (via bar_item_change_space) now.
        if (targets[j].did != old_did && !bar_manager->sticky)
          bar_change_space(bar, bar->dsid);
        kept[pair_index] = bar;
        matched = true;
        break;
      }
      if (matched) break;
    }
    if (matched) continue;

    // Defer destruction: teardown below resolves bars through bars[],
    // which must stay fully valid (no freed slots) across all dying
    // bars. Collected here, torn down in phase 1, destroyed in phase 2.
    dying[dying_count++] = bar;
  }

  for (uint32_t i = 0; i < dying_count; i++) {
    bar_manager_teardown_dying_bar(bar_manager, dying[i]);
  }
  for (uint32_t i = 0; i < dying_count; i++) {
    for (int j = 0; j < bar_manager->bar_item_count; j++) {
      bar_item_remove_window(bar_manager->bar_items[j], bar_window_slot(dying[i]));
    }
    bar_destroy(dying[i]);
  }
  free(dying);

  bar_manager->bars = (struct bar **) realloc(
                              bar_manager->bars,
                              sizeof(struct bar *) * pair_count);
  bar_manager->bar_count = 0;

  for (uint32_t c = 0; c < bar_manager->config_count; c++) {
    for (uint32_t j = 0; j < target_count; j++) {
      uint32_t pair_index = c * target_count + j;
      if (kept[pair_index]) {
        struct bar* bar = kept[pair_index];
        bar->sid = mission_control_index(display_space_id(bar->did));
        bar_manager->bars[bar_manager->bar_count++] = bar;
      } else {
        bool hidden = hide_all
                      || (targets[j].adid >= 1 && targets[j].adid <= 32
                          && (adid_mask & (1u << (targets[j].adid - 1))));
        struct bar* bar = bar_manager_create_bar(bar_manager, targets[j], c, hidden);
        bar_manager->bars[bar_manager->bar_count++] = bar;
        bar_manager->needs_ordering = true;
      }
    }
  }

  bar_manager_recompute_any_bar_hidden(bar_manager);
  bar_manager_update_active_display(bar_manager);
}

void bar_manager_apply_display_layout(struct bar_manager* bar_manager, bool rebuild) {
  bar_manager_update_active_display(bar_manager);

  bar_manager_freeze(bar_manager);
  if (rebuild) bar_manager_reset(bar_manager);
  else bar_manager_reconcile_bars(bar_manager);
  bar_manager_unfreeze(bar_manager);
  bar_manager_refresh(bar_manager, true);

  bar_manager_handle_display_change(bar_manager);
  bar_manager_handle_space_change(bar_manager, true);
  animator_renew_display_link(&bar_manager->animator);
}

bool bar_manager_handle_space_change(struct bar_manager* bar_manager, bool forced) {
  if (bar_manager->sleeps || !display_active_display_count()) return false;
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  // One entry is at most ~38 chars ("\t\"display-%d\": %d,\n" with two
  // 10-digit numbers), so 40 per bar never truncates; the closing-brace
  // write below is still bounds-checked.
  char info[40 * bar_manager->bar_count + 4];
  uint32_t info_size = sizeof(info);
  info[0] = '{';
  info[1] = '\n';
  uint32_t cursor = 2;
  char separator[] = ",";
  uint32_t emitted_total = 0;
  for (int i = 0; i < bar_manager->bar_count; i++)
    if (bar_manager->bars[i]->config == 0) emitted_total++;
  uint32_t emitted = 0;
  bar_manager_freeze(bar_manager);
  bool force_refresh = false;
  bool changed = forced;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    uint64_t dsid = display_space_id(bar_manager->bars[i]->did);
    uint32_t sid = mission_control_index(dsid);
    changed |= bar_manager->bars[i]->sid != sid;
    bar_manager->bars[i]->sid = sid;

    bool was_shown = bar_manager->bars[i]->shown;
    bar_manager->bars[i]->shown = bar_manager_bar_belongs_on_space(
                                                       bar_manager,
                                                       bar_manager->bars[i],
                                                       dsid                 );
    changed |= was_shown != bar_manager->bars[i]->shown;

    bar_manager->needs_ordering |= !was_shown && bar_manager->bars[i]->shown;
    force_refresh |= !was_shown && bar_manager->bars[i]->shown;
    force_refresh |= !bar_manager->bars[i]->shown && was_shown;

    if (bar_manager->bars[i]->dsid != dsid) {
      changed = true;
      bar_manager->bars[i]->dsid = dsid;
      if (!bar_manager->sticky && bar_manager->bars[i]->shown)
        bar_change_space(bar_manager->bars[i], dsid);
      // The menu bar may be revealed on one space and hidden on another.
      bar_update_window_level(bar_manager->bars[i]);
    }
    if (bar_manager->bars[i]->config != 0) continue;
    emitted++;
    if (emitted == emitted_total)
      separator[0] = '\0';

    snprintf(info + cursor, info_size - cursor,
                            "\t\"display-%d\": %d%s\n",
                            bar_manager->bars[i]->adid,
                            bar_manager->bars[i]->sid,
                            separator                                );
    cursor = strlen(info);
  }

  // macOS posts several active-space notifications per switch. Scripts only
  // need the ones that change a display's space or the focused display.
  uint32_t active_adid = display_active_display_adid();
  changed |= active_adid != bar_manager->space_change_adid;
  bar_manager->space_change_adid = active_adid;
  if (!changed) {
    bar_manager_unfreeze(bar_manager);
    env_vars_destroy(&env_vars);
    return false;
  }

  if (cursor + 2 > info_size) cursor = info_size - 2;
  info[cursor] = '}';
  info[cursor + 1] = '\0';
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(info));

  bar_manager_update_space_components(bar_manager, forced);
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_SPACE_CHANGE,
                                    &env_vars                      );


  bar_manager_unfreeze(bar_manager);
  bar_manager_refresh(bar_manager, force_refresh);
  env_vars_destroy(&env_vars);
  return true;
}
