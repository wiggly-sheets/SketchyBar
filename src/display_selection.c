#include "display_selection.h"
#include "bar_manager.h"
#include "display.h"

// Same declaration bar_manager.c carried before the move.
extern int workspace_display_notch_height(uint32_t did);

uint32_t display_selector_parse(struct token token, bool* error) {
  *error = false;
  uint32_t selector = DISPLAY_SELECTOR_NONE;
  uint32_t count = 0;
  char** list = token_split(token, ',', &count);
  if (!list || count == 0) {
    if (list) free(list);
    *error = true;
    return DISPLAY_SELECTOR_NONE;
  }

  for (uint32_t i = 0; i < count; i++) {
    if (strcmp(list[i], ARGUMENT_DISPLAY_ALL) == 0
        || strcmp(list[i], ARGUMENT_COMMON_VAL_ON) == 0) {
      // "on" is serialize compat: HEAD printed "on" for pure-all selections
      // (query output; HEAD parse rejected it, HEAD re-apply went through
      // the topmost property token with the default ALL selector). Shared
      // parse now maps on -> ALL, so --display on and bar display=on also
      // mean all (previously rejected); no caller depended on rejecting it.
      selector |= DISPLAY_SELECTOR_ALL;
    } else if (strcmp(list[i], ARGUMENT_DISPLAY_MAIN) == 0) {
      selector |= DISPLAY_SELECTOR_MAIN;
    } else if (strcmp(list[i], ARGUMENT_DISPLAY_NOTCHED) == 0) {
      selector |= DISPLAY_SELECTOR_NOTCHED;
    } else {
      char* end = NULL;
      bool digits_only = list[i][0] != '\0';
      for (char* p = list[i]; *p; p++) {
        if (!isdigit((unsigned char)*p)) digits_only = false;
      }
      unsigned long index = strtoul(list[i], &end, 10);
      if (!digits_only || end == list[i] || *end != '\0'
          || index < 1 || index > DISPLAY_SELECTOR_MAX_INDEX) {
        *error = true;
      } else {
        selector |= 1u << (index - 1);
      }
    }
  }

  free(list);
  // Any bad entry rejects the whole selector: callers gate on error, and a
  // partial mask must never leak through as a valid narrow selector.
  return *error ? DISPLAY_SELECTOR_NONE : selector;
}

static bool display_selector_matches(uint32_t selector, struct bar* bar) {
  if (selector == DISPLAY_SELECTOR_NONE || !bar) return false;
  if (selector & DISPLAY_SELECTOR_ALL) return true;

  if ((selector & DISPLAY_SELECTOR_MAIN)
      && bar->did == display_main_display_id()) return true;

  if ((selector & DISPLAY_SELECTOR_NOTCHED)
      && workspace_display_notch_height(bar->did) > 0) return true;

  return bar->adid >= 1 && bar->adid <= DISPLAY_SELECTOR_MAX_INDEX
         && (selector & (1u << (bar->adid - 1)));
}

// Resolves a selector to a pure index mask (bits 0..28) against the live
// bars: index bits pass through, all/main/notched take the bits of the bars
// they name. Keywords naming no existing bar resolve to 0.
uint32_t display_selector_resolve(uint32_t selector, struct bar_manager* bar_manager) {
  uint32_t resolved = selector & DISPLAY_SELECTOR_INDEX_MASK;
  if (!bar_manager) return resolved;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    if (bar->adid < 1 || bar->adid > DISPLAY_SELECTOR_MAX_INDEX) continue;
    if (display_selector_matches(selector, bar))
      resolved |= 1u << (bar->adid - 1);
  }
  return resolved;
}

