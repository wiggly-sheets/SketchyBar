/* Side rotation seam: a rotated item swaps its stack and cross extents. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"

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
  bar_manager_init(&g_bar_manager);
  g_bar_manager.position = POSITION_LEFT;

  struct bar_item item = { 0 };
  bar_item_init(&item, NULL);
  text_set_string(&item.label, string_copy("ABC"), true);

  int64_t length = bar_item_get_length(&item, true);
  int64_t height = bar_item_get_height(&item);

  int64_t upright_along = 0, upright_cross = 0;
  bar_item_side_extents(&item, false, &upright_along, &upright_cross);

  int64_t rotated_along = 0, rotated_cross = 0;
  bar_item_side_extents(&item, true, &rotated_along, &rotated_cross);

  expect(length > 0 && height > 0, "the item has a length and a height");
  expect(upright_along == height, "upright items stack by their height");
  expect(rotated_along == length, "rotated items stack by their length");
  expect(rotated_cross == height, "rotated items centre by their height");
  expect(rotated_along != upright_along || length == height,
         "rotation changes how much stack the item takes");

  // The bar draws into a bitmap context, which is y up, so a positive rotation
  // turns a label that reads left to right into one that reads bottom to top.
  CGAffineTransform turn = CGAffineTransformMakeRotation(90 * M_PI / 180.);
  CGPoint right = CGPointApplyAffineTransform(CGPointMake(1, 0), turn);
  expect(fabs(right.x) < 1e-9 && right.y > 0.9,
         "a positive rotation turns right into up");

  printf("length=%lld height=%lld direction=%s %s side-rotation\n",
         (long long)length, (long long)height,
         right.y > 0.9 ? "up" : "down",
         failures ? "FAIL" : "PASS");
  return failures ? 1 : 0;
}
