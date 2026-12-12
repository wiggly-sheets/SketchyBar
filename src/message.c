#include <limits.h>
#include "message.h"
#include "app_windows.h"
#include "bar_manager.h"
#include "misc/defines.h"
#include "hotload.h"
#include "misc/helpers.h"
#include "volume.h"
#include "media.h"
#include "wifi.h"
#include "power.h"

extern struct bar_manager g_bar_manager;

// Displays the following --bar properties apply to. A --display domain sets it,
// and every message starts over at "all", so a selector never leaks between
// invocations of the client.
static uint32_t g_display_selector = DISPLAY_SELECTOR_ALL;

static struct bar_item** get_bar_items_for_regex(struct token reg, FILE* rsp, uint32_t* count) {
  struct bar_item** bar_items = NULL;

  char* regstring = malloc(sizeof(char)*(reg.length - 1));
  memcpy(regstring, &reg.text[1], reg.length - 2);
  regstring[reg.length - 2] = '\0';
  regex_t regex;
  int reti;
  reti = regcomp(&regex, regstring, 0);
  free(regstring);
  if (reti) {
    respond(rsp, "[!] Regex: Could not compile regex '%s'\n", reg.text);
    return NULL;
  }

  for (int i = 0; i < g_bar_manager.bar_item_count; i++) {
    struct bar_item* bar_item = g_bar_manager.bar_items[i];

    reti = regexec(&regex, bar_item->name, 0, NULL, 0);
    if (!reti) {
      ++*count;
      bar_items = realloc(bar_items, sizeof(struct bar_item*)* *count);
      bar_items[*count - 1] = bar_item;
    }
    else if (reti != REG_NOMATCH) {
      char buf[1024];
      regerror(reti, &regex, buf, sizeof(buf));
      respond(rsp, "[!] Regex: Regex match failed '%s'\n", buf);
      regfree(&regex);
      free(bar_items);
      return NULL;
    }
  }
  if (!bar_items) {
    respond(rsp, "[?] Regex: No match found for regex '%s'\n", reg.text);
  }
  regfree(&regex);
  return bar_items;
}

static void handle_domain_subscribe(FILE* rsp, struct token domain, char* message) {
  struct token name = get_token(&message);

  int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                name.text    );
  if (item_index_for_name < 0) {
    respond(rsp, "[!] Subscribe: Item not found '%s'\n", name.text);
    return;
  }
  struct bar_item* bar_item = g_bar_manager.bar_items[item_index_for_name];

  bar_item_parse_subscribe_message(bar_item, message, rsp);
}

static void handle_domain_trigger(FILE* rsp, struct token domain, char* message) {
  struct token event = get_token(&message);
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  struct token token = get_token(&message);
  while (token.text && token.length > 0) {
    struct key_value_pair key_value_pair = get_key_value_pair(token.text, '=');

    if (key_value_pair.key && key_value_pair.value) {
      env_vars_set(&env_vars,
                   string_copy(key_value_pair.key),
                   string_copy(key_value_pair.value));
    }

    token = get_token(&message);
  }

  if (token_equals(event, COMMAND_SUBSCRIBE_SPACE_CHANGE)) {
    bar_manager_handle_space_change(&g_bar_manager, true);
  } else if (token_equals(event, COMMAND_SUBSCRIBE_DISPLAY_CHANGE)) {
    bar_manager_handle_display_change(&g_bar_manager);
  } else if (token_equals(event, COMMAND_SUBSCRIBE_SPACE_WINDOWS_CHANGE)) {
    forced_space_windows_event();
  } else if (token_equals(event, COMMAND_SUBSCRIBE_VOLUME_CHANGE)) {
    forced_volume_event();
  } else if (token_equals(event, COMMAND_SUBSCRIBE_MEDIA_CHANGE)) {
    forced_media_change_event();
  } else if (token_equals(event, COMMAND_SUBSCRIBE_WIFI_CHANGE)) {
    forced_network_event();
  } else if (token_equals(event, COMMAND_SUBSCRIBE_POWER_SOURCE_CHANGE)) {
    forced_power_event();
  } else if (token_equals(event, COMMAND_SUBSCRIBE_BATTERY_CHANGE)) {
    forced_battery_event();
  } else {
    bar_manager_custom_events_trigger(&g_bar_manager, event.text, &env_vars);
  }
  env_vars_destroy(&env_vars);
}

static void handle_domain_push(FILE* rsp, struct token domain, char* message) {
  struct token name = get_token(&message);

  int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                name.text    );

  if (item_index_for_name < 0) {
    respond(rsp, "[!] Push: Item '%s' not found\n", name.text);
    return;
  }
  struct bar_item* bar_item = g_bar_manager.bar_items[item_index_for_name];
  if (bar_item->type != BAR_COMPONENT_GRAPH) {
    respond(rsp, "[!] Push: Item '%s' not a graph\n", name.text);
    return;
  }
  struct token y = get_token(&message);
  while (y.text && y.length > 0) {
    graph_push_back(&bar_item->graph, token_to_float(y));
    y = get_token(&message);
  }
  bar_item_needs_update(bar_item);
}

