#include "window.h"
#include "bar_manager.h"
#include "misc/helpers.h"
#include "surface.h"
#include "layer.h"
#include <pthread.h>

extern struct bar_manager g_bar_manager;
extern int64_t g_disable_capture;
extern CGError (* SBSLSTransactionAddPostDecodeAction)(CFTypeRef, void (^)());

int g_space = 0;

void window_init(struct window* window) {
  window->context = NULL;
  window->surface = NULL;
  window->parent = NULL;
  window->frame = CGRectNull;
  window->id = 0;
  window->origin = CGPointZero;
  window->needs_move = false;
  window->needs_resize = false;
  window->order_mode = W_ABOVE;
}

static CFTypeRef window_create_region(struct window* window, CGRect frame) {
  CFTypeRef frame_region;
  CGSNewRegionWithRect(&frame, &frame_region);
  return frame_region;
}

struct window* window_create() {
  struct window* window = malloc(sizeof(struct window));
  memset(window, 0, sizeof(struct window));
  window_init(window);
  return window;
}

void window_destroy(struct window* window) {
  window_close(window);
  free(window);
}

static void window_clear_background(struct window* window) {
  if (window->context) {
    CGContextClearRect(window->context, window->frame);
    CGContextFlush(window->context);
  }
}

// The pseudo-space shown on every space, created lazily by the first
// sticky window (window_open used to inline this).
static void window_ensure_all_spaces_space(void) {
  if (g_space) return;
  g_space = SLSSpaceCreate(g_connection, 1, 0);
  SLSSpaceSetAbsoluteLevel(g_connection, g_space, 0);

  CFArrayRef space_list = cfarray_of_cfnumbers(&g_space,
                                               sizeof(uint32_t),
                                               1,
                                               kCFNumberSInt32Type);
  SLSShowSpaces(g_connection, space_list);
  CFRelease(space_list);
}

// Sticky on: add the window to the pseudo-space, removing it from the
// managed spaces. Sticky off: move it to the managed space dsid, which
// also takes nirvana-parked windows along (window_send_to_space).
void window_set_all_spaces(struct window* window, bool sticky, uint64_t dsid) {
  if (!window || !window->id) return;
  if (sticky) {
    window_ensure_all_spaces_space();
    CFArrayRef window_list = cfarray_of_cfnumbers(&window->id,
                                                  sizeof(uint32_t),
                                                  1,
                                                  kCFNumberSInt32Type);
    SLSSpaceAddWindowsAndRemoveFromSpaces(g_connection,
                                          g_space,
                                          window_list,
                                          0x7          );
    CFRelease(window_list);
  } else if (dsid) {
    window_send_to_space(window, dsid);
  }
}

void window_open(struct window* window, CGRect frame) {
  uint64_t set_tags = kCGSExposeFadeTagBit | kCGSPreventsActivationTagBit;
  uint64_t clear_tags = 0;

  window->origin = frame.origin;
  window->frame.origin = CGPointZero;
  window->frame.size = frame.size;
  frame.origin = CGPointZero;

  // Stays 0 when WindowServer refuses the window.
  uint32_t id = 0;
  CFTypeRef frame_region = window_create_region(window, frame);
  CFTypeRef empty_region = CGRegionCreateEmptyRegion();
  SLSNewWindowWithOpaqueShapeAndContext(g_connection,
                                        kCGBackingStoreBuffered,
                                        frame_region,
                                        empty_region,
                                        13 | (1 << 18),
                                        &set_tags,
                                        window->origin.x,
                                        window->origin.y,
                                        64,
                                        &id,
                                        NULL                    );
  CFRelease(empty_region);
  CFRelease(frame_region);

  window->id = id;
  // WindowServer refused the window: keep the struct consistent and leave
  // id/context/surface at 0/NULL so callers see it as unavailable.
  if (!window->id) {
    window->needs_move = false;
    window->needs_resize = false;
    return;
  }

  SLSSetWindowResolution(g_connection, window->id, 2.0f);
  SLSSetWindowTags(g_connection, window->id, &set_tags, 64);
  SLSClearWindowTags(g_connection, window->id, &clear_tags, 64);
  SLSSetWindowOpacity(g_connection, window->id, 0);

  window->context = SLWindowContextCreate(g_connection, window->id, NULL);
  window_clear_background(window);

  if (window->context)
    CGContextSetInterpolationQuality(window->context, kCGInterpolationNone);
  window->surface = surface_create(window);
  window->needs_move = false;
  window->needs_resize = false;


  if (g_bar_manager.sticky) window_set_all_spaces(window, true, 0);
}

void window_clear(struct window* window) {
  window->context = NULL;
  window->surface = NULL;
  window->parent = NULL;
  window->id = 0;
  window->origin = CGPointZero;
  window->frame = CGRectNull;
  window->needs_move = false;
  window->needs_resize = false;
}

void window_flush(struct window* window) {
  if (!window->surface) return;
  surface_flush(window->surface);
}

void windows_freeze() {
  if (g_transaction) return;

  if (__builtin_available(macOS 26.0, *)) { }
  else SLSDisableUpdate(g_connection);

  g_transaction = SLSTransactionCreate(g_connection);
}