// Clears keyword bits (never "all", matching HEAD display_selector_without)
// that name a display the resolved index mask also names, so an opposite
// scoped write wins for that display however it was spelled. A keyword can
// name several bars (NOTCHED; MAIN is unique), and those bars hold no index
// bits of their own, so clearing the keyword for one scoped display would
// switch the siblings off too. Materialize the survivors' index bits into
// the opposite bucket first; with no survivors the keyword simply clears.
static void display_keywords_clear_overlapping(struct bar_manager* bar_manager, uint32_t* opposite_keywords, uint32_t* opposite_indices, uint32_t resolved) {
  if (!bar_manager || resolved == DISPLAY_SELECTOR_NONE) return;
  const uint32_t entries[] = { DISPLAY_SELECTOR_MAIN, DISPLAY_SELECTOR_NOTCHED };
  for (uint32_t i = 0; i < 2; i++) {
    uint32_t keyword = entries[i];
    if (!(*opposite_keywords & keyword)) continue;
    bool overlap = false;
    uint32_t survivors = DISPLAY_SELECTOR_NONE;
    for (int j = 0; j < bar_manager->bar_count; j++) {
      struct bar* bar = bar_manager->bars[j];
      if (bar->adid < 1 || bar->adid > DISPLAY_SELECTOR_MAX_INDEX) continue;
      if (!display_selector_matches(keyword, bar)) continue;
      uint32_t bit = 1u << (bar->adid - 1);
      if (resolved & bit) overlap = true;
      else survivors |= bit;
    }
    if (overlap) {
      *opposite_indices |= survivors;
      *opposite_keywords &= ~keyword;
    }
  }
}

bool display_selection_equal(struct display_selection* a, struct display_selection* b) {
  return a->enabled == b->enabled
         && a->disabled == b->disabled
         && a->enabled_keywords == b->enabled_keywords
         && a->disabled_keywords == b->disabled_keywords;
}

// Index bits apply to the named displays; keywords are stored as keywords
// and matched dynamically per bar (HEAD semantics), so later-created bars
// and main/notched remaps inherit the selection. An "all" selector replaces
// the whole selection, as in HEAD, so a bare property=off still clears
// every display. Scoped opposite writes clear overlapping entries so the
// last write for a display wins however it was spelled.
// Per-keyword phantom clear: a MAIN/NOTCHED bit in the write whose keyword
// alone resolves to no live bar cannot fire overlap clearing, so it must
// win last-write against the opposite bucket bit-by-bit.
static void display_phantom_keywords_clear(struct bar_manager* bar_manager, uint32_t* opposite_keywords, uint32_t keywords) {
  const uint32_t entries[] = { DISPLAY_SELECTOR_MAIN, DISPLAY_SELECTOR_NOTCHED };
  for (uint32_t i = 0; i < 2; i++) {
    uint32_t keyword = entries[i];
    if (!(keywords & keyword)) continue;
    if (display_selector_resolve(keyword, bar_manager) == DISPLAY_SELECTOR_NONE)
      *opposite_keywords &= ~keyword;
  }
}

void display_selection_apply(struct bar_manager* bar_manager, struct display_selection* selection, uint32_t selector, bool enable) {
  if (selector == DISPLAY_SELECTOR_NONE) return;
  uint32_t keywords = selector & DISPLAY_SELECTOR_KEYWORDS;
  uint32_t indices = selector & DISPLAY_SELECTOR_INDEX_MASK;
  uint32_t resolved = display_selector_resolve(selector, bar_manager);

  if (keywords & DISPLAY_SELECTOR_ALL) {
    selection->enabled = enable ? indices : DISPLAY_SELECTOR_NONE;
    selection->enabled_keywords = enable ? keywords : DISPLAY_SELECTOR_NONE;
    selection->disabled = DISPLAY_SELECTOR_NONE;
    selection->disabled_keywords = DISPLAY_SELECTOR_NONE;
    return;
  }

  if (enable) {
    selection->enabled |= indices;
    selection->enabled_keywords |= keywords;
    selection->disabled &= ~resolved;
    display_keywords_clear_overlapping(bar_manager,
                                       &selection->disabled_keywords,
                                       &selection->disabled,
                                       resolved                       );
    display_phantom_keywords_clear(bar_manager,
                                     &selection->disabled_keywords,
                                     keywords                       );
  } else {
    selection->disabled |= indices;
    selection->disabled_keywords |= keywords;
    selection->enabled &= ~resolved;
    display_keywords_clear_overlapping(bar_manager,
                                       &selection->enabled_keywords,
                                       &selection->enabled,
                                       resolved                      );
    display_phantom_keywords_clear(bar_manager,
                                     &selection->enabled_keywords,
                                     keywords                      );
  }
}

bool display_selection_matches(struct display_selection* selection, struct bar* bar) {
  if (!bar) return false;
  uint32_t bit = (bar->adid >= 1 && bar->adid <= DISPLAY_SELECTOR_MAX_INDEX)
                 ? 1u << (bar->adid - 1)
                 : 0;
  if ((selection->disabled & bit)
      || display_selector_matches(selection->disabled_keywords, bar)) {
    return false;
  }
  if (selection->enabled & bit) return true;
  return display_selector_matches(selection->enabled_keywords, bar);
}