static void handle_domain_rename(FILE* rsp, struct token domain, char* message) {
  struct token old_name  = get_token(&message);
  struct token new_name  = get_token(&message);
  int item_index_for_old_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                    old_name.text);
  int item_index_for_new_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                    new_name.text);
  if (item_index_for_old_name < 0 || item_index_for_new_name >= 0) {
    respond(rsp, "[!] Rename: Failed to rename item: %s -> %s\n", old_name.text,
                                                                  new_name.text);
    return;
  }
  bar_item_set_name(g_bar_manager.bar_items[item_index_for_old_name],
                    token_to_string(new_name)                        );
}

static void handle_domain_clone(FILE* rsp, struct token domain, char* message) {
  struct token name = get_token(&message);
  struct token parent = get_token(&message);
  struct token modifier = get_token(&message);
  struct bar_item* parent_item = NULL;

  int parent_index = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                         parent.text    );

  if (parent_index >= 0)
    parent_item = g_bar_manager.bar_items[parent_index];
  else {
    respond(rsp, "[!] Clone: Parent Item '%s' not found\n", parent.text);
    return;
  }

  if (bar_manager_get_item_index_for_name(&g_bar_manager, name.text) >= 0) {
    respond(rsp, "[?] Clone: Item '%s' already exists\n", name.text);
    return;
  }
  struct bar_item* bar_item = bar_manager_create_item(&g_bar_manager);
  bar_item_inherit_from_item(bar_item, parent_item);
  if (!bar_item_set_name(bar_item, token_to_string(name))) {
    respond(rsp, "[!] Clone: Illegal name '%s'\n", name.text);
    bar_manager_remove_item(&g_bar_manager, bar_item);
    return;
  }
  if (token_equals(modifier, ARGUMENT_COMMON_VAL_BEFORE))
    bar_manager_move_item(&g_bar_manager, bar_item, parent_item, true);
  else if (token_equals(modifier, ARGUMENT_COMMON_VAL_AFTER))
    bar_manager_move_item(&g_bar_manager, bar_item, parent_item, false);
  bar_item_needs_update(bar_item);
}

// Parses the required positive setup size for a graph/slider/ring add.
// max_size 0 disables the upper bound. On failure responds and returns
// false; the caller then removes the item.
static bool bar_item_parse_setup_size(FILE* rsp,
                                      char** message,
                                      const char* item_name,
                                      const char* component,
                                      const char* unit,
                                      uint32_t max_size,
                                      uint32_t* size_out) {
  struct token size_token = get_token(message);
  int size_value = token_to_int(size_token);
  if (size_token.length == 0 || size_value <= 0) {
    respond(rsp,
            "[!] Add %s: %s %s must be positive\n",
            item_name,
            component,
            unit);
    return false;
  }
  if (max_size && (uint32_t)size_value > max_size) {
    respond(rsp,
            "[!] Add %s: %s %s must be at most %u\n",
            item_name,
            component,
            unit,
            max_size);
    return false;
  }
  *size_out = (uint32_t)size_value;
  return true;
}