void windows_unfreeze() {
  if (g_transaction) {
    SLSTransactionCommit(g_transaction, 0x0);
    CFRelease(g_transaction);
    g_transaction = NULL;

    if (__builtin_available(macOS 26.0, *)) { }
    else SLSReenableUpdate(g_connection);
  }
}

void window_set_frame(struct window* window, CGRect frame) {
  if (window->needs_move
      || !CGPointEqualToPoint(window->origin, frame.origin)) {
    window->needs_move = true;
    window->origin = frame.origin;
  }

  if (window->needs_resize
      || !CGSizeEqualToSize(window->frame.size, frame.size)) {
    window->needs_resize = true;
    window->frame.size = frame.size;
  }
}

void window_move(struct window* window, CGPoint point) {
  window->origin = point;

  if (__builtin_available(macOS 12.0, *)) {
    // Monterey and later
    windows_freeze();
    SLSTransactionMoveWindowWithGroup(g_transaction, window->id, point);
  } else {
    // Big Sur and previous
    SLSMoveWindow(g_connection, window->id, &point);
    CFNumberRef number = CFNumberCreate(NULL,
                                        kCFNumberSInt32Type,
                                        &window->id         );

    const void* values[1] = { number };
    CFArrayRef array = CFArrayCreate(NULL, values , 1, &kCFTypeArrayCallBacks);
    SLSReassociateWindowsSpacesByGeometry(g_connection, array);
    CFRelease(array);
    CFRelease(number);
  }

}

static void window_defer_update(struct surface* surface) {
  void (^block)() = ^{
    if (surface->id) {
      layer_set_bounds(surface->layer, surface->frame);
      surface_flush(surface);
    }
    surface_release(surface);
  };

  if (pthread_main_np()) dispatch_async(dispatch_get_main_queue(), block);
  else dispatch_sync(dispatch_get_main_queue(), block);
}

bool window_apply_frame(struct window* window, bool forced) {
  // A refused window has no surface to draw into or resize.
  if (!window->id || !window->surface) {
    window->needs_move = false;
    window->needs_resize = false;
    return false;
  }
  if (window->needs_resize || forced) {
    windows_freeze();
    CFTypeRef frame_region = window_create_region(window, window->frame);
    // Callbacks can outlive the allocation containing the window.
    struct surface* surface = window->surface;
    surface_retain(surface);

    if (__builtin_available(macOS 26.0, *)) {
      SLSTransactionSetWindowShape(g_transaction, window->id,
                                                  window->origin.x,
                                                  window->origin.y,
                                                  frame_region);
      window_move(window, window->origin);
      if (SBSLSTransactionAddPostDecodeAction) {
        SBSLSTransactionAddPostDecodeAction(g_transaction, ^{
          window_defer_update(surface);
        });
      } else window_defer_update(surface);
    }
    else if (__builtin_available(macOS 13.0, *)) {
      // Ventura and later
      SLSSetWindowShape(g_connection, window->id,
                                      g_nirvana.x,
                                      g_nirvana.y,
                                      frame_region);
      window_clear_background(window);
      window_move(window, window->origin);
      window_defer_update(surface);
    } else {
      // Monterey and previous
      if (window->parent) {
        SLSOrderWindow(g_connection, window->id, 0, window->parent->id);
      }

      SLSSetWindowShape(g_connection, window->id, 0, 0, frame_region);
      window_clear_background(window);

      if (window->parent) {
        window_order(window, window->parent, window->order_mode);
      }
      window_move(window, window->origin);
      window_defer_update(surface);
    }

    surface_resize(window->surface, window);
    CFRelease(frame_region);

    window->needs_move = false;
    window->needs_resize = false;
    return true;
  } else if (window->needs_move) {
    window_move(window, window->origin);
    window->needs_move = false;
    return false;
  }
  return false;
}

void window_send_to_space(struct window* window, uint64_t dsid) {
  CFArrayRef window_list = cfarray_of_cfnumbers(&window->id,
                                                sizeof(uint32_t),
                                                1,
                                                kCFNumberSInt32Type);

  SLSMoveWindowsToManagedSpace(g_connection, window_list, dsid);
  if (CGPointEqualToPoint(window->origin, g_nirvana)) {
    SLSMoveWindow(g_connection, window->id, &g_nirvana);
  }
  CFRelease(window_list);
}

void window_close(struct window* window) {
  if (!window->id) return;

  SLSRemoveFromOrderingGroup(g_connection, window->id);
  SLSOrderWindow(g_connection, window->id, 0, 0);
  surface_destroy(window->surface);
  if (window->context) CGContextRelease(window->context);
  SLSReleaseWindow(g_connection, window->id);
  window_clear(window);
}

void window_set_level(struct window* window, uint32_t level) {
  windows_freeze();
  if (__builtin_available(macOS 14.0, *)) {
    // Sonoma and later
    SLSTransactionSetWindowLevel(g_transaction, window->id, level);
  } else {
    // Ventura and previous
    SLSSetWindowLevel(g_connection, window->id, level);
  }
}

