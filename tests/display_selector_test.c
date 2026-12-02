/* Selector seam: --display parses indices and keywords, and rejects the rest. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"

#include <stdio.h>
#include <string.h>

int g_connection;
CFTypeRef g_transaction;
int g_space_management_mode;
struct bar_manager g_bar_manager;
struct mach_server g_mach_server;
void *g_workspace_context;
char g_name[256];
char g_config_file[4096];
char g_lock_file[MAXLEN];
bool g_volume_events;
bool g_brightness_events;
int64_t g_disable_capture;
pid_t g_pid;
CGError (*SBSLSTransactionAddPostDecodeAction)(CFTypeRef, void (^)()) = NULL;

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

  struct display_selection selection = { DISPLAY_SELECTOR_ALL, DISPLAY_SELECTOR_NONE };
  char formatted[128];
  display_selection_format(&selection, formatted, sizeof(formatted));
  expect(strcmp(formatted, "on") == 0, "format on");

  struct display_selection scoped = { DISPLAY_SELECTOR_MAIN | (1u << 1),
                                      DISPLAY_SELECTOR_NOTCHED };
  display_selection_format(&scoped, formatted, sizeof(formatted));
  expect(strcmp(formatted, "main,2,!notched") == 0, "format scoped");

  if (failures) return 1;
  printf("selectors PASS\n");
  return 0;
}