static void handle_domain_add(FILE* rsp, struct token domain, char* message) {
  struct token command  = get_token(&message);

  if (token_equals(command, COMMAND_ADD_EVENT)) {
    struct token event = get_token(&message);
    if (strlen(message) > 0)
      custom_events_append(&g_bar_manager.custom_events,
                           token_to_string(event),
                           token_to_string(get_token(&message)));
    else custom_events_append(&g_bar_manager.custom_events,
                              token_to_string(event),
                              NULL                         );
    return;
  }

  struct token name = get_token(&message);
  struct token position = get_token(&message);

  if (bar_manager_get_item_index_for_name(&g_bar_manager, name.text) >= 0) {
    respond(rsp, "[?] Add: Item '%s' already exists\n", name.text);
    return;
  }
  struct bar_item* bar_item = bar_manager_create_item(&g_bar_manager);

  if (!bar_item_set_type(bar_item, command.text)) {
    respond(rsp, "[?] Add %s: Invalid type '%s', assuming 'item'\n",
                 name.text,
                 command.text                                           );
  }

  if (bar_item->type != BAR_COMPONENT_GROUP &&
      !bar_item_set_position(bar_item, position.text)) {
    respond(rsp, "[!] Add %s: Illegal position '%s'\n", name.text,
                                                        position.text);
    bar_manager_remove_item(&g_bar_manager, bar_item);
    return;
  }

  if (!bar_item_set_name(bar_item, token_to_string(name))) {
    respond(rsp, "[!] Add: Illegal name '%s'\n", name.text);
    bar_manager_remove_item(&g_bar_manager, bar_item);
    return;
  }

  if (token_equals(command, COMMAND_ADD_ITEM)) {
  } else if (command.length > 0) {
    if (bar_item->type == BAR_COMPONENT_GRAPH) {
      uint32_t width_value;
      if (!bar_item_parse_setup_size(rsp, &message, name.text,
                                     "Graph", "width", GRAPH_WIDTH_MAX,
                                     &width_value)) {
        bar_manager_remove_item(&g_bar_manager, bar_item);
        return;
      }
      graph_setup(&bar_item->graph, width_value);
    }
    else if (bar_item->type == BAR_COMPONENT_SLIDER) {
      uint32_t width_value;
      if (!bar_item_parse_setup_size(rsp, &message, name.text,
                                     "Slider", "width", SLIDER_WIDTH_MAX,
                                     &width_value)) {
        bar_manager_remove_item(&g_bar_manager, bar_item);
        return;
      }
      slider_setup(&bar_item->slider, width_value);
    }
    else if (bar_item->type == BAR_COMPONENT_RING) {
      uint32_t diameter_value;
      if (!bar_item_parse_setup_size(rsp, &message, name.text,
                                     "Ring", "diameter", RING_DIAMETER_MAX,
                                     &diameter_value)) {
        bar_manager_remove_item(&g_bar_manager, bar_item);
        return;
      }
      ring_setup(&bar_item->ring, diameter_value);
    }
    else if (bar_item->type == BAR_COMPONENT_ALIAS) {
      char* tmp_name = string_copy(name.text);
      struct key_value_pair key_value_pair = get_key_value_pair(tmp_name, ',');
      if (!key_value_pair.key || !key_value_pair.value)
        alias_setup(&bar_item->alias, token_to_string(name), NULL);
      else
        alias_setup(&bar_item->alias,
                    string_copy(key_value_pair.key),
                    string_copy(key_value_pair.value));

      free(tmp_name);
    }
    else if (bar_item->type == BAR_COMPONENT_GROUP) {
      struct token member = position;
      bool first = true;
      while (member.text && member.length > 0) {

        uint32_t count = 0;
        struct bar_item** bar_items = NULL;

        if (member.length > 1 && member.text[0] == REGEX_DELIMITER
            && member.text[member.length - 1] == REGEX_DELIMITER  ) {
          bar_items = get_bar_items_for_regex(member, rsp, &count);
        }
        else {
          int index = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                          member.text    );

          if (index >= 0) {
            bar_items = realloc(bar_items, sizeof(struct bar_item*));
            bar_items[0] = g_bar_manager.bar_items[index];
            count = 1;
          }
          else {
            respond(rsp, "[?] Add (Group) %s: Failed to add member '%s', item not found\n", bar_item->name, member.text);
          }
        }

        if (bar_items && count > 0) {
          for (int i = 0; i < count; i++) {
            if (first) {
              if (bar_items[i]->position == SLOT_POPUP) {
                if (bar_items[i]->parent) {
                  popup_add_item(&bar_items[i]->parent->popup, bar_item);
                  bar_item->position = SLOT_POPUP;
                } else {
                  respond(rsp, "[!] Add (Group) %s: Member '%s' has no popup host\n", bar_item->name, bar_items[i]->name);
                }
              }
              first = false;
            }
            group_add_member(bar_item->group, bar_items[i]);
          }
          free(bar_items);
        } else if (first) {
          // bar_manager_remove_item frees bar_item; return instead of
          // break so the popup block below cannot read it.
          bar_manager_remove_item(&g_bar_manager, bar_item);
          return;
        }
        member = get_token(&message);
      }
    }
  }

  if (position.text[0] == SLOT_POPUP) {
    char* pair = string_copy(position.text);
    struct key_value_pair key_value_pair = get_key_value_pair(pair, '.');
    if (key_value_pair.key && key_value_pair.value) {
      int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                    key_value_pair.value);
      if (item_index_for_name < 0) {
        respond(rsp,
                "[!] Add (Popup) %s: Item '%s' is not a valid popup host\n",
                bar_item->name,
                key_value_pair.value);

        free(pair);
        bar_manager_remove_item(&g_bar_manager, bar_item);
        return;
      }
      struct bar_item* target_item = g_bar_manager.bar_items[item_index_for_name];
      if (target_item == bar_item) {
        respond(rsp,
                "[!] Add (Popup) %s: Item '%s' is not a valid popup host\n",
                bar_item->name,
                key_value_pair.value);

        free(pair);
        bar_manager_remove_item(&g_bar_manager, bar_item);
        return;
      }
      popup_add_item(&target_item->popup, bar_item);
    }
    free(pair);
  }

  bar_item_needs_update(bar_item);
}

