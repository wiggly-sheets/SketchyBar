#pragma once
#include <CoreText/CoreText.h>

struct text;

// Returns the byte just past the terminating 'm' when p starts a complete
// SGR escape (ESC [ [0-9;]* m), or NULL otherwise. Shared by the markup
// parser and the leading-space measurement so both agree on which escapes
// are consumed.
const unsigned char* text_markup_sgr_escape_end(const unsigned char* p);

// Builds the attributed string for a markup line: ESC[38;2;r;g;bm sets a run's
// colour, ESC[0m/39m (and empty ESC[m) returns to the context fill colour
// like the plain path. Well-formed escapes ending in 'm' never reach the
// rendered string (excess-param escapes are consumed to 'm' and ignored);
// unterminated sequences stay literal and invalid UTF-8 bytes are skipped.
// Run storage grows dynamically as escapes accumulate (no fixed run cap).
// Runs are baked at prepare time.
CFAttributedStringRef text_markup_create_attributed_string(struct text* text);
