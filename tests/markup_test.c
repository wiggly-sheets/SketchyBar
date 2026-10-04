/* Markup seam: escapes colour the runs and never reach the drawn string. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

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

int main(void) {
  struct text plain = { 0 };
  text_init(&plain);
  plain.markup = false;
  text_set_string(&plain, string_copy("AB"), true);
  double plain_width = CTLineGetTypographicBounds(plain.line.line, NULL, NULL, NULL);

  struct text markup = { 0 };
  text_init(&markup);
  markup.markup = true;
  text_set_string(&markup, string_copy("\x1b[38;2;255;0;0mAB\x1b[0m"), true);
  double markup_width = CTLineGetTypographicBounds(markup.line.line, NULL, NULL, NULL);

  expect(plain_width > 0, "plain line has a width");
  expect(fabs(markup_width - plain_width) < 1.0, "escapes do not add width");
  expect(CFArrayGetCount(CTLineGetGlyphRuns(markup.line.line)) == 1,
         "coloured text stays one run");

  printf("plain=%.2f markup=%.2f %s\n", plain_width, markup_width,
         failures ? "FAIL" : "PASS markup");
  return failures ? 1 : 0;
}