static void handle_domain_default(FILE* rsp, struct token domain, char* message) {
  // Reset belongs to --default only: --set <item> reset=... must not wipe
  // the defaults as a side effect on a regular item.
  char* cursor = message;
  struct token property = get_token(&cursor);
  if (token_equals(property, COMMAND_DEFAULT_RESET)) {
    bar_item_reset_default();
    return;
  }
  bar_item_parse_set_message(&g_bar_manager.default_item, message, rsp);
}

static bool handle_domain_bar(FILE *rsp, struct token domain, char *message) {
  struct token command  = get_token(&message);
  bool needs_refresh = false;

  if (token_equals(command, PROPERTY_MARGIN)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_margin,
            &g_bar_manager,
            g_bar_manager.margin,
            token_to_int(token)    );

  } else if (token_equals(command, PROPERTY_YOFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_y_offset,
            &g_bar_manager,
            g_bar_manager.background.y_offset,
            token_to_int(token)      );

  } else if (token_equals(command, PROPERTY_BLUR_RADIUS)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_background_blur,
            &g_bar_manager,
            g_bar_manager.blur_radius,
            token_to_int(token)             );

  } else if (token_equals(command, PROPERTY_FONT_SMOOTHING)) {
    struct token state = get_token(&message);
    needs_refresh = bar_manager_set_font_smoothing(&g_bar_manager,
                                                   evaluate_boolean_state(state,
                                                                          g_bar_manager.font_smoothing));
  } else if (token_equals(command, PROPERTY_SHADOW)) {
    struct token state = get_token(&message);
    needs_refresh = bar_manager_set_shadow(&g_bar_manager,
                                           evaluate_boolean_state(state,
                                                                  g_bar_manager.shadow));
  } else if (token_equals(command, PROPERTY_NOTCH_WIDTH)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_notch_width,
            &g_bar_manager,
            g_bar_manager.notch_width,
            token_to_int(token)         );

  } else if (token_equals(command, PROPERTY_NOTCH_OFFSET)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_notch_offset,
            &g_bar_manager,
            g_bar_manager.notch_offset,
            token_to_int(token)         );
  } else if (token_equals(command, PROPERTY_NOTCH_DISPLAY_HEIGHT)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_notch_display_height,
            &g_bar_manager,
            g_bar_manager.notch_display_height,
            token_to_int(token)         );
  } else if (token_equals(command, PROPERTY_HIDDEN)) {
    struct token state = get_token(&message);
    uint32_t adid = 0;
    if (token_equals(state, "current")) {
      adid = display_active_display_adid();

      // bars[] is sparse (only selected arrangement indices have bars),
      // so index by adid-1 is wrong; find the bar by adid. adid == 0
      // keeps the existing no-bar path below.
      struct bar* current_bar = adid > 0
                                ? bar_manager_find_bar_by_adid(&g_bar_manager, adid)
                                : NULL;
      if (current_bar)
        needs_refresh = bar_manager_set_hidden(&g_bar_manager,
                                               adid,
                                               !current_bar->hidden);
      else
        printf("No bar on display %u \n", adid);
    } else needs_refresh = bar_manager_set_hidden(&g_bar_manager,
                                                  adid,
                                                  evaluate_boolean_state(state,
                                                                         g_bar_manager.any_bar_hidden));
  } else if (token_equals(command, PROPERTY_TOPMOST)) {
    struct token token = get_token(&message);
    if (token_equals(token, ARGUMENT_WINDOW)) {
      needs_refresh = bar_manager_set_topmost(&g_bar_manager,
                                              TOPMOST_LEVEL_WINDOW,
                                              g_display_selector,
                                              true                 );
    } else if (token_equals(token, ARGUMENT_MENU)) {
      needs_refresh = bar_manager_set_topmost(&g_bar_manager,
                                              TOPMOST_LEVEL_MENU,
                                              g_display_selector,
                                              true                 );
    } else {
      bool previous = bar_manager_topmost_active(&g_bar_manager,
                                                 g_display_selector);

      needs_refresh = bar_manager_set_topmost(&g_bar_manager,
                                              TOPMOST_LEVEL_ALL,
                                              g_display_selector,
                                              evaluate_boolean_state(token,
                                                                     previous));
    }
  } else if (token_equals(command, PROPERTY_STICKY)) {
    struct token token = get_token(&message);
    needs_refresh = bar_manager_set_sticky(&g_bar_manager,
                                           evaluate_boolean_state(token,
                                                                  g_bar_manager.sticky));
  } else if (token_equals(command, PROPERTY_DISPLAY)) {
    struct token display = get_token(&message);
    // display_selector_parse splits on commas in place (token_split writes
    // '\0' over each comma), so copy the token before parsing and print the
    // copy in errors; printing display.text after parse truncates at the
    // first comma.
    char* display_text = token_to_string(display);

    bool selector_error = false;
    uint32_t selector = display_selector_parse(display, &selector_error);
    if (selector_error || selector == DISPLAY_SELECTOR_NONE) {
      respond(rsp, "[!] Bar: Invalid display '%s'\n",
                   display_text ? display_text : "");
    } else {
      // Map the selector onto the pattern space bar_manager_set_displays
      // expects: all -> every bit, main -> 0, pure index bits pass through.
      // The pattern space cannot represent main+index (main is pattern 0,
      // indistinguishable from "no bits"), so a list containing main next
      // to any other effective token (index bits, all, or notched) is
      // rejected below instead of silently dropping main. all+index is
      // fine (UINT32_MAX already includes main), main alone and duplicate
      // main,main are fine. Single tokens keep exact HEAD parity:
      // all -> DISPLAY_ALL_PATTERN, main -> DISPLAY_MAIN_PATTERN (0),
      // N -> 1u << (N - 1), notched -> resolved index bit or error below.
      // Notched resolves against the live bars; when no notched bar exists
      // there is no index bit to set, so reject instead of applying the
      // main pattern (0) by mistake.
      bool mixed_main = (selector & DISPLAY_SELECTOR_MAIN) != 0
                        && (selector & (DISPLAY_SELECTOR_ALL
                                        | DISPLAY_SELECTOR_NOTCHED
                                        | DISPLAY_SELECTOR_INDEX_MASK)) != 0;
      bool notched_missing = false;
      uint32_t display_pattern;
      if (selector & DISPLAY_SELECTOR_ALL) {
        display_pattern = DISPLAY_ALL_PATTERN;
      } else {
        display_pattern = selector & DISPLAY_SELECTOR_INDEX_MASK;
        if (selector & DISPLAY_SELECTOR_NOTCHED) {
          uint32_t notched = display_selector_resolve(DISPLAY_SELECTOR_NOTCHED,
                                                      &g_bar_manager);
          if (notched == 0) notched_missing = true;
          else display_pattern |= notched;
        }
      }
      if (mixed_main || notched_missing) {
        respond(rsp, "[!] Bar: Invalid display '%s'\n",
                     display_text ? display_text : "");
      } else {
        needs_refresh = bar_manager_set_displays(&g_bar_manager, display_pattern);
      }
    }
    if (display_text) free(display_text);
  } else if (token_equals(command, PROPERTY_POSITION)) {
    struct token position = get_token(&message);
    if (position.length > 0 && bar_manager_position_valid(position.text[0])) {
      needs_refresh = bar_manager_set_position(&g_bar_manager, position.text[0]);
    } else {
      respond(rsp, "[!] Bar: Invalid position '%s'\n", position.text);
    }
  } else if (token_equals(command, PROPERTY_LABEL_ROTATION)) {
    struct token token = get_token(&message);
    // token_to_int is a bare strtol ("abc" -> 0, "90abc" -> 90); require the
    // whole token to be consumed so garbage cannot silently reset rotation.
    char* end = NULL;
    long value = token.length > 0 ? strtol(token.text, &end, 0) : 0;
    bool valid = token.length > 0
                 && end == token.text + token.length
                 && value >= INT_MIN
                 && value <= INT_MAX;
    if (!valid) {
      respond(rsp, "[!] Bar: Invalid label_rotation '%s'\n", token.text);
    } else {
      int degrees = (int)value;
      int normalized = ((degrees % 360) + 360) % 360;
      if (normalized != 0 && normalized != 90 && normalized != 270) {
        respond(rsp, "[!] Bar: Invalid label_rotation '%s'\n", token.text);
      } else {
        needs_refresh = bar_manager_set_label_rotation(&g_bar_manager, degrees);
      }
    }
  } else if (token_equals(command, PROPERTY_CLIP)) {
    respond(rsp, "[!] Bar: Invalid property 'clip'\n");
  } else if (token_equals(command, PROPERTY_HEIGHT)) {
    struct token token = get_token(&message);
    ANIMATE(bar_manager_set_bar_height,
            &g_bar_manager,
            g_bar_manager.background.bounds.size.height,
            token_to_int(token)                         );
  } else if (token_equals(command, PROPERTY_SHOW_IN_FULLSCREEN)) {
      struct token token = get_token(&message);
      bool previous = bar_manager_show_in_fullscreen_active(&g_bar_manager,
                                                            g_display_selector);

      needs_refresh = bar_manager_set_show_in_fullscreen(&g_bar_manager,
          g_display_selector, evaluate_boolean_state(token, previous));
  } else
    needs_refresh = background_parse_sub_domain(&g_bar_manager.background, rsp, command, message);

  return needs_refresh;
}