// Whether every display the selector names is currently on. Live bars
// only: selector indices naming displays with no bar (phantom bits that
// resolve() passes through) are ignored, and at least one live bar must
// match. The selector is
// resolved against the live bars, then each named bar is tested per bar
// (index or keyword), so a keyword resolving to a display that is off does
// not report covered just because other displays are on. Toggling reads
// this so that a scoped toggle follows the scoped state, not the global one.
bool display_selection_covers(struct bar_manager* bar_manager, struct display_selection* selection, uint32_t selector) {
  if (!bar_manager) return false;
  uint32_t resolved = display_selector_resolve(selector, bar_manager);
  if (resolved == DISPLAY_SELECTOR_NONE) return false;
  bool any = false;
  for (int i = 0; i < bar_manager->bar_count; i++) {
    struct bar* bar = bar_manager->bars[i];
    if (bar->adid < 1 || bar->adid > DISPLAY_SELECTOR_MAX_INDEX) continue;
    if (!(resolved & (1u << (bar->adid - 1)))) continue;
    any = true;
    if (!display_selection_matches(selection, bar)) return false;
  }
  return any;
}

static size_t display_selector_append_keywords(uint32_t keywords, const char* prefix, char* buffer, size_t length, size_t cursor) {
  struct { uint32_t bit; const char* name; } entries[] = {
    { DISPLAY_SELECTOR_ALL,     "all"     },
    { DISPLAY_SELECTOR_MAIN,    "main"    },
    { DISPLAY_SELECTOR_NOTCHED, "notched" },
  };
  for (uint32_t i = 0; i < 3 && cursor < length; i++) {
    if (!(keywords & entries[i].bit)) continue;
    cursor += snprintf(buffer + cursor, length - cursor, "%s%s%s",
                       cursor ? "," : "", prefix, entries[i].name);
  }
  return cursor;
}

static size_t display_selector_append(uint32_t selector, const char* prefix, char* buffer, size_t length, size_t cursor) {
  if (selector == DISPLAY_SELECTOR_NONE) return cursor;

  for (uint32_t i = 1; i <= DISPLAY_SELECTOR_MAX_INDEX && cursor < length; i++) {
    if (!(selector & (1u << (i - 1)))) continue;
    cursor += snprintf(buffer + cursor, length - cursor, "%s%s%u",
                       cursor ? "," : "", prefix, i);
  }

  return cursor;
}

// Serialize format: "off" only when nothing is enabled; "on" for the pure
// all-enabled case (HEAD compat, storage enabled_keywords==ALL with no
// indices and nothing disabled). Otherwise enabled keywords print first,
// then enabled indices ("all,1" is unambiguous storage, not HEAD's
// mixed-space masks); disabled entries follow with a "!" prefix, keywords
// first as well. The enabled side round-trips through
// display_selector_parse + apply. "!" disabled entries are query-output
// only: parse returns a single selector mask and cannot express a disabled
// side. HEAD-identical limitation (HEAD printed !disabled entries its
// parse never accepted); not a regression.
void display_selection_format(struct display_selection* selection, char* buffer, size_t length) {
  if (length == 0) return;
  buffer[0] = '\0';

  if (selection->enabled == DISPLAY_SELECTOR_NONE
      && selection->enabled_keywords == DISPLAY_SELECTOR_NONE) {
    snprintf(buffer, length, "off");
    return;
  }

  if (selection->enabled_keywords == DISPLAY_SELECTOR_ALL
      && selection->enabled == DISPLAY_SELECTOR_NONE
      && selection->disabled == DISPLAY_SELECTOR_NONE
      && selection->disabled_keywords == DISPLAY_SELECTOR_NONE) {
    snprintf(buffer, length, "%s", ARGUMENT_COMMON_VAL_ON);
    return;
  }

  size_t cursor = display_selector_append_keywords(selection->enabled_keywords, "",
                                                   buffer, length, 0                 );
  cursor = display_selector_append(selection->enabled, "", buffer, length, cursor);
  cursor = display_selector_append_keywords(selection->disabled_keywords, "!",
                                            buffer, length, cursor               );
  display_selector_append(selection->disabled, "!", buffer, length, cursor);
}
