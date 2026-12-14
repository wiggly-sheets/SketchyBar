/* Selector seam: --display parses indices and keywords, and rejects the rest. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"

#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#include "test_stubs.h"
#include "workspace.h"

static int failures;

static void expect(bool condition, const char* what) {
  if (condition) return;
  fprintf(stderr, "FAIL %s\n", what);
  failures++;
}

static uint32_t parse(const char* text, bool* error) {
  char buffer[MAXLEN];
  snprintf(buffer, sizeof(buffer), "%s", text);
  struct token token = { buffer, (unsigned int)strlen(buffer) };
  return display_selector_parse(token, error);
}

int main(void) {
  bool error = false;

  expect(parse("all", &error) == DISPLAY_SELECTOR_ALL && !error, "all");
  expect(parse("main,notched", &error)
         == (DISPLAY_SELECTOR_MAIN | DISPLAY_SELECTOR_NOTCHED) && !error,
         "keywords");
  expect(parse("1,3", &error) == ((1u << 0) | (1u << 2)) && !error, "indices");

  error = false;
  expect(parse("0", &error) == DISPLAY_SELECTOR_NONE && error, "index 0");
  error = false;
  expect(parse("30", &error) == DISPLAY_SELECTOR_NONE && error, "index 30");
  error = false;
  expect(parse("1x", &error) == DISPLAY_SELECTOR_NONE && error, "suffix");
  error = false;
  expect(parse("menu", &error) == DISPLAY_SELECTOR_NONE && error, "keyword");
  error = false;
  parse("1,bogus", &error);
  expect(error, "one bad entry rejects the list");

  /* Selections store explicit index bits plus keyword masks matched
     dynamically per bar: format prints keywords first, then indices,
     disabled entries carry "!", and "off" only when nothing is enabled. */
  char formatted[128];

  struct display_selection off = { DISPLAY_SELECTOR_NONE, DISPLAY_SELECTOR_NONE };
  display_selection_format(&off, formatted, sizeof(formatted));
  expect(strcmp(formatted, "off") == 0, "format off");

  struct display_selection off_scoped = { DISPLAY_SELECTOR_NONE, 1u << 1 };
  display_selection_format(&off_scoped, formatted, sizeof(formatted));
  expect(strcmp(formatted, "off") == 0, "format off when enabled empty");

  struct display_selection all = { DISPLAY_SELECTOR_NONE,
                                   DISPLAY_SELECTOR_NONE,
                                   DISPLAY_SELECTOR_ALL,
                                   DISPLAY_SELECTOR_NONE };
  display_selection_format(&all, formatted, sizeof(formatted));
  expect(strcmp(formatted, "on") == 0, "format pure all as on (0ca2f7e compat)");
  error = false;
  expect(parse("all", &error) == DISPLAY_SELECTOR_ALL && !error,
         "parse all keyword unchanged");
  error = false;
  expect(parse("on", &error) == DISPLAY_SELECTOR_ALL && !error,
         "parse on maps to ALL (serialize compat)");

  struct display_selection scoped = { (1u << 0) | (1u << 1), 1u << 2 };
  display_selection_format(&scoped, formatted, sizeof(formatted));
  expect(strcmp(formatted, "1,2,!3") == 0, "format scoped indices");

  error = false;
  struct display_selection round_trip = { parse("1,3", &error),
                                          DISPLAY_SELECTOR_NONE };
  display_selection_format(&round_trip, formatted, sizeof(formatted));
  expect(strcmp(formatted, "1,3") == 0 && !error, "format parse round trip");

  /* Apply/covers agreement against fake bars. resolve() iterates the live
     bars in the manager, and matches() reads only adid/did, so no WindowServer
     or NSScreen enumeration is needed for index and ALL selectors. MAIN
     resolves through did == CGMainDisplayID(). NOTCHED reads
     workspace_display_notch_height(), which reads NSScreen safeAreaInsets
     for a real builtin did (src/workspace.m): a fake did is never notched,
     but main_bar below carries the real main did, so it is notched on
     machines whose main display is notched. Phantom-dependent expects are
     conditional on no_notched_bar. MAIN hits the same
     keyword-through-matches() resolution path as NOTCHED. */
  uint32_t main_did = CGMainDisplayID();
  struct bar other_bar = { 0 };
  other_bar.adid = 1;
  other_bar.did = main_did + 1000003u;
  struct bar main_bar = { 0 };
  main_bar.adid = 2;
  main_bar.did = main_did;
  struct bar* fake_bars[2] = { &other_bar, &main_bar };
  struct bar_manager mgr = { 0 };
  mgr.bars = fake_bars;
  mgr.bar_count = 2;

  /* main_bar carries the real main did, so it is notched exactly when the
     machine's main display is notched; other_bar's fake did never is.
     Phantom-dependent expects below are conditional on this. */
  bool no_notched_bar = workspace_display_notch_height(main_bar.did) == 0
                        && workspace_display_notch_height(other_bar.did) == 0;

  expect(display_selector_resolve(DISPLAY_SELECTOR_MAIN, &mgr) == (1u << 1),
         "resolve main to its bar index");
  expect(display_selector_resolve(DISPLAY_SELECTOR_ALL, &mgr)
         == ((1u << 0) | (1u << 1)), "resolve all to live bar indices");

  struct display_selection sel = { DISPLAY_SELECTOR_NONE, DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &sel, DISPLAY_SELECTOR_ALL, true);
  expect(sel.enabled == DISPLAY_SELECTOR_NONE
         && sel.enabled_keywords == DISPLAY_SELECTOR_ALL
         && sel.disabled == DISPLAY_SELECTOR_NONE
         && sel.disabled_keywords == DISPLAY_SELECTOR_NONE,
         "apply all stores ALL keyword, no index bits");

  /* (a) Off for display index 2 only. */
  display_selection_apply(&mgr, &sel, 1u << 1, false);
  expect(sel.enabled == DISPLAY_SELECTOR_NONE && sel.disabled == (1u << 1),
         "apply off display 2 adds disabled index, ALL keyword stays");
  expect(!display_selection_covers(&mgr, &sel, 1u << 1),
         "covers display 2 after applying off");
  expect(display_selection_covers(&mgr, &sel, 1u << 0),
         "covers display 1 after applying off to display 2");

  /* (b) Regression: a keyword resolving to display 2 must not report covered
     just because other displays are on. */
  expect(!display_selection_covers(&mgr, &sel, DISPLAY_SELECTOR_MAIN),
         "covers main keyword resolving to display 2 after off");

  /* (c) All on covers every single index. */
  struct display_selection all_sel = { DISPLAY_SELECTOR_NONE,
                                       DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &all_sel, DISPLAY_SELECTOR_ALL, true);
  expect(display_selection_covers(&mgr, &all_sel, 1u << 0), "all covers index 1");
  expect(display_selection_covers(&mgr, &all_sel, 1u << 1), "all covers index 2");
  expect(display_selection_covers(&mgr, &all_sel, DISPLAY_SELECTOR_MAIN),
         "all covers main");
  expect(display_selection_covers(&mgr, &all_sel, DISPLAY_SELECTOR_ALL),
         "all covers all");

  /* (d) Main only. */
  struct display_selection main_sel = { DISPLAY_SELECTOR_NONE,
                                        DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &main_sel, DISPLAY_SELECTOR_MAIN, true);
  expect(main_sel.enabled == DISPLAY_SELECTOR_NONE
         && main_sel.enabled_keywords == DISPLAY_SELECTOR_MAIN
         && main_sel.disabled == DISPLAY_SELECTOR_NONE,
         "apply main stores MAIN keyword only");
  expect(display_selection_covers(&mgr, &main_sel, 1u << 1),
         "main covers main display index");
  expect(!display_selection_covers(&mgr, &main_sel, 1u << 0),
         "main does not cover other display");
  expect(display_selection_covers(&mgr, &main_sel, DISPLAY_SELECTOR_MAIN),
         "main covers main keyword");

  /* Keyword storage checks for the cases above: keywords are stored as
     keywords (no resolved index bits), indices stay explicit. */
  expect(sel.enabled == DISPLAY_SELECTOR_NONE
         && sel.enabled_keywords == DISPLAY_SELECTOR_ALL
         && sel.disabled == (1u << 1)
         && sel.disabled_keywords == DISPLAY_SELECTOR_NONE,
         "all then off display 2 stores ALL keyword plus disabled index");
  expect(main_sel.enabled == DISPLAY_SELECTOR_NONE
         && main_sel.enabled_keywords == DISPLAY_SELECTOR_MAIN,
         "apply main stores keyword only, no stale index bit");


  /* (e) Hot-plug: an "all" selection made with one bar matches a bar that
     appears later, via the stored ALL keyword. */
  struct bar_manager hot_mgr = { 0 };
  hot_mgr.bars = fake_bars;
  hot_mgr.bar_count = 1;
  struct display_selection hot_sel = { DISPLAY_SELECTOR_NONE,
                                       DISPLAY_SELECTOR_NONE };
  display_selection_apply(&hot_mgr, &hot_sel, DISPLAY_SELECTOR_ALL, true);
  expect(display_selection_matches(&hot_sel, &other_bar),
         "all matches the bar that existed at apply time");
  hot_mgr.bar_count = 2;
  expect(display_selection_matches(&hot_sel, &main_bar),
         "hot-plugged bar inherits all selection");
  expect(display_selection_covers(&hot_mgr, &hot_sel, DISPLAY_SELECTOR_ALL),
         "all covers after hot-plug");

  /* (f) Main swap: the stored MAIN keyword follows the main display to its
     new bar; the former main display no longer matches. */
  struct display_selection swap_sel = { DISPLAY_SELECTOR_NONE,
                                        DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &swap_sel, DISPLAY_SELECTOR_MAIN, true);
  expect(display_selection_matches(&swap_sel, &main_bar)
         && !display_selection_matches(&swap_sel, &other_bar),
         "main matches main bar before swap");
  main_bar.did = other_bar.did;
  other_bar.did = main_did;
  expect(display_selection_matches(&swap_sel, &other_bar)
         && !display_selection_matches(&swap_sel, &main_bar),
         "main keyword follows main swap");
  main_bar.did = main_did;
  other_bar.did = main_did + 1000003u;

  /* (g) Notched stored before any notched bar exists: keyword persists and,
     while no fixture bar is notched, covers/matches nothing. On a machine
     whose real main display is notched, main_bar is that notched bar, so
     the covers/matches expects are conditional on no_notched_bar; the
     storage expect is unconditional. */
  struct display_selection notched_sel = { DISPLAY_SELECTOR_NONE,
                                           DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &notched_sel, DISPLAY_SELECTOR_NOTCHED, true);
  expect(notched_sel.enabled_keywords == DISPLAY_SELECTOR_NOTCHED
         && notched_sel.enabled == DISPLAY_SELECTOR_NONE,
         "notched keyword stored, no index bits");
  expect(display_selection_covers(&mgr, &notched_sel, DISPLAY_SELECTOR_NOTCHED)
         == !no_notched_bar,
         "covers notched is true exactly when a notched bar exists");
  expect(display_selection_matches(&notched_sel, &main_bar) == !no_notched_bar
         && !display_selection_matches(&notched_sel, &other_bar),
         "stored notched matches main bar exactly when notched, other bar never");

  /* (h) Original covers repro: off display 2, then toggle by the keyword
     that resolves to display 2 must turn that display on, not toggle
     everything off. */
  struct display_selection repro = { DISPLAY_SELECTOR_NONE,
                                     DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &repro, 1u << 1, false);
  expect(!display_selection_covers(&mgr, &repro, DISPLAY_SELECTOR_MAIN),
         "repro: main not covered after scoped off");
  display_selection_apply(&mgr, &repro, DISPLAY_SELECTOR_MAIN, true);
  expect(display_selection_matches(&repro, &main_bar)
         && !display_selection_matches(&repro, &other_bar),
         "repro: toggle by main turns only main display on");

  /* (i) Keyword+index serialize round-trip: keywords first, then indices;
     parse + apply reproduces the enabled storage exactly. */
  struct display_selection mixed = { 1u << 0,
                                     DISPLAY_SELECTOR_NONE,
                                     DISPLAY_SELECTOR_ALL,
                                     DISPLAY_SELECTOR_NONE };
  display_selection_format(&mixed, formatted, sizeof(formatted));
  expect(strcmp(formatted, "all,1") == 0, "format all plus index 1");
  error = false;
  uint32_t mixed_parsed = parse(formatted, &error);
  struct display_selection mixed_back = { DISPLAY_SELECTOR_NONE,
                                          DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &mixed_back, mixed_parsed, true);
  display_selection_format(&mixed_back, formatted, sizeof(formatted));
  expect(!error && strcmp(formatted, "all,1") == 0
         && mixed_back.enabled == mixed.enabled
         && mixed_back.enabled_keywords == mixed.enabled_keywords,
         "all,1 round-trips enabled storage");

  struct display_selection notched_mixed = { 1u << 1,
                                             DISPLAY_SELECTOR_NONE,
                                             DISPLAY_SELECTOR_NOTCHED,
                                             DISPLAY_SELECTOR_NONE };
  display_selection_format(&notched_mixed, formatted, sizeof(formatted));
  expect(strcmp(formatted, "notched,2") == 0, "format notched plus index 2");
  error = false;
  uint32_t notched_parsed = parse(formatted, &error);
  struct display_selection notched_back = { DISPLAY_SELECTOR_NONE,
                                            DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &notched_back, notched_parsed, true);
  display_selection_format(&notched_back, formatted, sizeof(formatted));
  expect(!error && strcmp(formatted, "notched,2") == 0
         && notched_back.enabled == notched_mixed.enabled
         && notched_back.enabled_keywords == notched_mixed.enabled_keywords,
         "notched,2 round-trips enabled storage");

  struct display_selection carve = { DISPLAY_SELECTOR_NONE,
                                     1u << 2,
                                     DISPLAY_SELECTOR_ALL,
                                     DISPLAY_SELECTOR_NONE };
  display_selection_format(&carve, formatted, sizeof(formatted));
  expect(strcmp(formatted, "all,!3") == 0, "format all with disabled index");

  /* Pure-all round-trip through "on": parse maps on -> ALL, apply stores
     ALL keyword only, format prints on again. */
  error = false;
  uint32_t on_parsed = parse("on", &error);
  struct display_selection on_back = { DISPLAY_SELECTOR_NONE,
                                       DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &on_back, on_parsed, true);
  display_selection_format(&on_back, formatted, sizeof(formatted));
  expect(!error && strcmp(formatted, "on") == 0
         && on_back.enabled == DISPLAY_SELECTOR_NONE
         && on_back.enabled_keywords == DISPLAY_SELECTOR_ALL
         && on_back.disabled == DISPLAY_SELECTOR_NONE
         && on_back.disabled_keywords == DISPLAY_SELECTOR_NONE,
         "on round-trips pure-all storage");

  /* (j) Mixed opposite-clear: enabling NOTCHED|index2 must clear the
     opposite stored NOTCHED disabled-keyword. Which path clears it is
     branch-dependent. With no_notched_bar, NOTCHED resolves to no live
     bar, so display_phantom_keywords_clear fires; overlap clearing
     cannot (no resolved bar matches NOTCHED). On a notched machine
     main_bar itself matches NOTCHED, so overlap clearing fires and
     phantom-clear is a no-op. Either way the expectation holds. */
  struct display_selection phantom = { DISPLAY_SELECTOR_NONE,
                                       DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &phantom, DISPLAY_SELECTOR_NOTCHED, false);
  expect(phantom.disabled_keywords == DISPLAY_SELECTOR_NOTCHED
         && phantom.enabled_keywords == DISPLAY_SELECTOR_NONE,
         "setup stores notched keyword disabled");
  display_selection_apply(&mgr, &phantom,
                          DISPLAY_SELECTOR_NOTCHED | (1u << 1), true);
  expect(phantom.disabled_keywords == DISPLAY_SELECTOR_NONE,
         "notched enable clears opposite disabled notched keyword");
  expect(phantom.enabled == (1u << 1)
         && phantom.enabled_keywords == DISPLAY_SELECTOR_NOTCHED,
         "mixed notched enable stores index plus keyword");
  expect(display_selection_matches(&phantom, &main_bar),
         "mixed selection matches main bar via index bit");

  /* (j) MAIN-is-live guard: the write's keywords are {MAIN}, which
     resolves live, so phantom-clear must not fire for MAIN and vacuum
     the other stored keyword. With no_notched_bar, disabled NOTCHED
     survives the enabling MAIN|index2 write (nothing matches NOTCHED,
     so overlap clearing cannot touch it). On a notched machine
     main_bar matches NOTCHED and sits in the resolved mask, so overlap
     clearing clears it instead. The expect is branch-conditional. */
  struct display_selection live = { DISPLAY_SELECTOR_NONE,
                                    DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &live, DISPLAY_SELECTOR_NOTCHED, false);
  display_selection_apply(&mgr, &live,
                          DISPLAY_SELECTOR_MAIN | (1u << 1), true);
  expect(live.disabled_keywords
         == (no_notched_bar ? DISPLAY_SELECTOR_NOTCHED : DISPLAY_SELECTOR_NONE),
         "disabled notched keyword survives live write only when no bar is notched");
  expect(live.enabled_keywords == DISPLAY_SELECTOR_MAIN
         && live.enabled == (1u << 1),
         "live mixed enable stores MAIN keyword plus index");

  /* (k) Per-keyword clearing, same outcome on both branches: the
     target bucket stores keywords unconditionally, and
     display_phantom_keywords_clear clears phantom bits only from the
     OPPOSITE bucket, while overlap clearing clears a live NOTCHED bit
     when the resolved mask names its bar. With no_notched_bar, NOTCHED
     is phantom (resolve==NONE, same style as (j)) and phantom-clear
     removes it from the opposite bucket. On a notched machine overlap
     clearing removes it. MAIN resolves live either way. */
  struct display_selection per_keyword = { DISPLAY_SELECTOR_NONE,
                                           DISPLAY_SELECTOR_NONE };
  display_selection_apply(&mgr, &per_keyword, DISPLAY_SELECTOR_NOTCHED, false);
  expect(per_keyword.disabled_keywords == DISPLAY_SELECTOR_NOTCHED,
         "per-keyword: target bucket stores notched unconditionally");
  expect(per_keyword.enabled_keywords == DISPLAY_SELECTOR_NONE,
         "per-keyword: enabled bucket untouched by disable");

  display_selection_apply(&mgr, &per_keyword,
                          DISPLAY_SELECTOR_MAIN | DISPLAY_SELECTOR_NOTCHED,
                          true);
  expect(per_keyword.enabled_keywords
         == (DISPLAY_SELECTOR_MAIN | DISPLAY_SELECTOR_NOTCHED),
         "per-keyword: enabled bucket stores MAIN plus NOTCHED");
  expect(per_keyword.disabled_keywords == DISPLAY_SELECTOR_NONE,
         "per-keyword: NOTCHED cleared from opposite disabled bucket");
  expect(display_selection_covers(&mgr, &per_keyword, DISPLAY_SELECTOR_MAIN),
         "per-keyword: covers main display after mixed enable");

  if (failures) return 1;
  printf("selectors PASS\n");
  return 0;
}