static char* reformat_batch_key_value_pair(struct token token) {
  struct key_value_pair key_value_pair = get_key_value_pair(token.text, '=');
  if (!key_value_pair.key) return NULL;
  char* rbr_msg = malloc((strlen(key_value_pair.key) + (key_value_pair.value
                                                        ? strlen(key_value_pair.value)
                                                        : 0)
                          + 3) * sizeof(char)                                         );

  pack_key_value_pair(rbr_msg, &key_value_pair);
  return rbr_msg;
}

static char* get_batch_line(char** message) {
  char* cursor = *message;
  bool end_of_batch = false;
  while (true) {
    if (*cursor == '\0' && *(cursor + 1) == '\0') {
      end_of_batch = true;
      break;
    }

    // A new domain starts with "--"; a single '-' is a value (e.g. a
    // negative --push sample) and must stay in this batch line.
    if (*cursor == '\0' && *(cursor + 1) == '-' && *(cursor + 2) == '-')
      break;

    cursor++;
  }
  char* rbr_msg = malloc(sizeof(char) * (cursor - *message + 2));
  memcpy(rbr_msg, *message, sizeof(char) * (cursor - *message + 1));
  *(rbr_msg + (cursor - *message + 1)) = '\0';
  if (end_of_batch) *message = cursor;
  else *message = cursor + 1;
  return rbr_msg;
}

