#include <limits.h>
#include "bar_manager.h"
#include "misc/helpers.h"
#include "bar_property.h"

extern struct bar_manager g_bar_manager;

// --bar display and label_rotation properties, extracted verbatim from
// handle_domain_bar in message.c (mechanical move only).

bool handle_bar_display_property(FILE* rsp, struct token display) {
  bool needs_refresh = false;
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
    // main,main are fine. Single tokens map directly:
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
  return needs_refresh;
}

bool handle_bar_label_rotation_property(FILE* rsp, struct token token) {
  bool needs_refresh = false;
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
  return needs_refresh;
}