void window_order(struct window* window, struct window* parent, int mode) {
  windows_freeze();
  window->parent = parent;
  if (mode != W_OUT) window->order_mode = mode;

  if (__builtin_available(macOS 14.0, *)) {
    // Sonoma and later
    SLSTransactionOrderWindow(g_transaction,
                              window->id,
                              mode,
                              parent ? parent->id : 0);
  } else {
    // Ventura and previous
    SLSOrderWindow(g_connection, window->id, mode, parent ? parent->id : 0);
  }
}

// A click brings the clicked window to the front of its level, even though
// our windows carry kCGSPreventsActivationTagBit (observed on macOS 27). A
// click on a bracket or on the empty bar then lifts that background above the
// item windows it should sit behind. Link the windows into one ordering chain,
// bottom to top, with each window the only ordering child of the one below
// it: the window server then keeps the whole stack together, whichever window
// it brings forward.
void windows_set_order_chain(struct window* root,
                             struct window** windows,
                             int count                ) {
  struct window* parent = root;
  for (int i = 0; i < count; i++) {
    struct window* window = windows[i];
    if (!window || !window->id) continue;

    SLSRemoveFromOrderingGroup(g_connection, window->id);
    SLSAddWindowToWindowOrderingGroup(g_connection,
                                      parent->id,
                                      window->id,
                                      W_ABOVE     );
    // Keep parent/order_mode in step with the chain link: the pre-13
    // resize path reorders a window relative to its parent.
    window->parent = parent;
    window->order_mode = W_ABOVE;
    parent = window;
  }
}



void windows_order_items(struct window* root, struct bar_item** items, int count, uint32_t adid, int level, bool skip_popup_members) {
  // Heap, not stack VLAs: count follows the user-created item count.
  struct window** chain = malloc(sizeof(struct window*) * (count + 1));
  struct window** ordered = malloc(sizeof(struct window*) * (count + 1));
  if (!chain || !ordered) {
    free(chain);
    free(ordered);
    return;
  }
  int group_count = 0, item_count = 0;

  for (int i = 0; i < count; i++) {
    struct bar_item* bar_item = items[i];
    if (!bar_item) continue;
    if (skip_popup_members && bar_item->position == SLOT_POPUP) continue;

    struct window* window = bar_item_peek_window(bar_item, adid);
    if (!window) continue;
    window_set_level(window, level);

    if (bar_item->type == BAR_COMPONENT_GROUP) {
      chain[group_count++] = window;
      continue;
    }

    ordered[item_count++] = window;
  }

  // No per-window pre-order here: windows_set_order_chain relinks every
  // window with an id into the chain (resetting parent/order_mode), so
  // earlier window_order calls were overwritten within the same pass.
  // Chain order is brackets first, then items, so brackets sit between
  // the root and the first item. Id-less windows skip the chain anyway.

  memcpy(chain + group_count, ordered, sizeof(struct window*) * item_count);
  windows_set_order_chain(root, chain, group_count + item_count);
  free(chain);
  free(ordered);
}

void window_assign_mouse_tracking_area(struct window* window, CGRect rect) {
  if (!window->id) return;
  SLSRemoveAllTrackingAreas(g_connection, window->id);
  SLSAddTrackingRect(g_connection, window->id, rect);
}

void window_set_blur_radius(struct window* window, uint32_t blur_radius) {
  SLSSetWindowBackgroundBlurRadius(g_connection, window->id, blur_radius);
  if (window->context) window_clear_background(window);
}

void window_disable_shadow(struct window* window) {
  CFIndex shadow_density = 0;
  CFNumberRef shadow_density_cf = CFNumberCreate(kCFAllocatorDefault,
                                                 kCFNumberCFIndexType,
                                                 &shadow_density      );

  const void *keys[1] = { CFSTR("com.apple.WindowShadowDensity") };
  const void *values[1] = { shadow_density_cf };
  CFDictionaryRef shadow_props_cf = CFDictionaryCreate(NULL,
                                             keys,
                                             values,
                                             1,
                                             &kCFTypeDictionaryKeyCallBacks,
                                             &kCFTypeDictionaryValueCallBacks);

  SLSWindowSetShadowProperties(window->id, shadow_props_cf);
  CFRelease(shadow_density_cf);
  CFRelease(shadow_props_cf);
}

CGImageRef window_capture(struct window* window, bool* disabled) {
  if (g_disable_capture) {
    int64_t time = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
    if (g_disable_capture < 0) {
      *disabled = true;
      return NULL;
    } else if (time - g_disable_capture > (1ULL << 30)) {
      g_disable_capture = 0;
    } else {
      *disabled = true;
      return NULL;
    }
  }

  *disabled = false;
  CGImageRef image_ref = NULL;

  uint64_t wid = window->id;
  SLSCaptureWindowsContentsToRectWithOptions(g_connection,
                                             &wid,
                                             true,
                                             CGRectNull,
                                             1 << 8,
                                             &image_ref  );

  CGRect bounds;
  SLSGetScreenRectForWindow(g_connection, wid, &bounds);
  bounds.size.width = (uint32_t) (bounds.size.width + 0.5);
  window->frame.size = bounds.size;

  return image_ref;
}