static void handle_domain_query(FILE* rsp, struct token domain, char* message) {
  struct token token = get_token(&message);

  if (token_equals(token, COMMAND_QUERY_DEFAULT_ITEMS)) {
    print_all_menu_items(rsp);
  } else if (token_equals(token, COMMAND_QUERY_ITEM)) {
    struct token name  = get_token(&message);
    int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                  name.text      );
    if (item_index_for_name < 0) {
      respond(rsp, "[!] Query: Item '%s' not found\n", name.text);
      return;
    }
    bar_item_serialize(g_bar_manager.bar_items[item_index_for_name], rsp);
  } else if (token_equals(token, COMMAND_QUERY_BAR)) {
    bar_manager_serialize(&g_bar_manager, rsp);
  } else if (token_equals(token, COMMAND_QUERY_DEFAULTS)) {
    bar_item_serialize(&g_bar_manager.default_item, rsp);
  } else if (token_equals(token, COMMAND_QUERY_EVENTS)) {
    custom_events_serialize(&g_bar_manager.custom_events, rsp);
  } else if (token_equals(token, COMMAND_QUERY_DISPLAYS)) {
    display_serialize(rsp);
  } else {
    struct token name = token;
    int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                  name.text      );
    if (item_index_for_name < 0) {
      respond(rsp, "[!] Query: Invalid query, or item '%s' not found \n", name.text);
      return;
    }
    bar_item_serialize(g_bar_manager.bar_items[item_index_for_name], rsp);
  }
}

static void handle_domain_remove(FILE* rsp, struct token domain, char* message) {
  struct token name = get_token(&message);
  uint32_t count = 0;
  struct bar_item** bar_items = NULL;

  if (name.length > 1 && name.text[0] == REGEX_DELIMITER
      && name.text[name.length - 1] == REGEX_DELIMITER  ) {
    bar_items = get_bar_items_for_regex(name, rsp, &count);
  }
  else {
    int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager,
                                                                  name.text      );
    if (item_index_for_name < 0) {
      respond(rsp, "[!] Remove: Item '%s' not found\n", name.text);
      return;
    }
    bar_items = realloc(bar_items, sizeof(struct bar_item*));
    bar_items[0] = g_bar_manager.bar_items[item_index_for_name];
    count = 1;
  }
  if (!bar_items || count == 0) return;

  for (int i = 0; i < count; i++) {
    bar_manager_remove_item(&g_bar_manager, bar_items[i]);
  }

  if (bar_items) free(bar_items);
}

static void handle_domain_move(FILE* rsp, struct token domain, char* message) {
  struct token name = get_token(&message);
  struct token direction = get_token(&message);
  struct token reference = get_token(&message);

  int item_index = bar_manager_get_item_index_for_name(&g_bar_manager, name.text);
  int reference_item_index = bar_manager_get_item_index_for_name(&g_bar_manager, reference.text);
  if (item_index < 0 || reference_item_index < 0) {
      respond(rsp, "[!] Move: Item '%s' or '%s' not found\n", name.text, reference.text);
      return;
  }

  bar_manager_move_item(&g_bar_manager,
                        g_bar_manager.bar_items[item_index],
                        g_bar_manager.bar_items[reference_item_index],
                        token_equals(direction, ARGUMENT_COMMON_VAL_BEFORE));

  bar_item_needs_update(g_bar_manager.bar_items[item_index]);
}

