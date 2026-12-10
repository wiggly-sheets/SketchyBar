#pragma once
#include "misc/helpers.h"

// A display selector names the displays a bar property applies to. The low
// bits are arrangement indices, the high bits are keywords that only resolve
// against a live display, because the notch and the main display move
// between indices.
#define DISPLAY_SELECTOR_NONE      0u
#define DISPLAY_SELECTOR_MAX_INDEX 29
#define DISPLAY_SELECTOR_NOTCHED (1u << 29)
#define DISPLAY_SELECTOR_MAIN    (1u << 30)
#define DISPLAY_SELECTOR_ALL     (1u << 31)
#define DISPLAY_SELECTOR_INDEX_MASK ((1u << DISPLAY_SELECTOR_MAX_INDEX) - 1u)
#define DISPLAY_SELECTOR_KEYWORDS (DISPLAY_SELECTOR_ALL | DISPLAY_SELECTOR_MAIN | DISPLAY_SELECTOR_NOTCHED)

struct bar_manager;
struct bar;

// enabled/disabled hold explicit index bits only (bits 0..28). The keyword
// fields hold the ALL/MAIN/NOTCHED bits from applied selectors and match
// dynamically per bar, so displays created later or remapped keywords still
// inherit the selection; covers() resolves against live bars either way.
struct display_selection {
  uint32_t enabled;
  uint32_t disabled;
  uint32_t enabled_keywords;
  uint32_t disabled_keywords;
};

uint32_t display_selector_parse(struct token token, bool* error);
bool display_selector_matches(uint32_t selector, struct bar* bar);
uint32_t display_selector_resolve(uint32_t selector, struct bar_manager* bar_manager);

void display_selection_apply(struct bar_manager* bar_manager, struct display_selection* selection, uint32_t selector, bool enable);
bool display_selection_matches(struct display_selection* selection, struct bar* bar);
bool display_selection_equal(struct display_selection* a, struct display_selection* b);
bool display_selection_covers(struct bar_manager* bar_manager, struct display_selection* selection, uint32_t selector);
void display_selection_format(struct display_selection* selection, char* buffer, size_t length);