static void handle_domain_order(FILE* rsp, struct token domain, char* message) {
  // A zero-length VLA is undefined; one slot is enough when there is
  // nothing to order.
  uint32_t ordering_capacity = g_bar_manager.bar_item_count
                               ? g_bar_manager.bar_item_count
                               : 1;
  struct bar_item* ordering[ordering_capacity];
  memset(ordering, 0, sizeof(struct bar_item*)*ordering_capacity);

  uint32_t count = 0;
  struct token name = get_token(&message);
  while (name.text && name.length > 0) {
    int index = bar_manager_get_item_index_for_name(&g_bar_manager, name.text);
    if (index < 0) {
      respond(rsp, "[!] Order: Item '%s' not found\n", name.text);
      name = get_token(&message);
      continue;
    }
    // ordering is a VLA of bar_item_count entries: a repeated name must
    // not write past it (dedupe), and the cap guards the write regardless.
    bool duplicate = false;
    for (uint32_t i = 0; i < count; i++) {
      if (ordering[i] == g_bar_manager.bar_items[index]) duplicate = true;
    }
    if (duplicate) {
      respond(rsp, "[!] Order: Duplicate item '%s'\n", name.text);
      name = get_token(&message);
      continue;
    }
    if (count >= g_bar_manager.bar_item_count) {
      respond(rsp, "[!] Order: Too many items\n");
      name = get_token(&message);
      continue;
    }
    ordering[count] = g_bar_manager.bar_items[index];
    count++;

    name = get_token(&message);
  }

  bar_manager_sort(&g_bar_manager, ordering, count);
  bar_manager_refresh(&g_bar_manager, false);
}

// Mach messages arrive from local clients as an OOL buffer; the parser
// below trusts a C string and builds stack buffers from token lengths, so
// the payload must be a bounded, NUL-terminated string before parsing.
#define MACH_MESSAGE_MAX_LENGTH (1 << 20)

void handle_message_mach(struct mach_buffer* buffer) {
  mach_msg_size_t size = buffer->message.descriptor.size;
  char* address = buffer->message.descriptor.address;
  if (!address || size == 0 || size > MACH_MESSAGE_MAX_LENGTH) {
    return;
  }
  // Parse an owned copy, not the descriptor buffer: get_token and
  // get_batch_line read one byte past a NUL terminator, and the first NUL
  // ending early (e.g. "x\0y\0") lets parsing reach the last declared
  // byte, where the OOL mapping may end exactly at size. Size + 2 with
  // both appended bytes NUL keeps every one-past read in bounds without
  // assuming the declared buffer is fully initialized beyond its tokens.
  char* payload = malloc((size_t)size + 2);
  if (!payload) return;
  memcpy(payload, address, size);
  payload[size] = '\0';
  payload[size + 1] = '\0';
  char* message = payload;
  char* response = NULL;
  size_t length = 0;
  FILE* rsp = open_memstream(&response, &length);
  fprintf(rsp, "");

  g_bar_manager.animator.interp_function = '\0';
  g_bar_manager.animator.duration = 0;
  g_display_selector = DISPLAY_SELECTOR_ALL;
  bar_manager_freeze(&g_bar_manager);
  struct token command = get_token(&message);
  bool bar_needs_refresh = false;

  while (command.text && command.length > 0) {
    if (token_equals(command, DOMAIN_SET)) {
      struct token name = get_token(&message);
      uint32_t count = 0;
      struct bar_item** bar_items = NULL;

      if (name.length > 1 && name.text[0] == REGEX_DELIMITER
          && name.text[name.length - 1] == REGEX_DELIMITER  ) {
        bar_items = get_bar_items_for_regex(name, rsp, &count);
      }
      else {
        int item_index_for_name = bar_manager_get_item_index_for_name(&g_bar_manager, name.text);
        if (item_index_for_name < 0) {
          respond(rsp, "[!] Set: Item not found '%s'\n", name.text);
        } else {
          bar_items = realloc(bar_items, sizeof(struct bar_item*));
          bar_items[0] = g_bar_manager.bar_items[item_index_for_name];
          count = 1;
        }
      }
      if (!bar_items || count == 0) {
        char* rest = get_batch_line(&message);
        free(rest);
      } else {
        struct token token = get_token(&message);
        while (token.text && token.length > 0) {
          for (int i = 0; i < count; i++) {
            struct token tmp = {string_copy(token.text), token.length};
            char* rbr_msg = reformat_batch_key_value_pair(tmp);
            free(tmp.text);
            if (!rbr_msg) {
              respond(rsp, "[!] Set (%s): Expected <key>=<value> pair, but got: '%s'\n", bar_items[i]->name, token.text);
              break;
            }
            bar_item_parse_set_message(bar_items[i], rbr_msg, rsp);
            free(rbr_msg);
          }
          if (message && *message == '-') break;
          token = get_token(&message);
        }
        free(bar_items);
      }
    } else if (token_equals(command, DOMAIN_DEFAULT)) {
      struct token token = get_token(&message);
      while (token.text && token.length > 0) {
        char* rbr_msg = reformat_batch_key_value_pair(token);
          if (!rbr_msg) {
            respond(rsp, "[!] Set (default): Expected <key>=<value> pair, but got: '%s'\n", token.text);
            break;
          }
        handle_domain_default(rsp, command, rbr_msg);
        free(rbr_msg);
        if (message && *message == '-') break;
        token = get_token(&message);
      }
    } else if (token_equals(command, DOMAIN_ANIMATE)) {
      g_bar_manager.animator.interp_function = get_token(&message).text[0];
      g_bar_manager.animator.duration = token_to_uint32t(get_token(&message));
    } else if (token_equals(command, DOMAIN_DISPLAY)) {
      struct token token = get_token(&message);
      char* selector_text = token_to_string(token);
      bool error = false;
      uint32_t selector = display_selector_parse(token, &error);

      // A rejected selector narrows to no display rather than falling back to
      // all of them, so a typo cannot silently apply the properties everywhere.
      if (error || selector == DISPLAY_SELECTOR_NONE) {
        respond(rsp, "[!] Display: Invalid display selector '%s'\n",
                     selector_text ? selector_text : ""             );
        g_display_selector = DISPLAY_SELECTOR_NONE;
      } else {
        g_display_selector = selector;
      }

      if (selector_text) free(selector_text);
    } else if (token_equals(command, DOMAIN_BAR)) {
      struct token token = get_token(&message);
      while (token.text && token.length > 0) {
        char* rbr_msg = reformat_batch_key_value_pair(token);
        if (!rbr_msg) {
          respond(rsp, "[!] Bar: Expected <key>=<value> pair, but got: '%s'\n", token.text);
          break;
        }
        bar_needs_refresh |= handle_domain_bar(rsp, command, rbr_msg);
        free(rbr_msg);
        if (message && *message == '-') break;
        token = get_token(&message);
      }
    } else if (token_equals(command, DOMAIN_ADD)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_add(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_CLONE)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_clone(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_SUBSCRIBE)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_subscribe(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_PUSH)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_push(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_UPDATE)) {
      bar_manager_update(&g_bar_manager, true);
      bar_needs_refresh = true;
    } else if (token_equals(command, DOMAIN_TRIGGER)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_trigger(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_QUERY)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_query(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_REORDER)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_order(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_MOVE)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_move(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_REMOVE)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_remove(rsp, command, rbr_msg);
      bar_needs_refresh = true;
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_RENAME)) {
      char* rbr_msg = get_batch_line(&message);
      handle_domain_rename(rsp, command, rbr_msg);
      free(rbr_msg);
    } else if (token_equals(command, DOMAIN_EXIT)) {
      bar_manager_destroy(&g_bar_manager);
      free(payload);
      exit(0);
    } else if (token_equals(command, DOMAIN_HOTLOAD)) {
      struct token token = get_token(&message);
      hotload_set_state(evaluate_boolean_state(token, hotload_get_state()));
    } else if (token_equals(command, DOMAIN_ADD_FONT)) {
      struct token token = get_token(&message);
      font_register(token_to_string(token));
    } else if (token_equals(command, DOMAIN_RELOAD)) {
      char* rbr_msg = get_batch_line(&message);
      char* cur = rbr_msg;
      struct token token = get_token(&cur);

      bool reload = false;
      if (token.length > 0 && token.text) {
        if (!set_config_file_path(token.text)) {
          respond(rsp, "[?] Reload: Invalid config path '%s'\n", token.text);
        } else reload = true;
      } else reload = true;
      free(rbr_msg);

      if (reload) {
        struct event event = { NULL, HOTLOAD };
        event_post(&event);
      }
    } else {
      char* rbr_msg = get_batch_line(&message);
      respond(rsp, "[!] Unknown domain '%s'\n", command.text);
      free(rbr_msg);
    }
    command = get_token(&message);
  }

  if (bar_needs_refresh) {
    if (g_bar_manager.bar_needs_resize) bar_manager_resize(&g_bar_manager);

    g_bar_manager.bar_needs_update = true;
  }

  animator_lock(&g_bar_manager.animator);
  bar_manager_unfreeze(&g_bar_manager);
  bar_manager_refresh(&g_bar_manager, false);

  if (rsp) fclose(rsp);

  response[length] = '\0';
  mach_send_message(buffer->message.header.msgh_remote_port, response,
                                                             length + 1,
                                                             false      );
  if (response) free(response);
  free(payload);
}

MACH_HANDLER(mach_message_handler) {
  struct event event = { message, MACH_MESSAGE };
  event_post(&event);
}
