#include "menubar_agent.h"
#include "misc/helpers.h"
// Short per-query AX messaging timeout: a single unresponsive app must
// not block the main thread for long.
#define AX_MESSAGING_TIMEOUT 0.25f
#include "workspace.h"
#include <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>

#define MENUBAR_AGENT_BUNDLE_ID @"com.apple.MenuBarAgent"
#define MENUBAR_AGENT_MAX_DEPTH 8
// Aggregate budget for one scan of the agent's items. Per-call timeouts
// bound a single query, this bounds items x descent depth so a hung app
// can not block the main thread for the whole read.
#define MENUBAR_AGENT_SCAN_BUDGET_NS (1000ULL * 1000ULL * 1000ULL)

static struct menubar_agent_item* g_cached_items = NULL;
static uint32_t g_cached_count = 0;
static uint64_t g_cached_time = 0;
// A read happened inside the cache window, even if it yielded no items.
// Without it a failed read leaves g_cached_items NULL and every alias
// update would scan again.
static bool g_cached_valid = false;
// Whether the cache holds a COMPLETE scan, tracked separately from cache
// presence: a truncated first scan is cached provisionally, but must not
// masquerade as complete and freeze the item set at the truncation point.
static bool g_cached_complete = false;

static pid_t menubar_agent_pid(void) {
  @autoreleasepool {
    NSArray* apps = [NSRunningApplication
               runningApplicationsWithBundleIdentifier:MENUBAR_AGENT_BUNDLE_ID];
    if ([apps count] == 0) return 0;
    return [(NSRunningApplication*)apps[0] processIdentifier];
  }
}

bool menubar_agent_available(void) {
  return menubar_agent_pid() > 0;
}

bool menubar_agent_trusted(bool prompt) {
  if (!prompt) return AXIsProcessTrusted();
  const void* keys[] = { kAXTrustedCheckOptionPrompt };
  const void* values[] = { kCFBooleanTrue };
  CFDictionaryRef options = CFDictionaryCreate(NULL,
                                               keys,
                                               values,
                                               1,
                                               &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
  bool trusted = AXIsProcessTrustedWithOptions(options);
  CFRelease(options);
  return trusted;
}

static bool menubar_agent_deadline_passed(uint64_t deadline) {
  return clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX) >= deadline;
}

// Get an attribute of an accessibility element. The caller owns the result.
static CFTypeRef ax_copy_attribute(AXUIElementRef element, CFStringRef attribute) {
  if (!element) return NULL;
  AXUIElementSetMessagingTimeout(element, AX_MESSAGING_TIMEOUT);
  CFTypeRef value = NULL;
  if (AXUIElementCopyAttributeValue(element, attribute, &value)
      != kAXErrorSuccess) {
    return NULL;
  }
  return value;
}

// Get the frame of an accessibility element. Sets a short messaging timeout
// so a hung app can not block the caller indefinitely.
static bool ax_copy_frame(AXUIElementRef element, CGRect* out_frame) {
  if (!element) return false;

  AXValueRef position_value = (AXValueRef)ax_copy_attribute(element,
                                                            kAXPositionAttribute);
  if (!position_value) return false;

  AXValueRef size_value = (AXValueRef)ax_copy_attribute(element,
                                                        kAXSizeAttribute);
  if (!size_value) {
    CFRelease(position_value);
    return false;
  }

  CGPoint position;
  CGSize size;
  bool success = false;
  if (AXValueGetValue(position_value, kAXValueCGPointType, &position) &&
      AXValueGetValue(size_value, kAXValueCGSizeType, &size)) {
    out_frame->origin = position;
    out_frame->size = size;
    success = true;
  }

  CFRelease(position_value);
  CFRelease(size_value);
  return success;
}

// Get children of an accessibility element. The caller owns the result.
static CFArrayRef ax_copy_children(AXUIElementRef element) {
  CFTypeRef children = ax_copy_attribute(element, kAXChildrenAttribute);
  if (children && CFGetTypeID(children) != CFArrayGetTypeID()) {
    CFRelease(children);
    return NULL;
  }
  return (CFArrayRef)children;
}

static char* ax_copy_identifier(AXUIElementRef element) {
  CFTypeRef identifier = ax_copy_attribute(element, kAXIdentifierAttribute);
  if (!identifier) return NULL;
  char* result = NULL;
  if (CFGetTypeID(identifier) == CFStringGetTypeID()) {
    result = cfstring_copy(identifier);
    // AppKit assigns generated identifiers that are not stable
    if (result && (result[0] == '\0' || strncmp(result, "_NS:", 4) == 0)) {
      free(result);
      result = NULL;
    }
  }
  CFRelease(identifier);
  return result;
}

// Walks down from one child of the MenuBarAgent window. The wrappers around
// an item belong to MenuBarAgent, the first element that does not belongs to
// the app owning the item. Items of MenuBarAgent itself (the system items)
// only consist of MenuBarAgent elements, the innermost of which carries an
// identifier like com.apple.menuextra.wifi.
static pid_t menubar_agent_resolve_owner(AXUIElementRef child,
                                         pid_t agent_pid,
                                         uint64_t deadline,
                                         char** identifier,
                                         AXUIElementRef* item_element,
                                         bool* truncated) {
  AXUIElementRef element = (AXUIElementRef)CFRetain(child);
  pid_t owner = agent_pid;
  if (identifier) *identifier = NULL;
  if (truncated) *truncated = false;

  for (int depth = 0; depth < MENUBAR_AGENT_MAX_DEPTH; depth++) {
    if (menubar_agent_deadline_passed(deadline)) {
      if (truncated) *truncated = true;
      break;
    }
    if (identifier) {
      char* element_identifier = ax_copy_identifier(element);
      if (element_identifier) {
        if (*identifier) free(*identifier);
        *identifier = element_identifier;
      }
    }

    // Recheck between steps: each query can burn a full messaging timeout,
    // so a head-only check lets one item overrun the budget by several
    // timeouts. Aborting here bounds the overrun to one in-flight query.
    if (menubar_agent_deadline_passed(deadline)) {
      if (truncated) *truncated = true;
      break;
    }

    pid_t pid = 0;
    AXUIElementSetMessagingTimeout(element, AX_MESSAGING_TIMEOUT);
    if (AXUIElementGetPid(element, &pid) != kAXErrorSuccess) break;
    if (pid != agent_pid) {
      owner = pid;
      break;
    }

    if (menubar_agent_deadline_passed(deadline)) {
      if (truncated) *truncated = true;
      break;
    }

    CFArrayRef children = ax_copy_children(element);
    if (!children || CFArrayGetCount(children) == 0) {
      if (children) CFRelease(children);
      break;
    }

    AXUIElementRef next = (AXUIElementRef)CFArrayGetValueAtIndex(children, 0);
    CFRetain(next);
    CFRelease(children);
    CFRelease(element);
    element = next;
  }

  if (item_element) *item_element = element;
  else CFRelease(element);
  return owner;
}

static uint32_t menubar_agent_window_id(pid_t agent_pid, CGRect frame) {
  CFArrayRef window_list = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
                                                      kCGNullWindowID        );
  if (!window_list) return 0;

  uint32_t wid = 0;
  int window_count = CFArrayGetCount(window_list);
  for (int i = 0; i < window_count; i++) {
    CFDictionaryRef dictionary = CFArrayGetValueAtIndex(window_list, i);
    CFNumberRef pid_ref = CFDictionaryGetValue(dictionary, kCGWindowOwnerPID);
    CFDictionaryRef bounds_ref = CFDictionaryGetValue(dictionary,
                                                      kCGWindowBounds);
    CFNumberRef wid_ref = CFDictionaryGetValue(dictionary, kCGWindowNumber);
    if (!pid_ref || !bounds_ref || !wid_ref) continue;

    pid_t pid = 0;
    CFNumberGetValue(pid_ref, kCFNumberIntType, &pid);
    if (pid != agent_pid) continue;

    CGRect bounds;
    if (!CGRectMakeWithDictionaryRepresentation(bounds_ref, &bounds)) continue;
    if (CGRectEqualToRect(CGRectIntegral(bounds), CGRectIntegral(frame))) {
      CFNumberGetValue(wid_ref, kCFNumberIntType, &wid);
      break;
    }
  }

  CFRelease(window_list);
  return wid;
}

// The agent has one window per display. Apple documents no order, so the
// window showing the bar of the main display is picked by its position.
static AXUIElementRef menubar_agent_copy_main_window(AXUIElementRef agent,
                                                     CGRect* window_frame,
                                                     uint64_t deadline) {
  CFArrayRef windows = (CFArrayRef)ax_copy_attribute(agent,
                                                     kAXWindowsAttribute);
  if (!windows) return NULL;
  if (CFGetTypeID(windows) != CFArrayGetTypeID()) {
    CFRelease(windows);
    return NULL;
  }

  CGRect display = CGDisplayBounds(CGMainDisplayID());
  AXUIElementRef result = NULL;
  int window_count = CFArrayGetCount(windows);
  for (int i = 0; i < window_count; i++) {
    if (menubar_agent_deadline_passed(deadline)) break;

    AXUIElementRef window = (AXUIElementRef)CFArrayGetValueAtIndex(windows, i);
    CGRect frame;
    if (!ax_copy_frame(window, &frame)) continue;
    if (!result || CGRectContainsPoint(display, CGPointMake(CGRectGetMidX(frame),
                                                            CGRectGetMidY(frame)))) {
      if (result) CFRelease(result);
      result = (AXUIElementRef)CFRetain(window);
      *window_frame = frame;
      if (CGRectContainsPoint(display, CGPointMake(CGRectGetMidX(frame),
                                                   CGRectGetMidY(frame)))) {
        break;
      }
    }
  }

  CFRelease(windows);
  return result;
}

static CFArrayRef menubar_agent_copy_agent_children(pid_t agent_pid,
                                                    uint64_t deadline,
                                                    CGRect* window_frame_out) {
  AXUIElementRef agent = AXUIElementCreateApplication(agent_pid);
  if (!agent) return NULL;
  AXUIElementSetMessagingTimeout(agent, AX_MESSAGING_TIMEOUT);

  CGRect window_frame = CGRectNull;
  AXUIElementRef window = menubar_agent_copy_main_window(agent,
                                                         &window_frame,
                                                         deadline      );
  CFRelease(agent);
  if (!window) return NULL;
  if (window_frame_out) *window_frame_out = window_frame;

  CFArrayRef children = ax_copy_children(window);
  CFRelease(window);
  return children;
}

void menubar_agent_items_sort(struct menubar_agent_item* items,
                              uint32_t count) {
  // Highest x position first (rightmost first), stable for equal x.
  for (uint32_t i = 1; i < count; i++) {
    struct menubar_agent_item item = items[i];
    int32_t j = i - 1;
    while (j >= 0 && items[j].frame.origin.x < item.frame.origin.x) {
      items[j + 1] = items[j];
      j--;
    }
    items[j + 1] = item;
  }
}

static uint32_t menubar_agent_read_items(struct menubar_agent_item** out,
                                         bool* complete) {
  *out = NULL;
  if (complete) *complete = false;
  pid_t agent_pid = menubar_agent_pid();
  if (!agent_pid || !AXIsProcessTrusted()) return 0;

  uint64_t deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX)
                      + MENUBAR_AGENT_SCAN_BUDGET_NS;

  CGRect window_frame = CGRectNull;
  CFArrayRef children = menubar_agent_copy_agent_children(agent_pid,
                                                          deadline,
                                                          &window_frame);
  uint32_t wid = menubar_agent_window_id(agent_pid, window_frame);
  if (!wid || !children) {
    if (children) CFRelease(children);
    return 0;
  }

  int child_count = CFArrayGetCount(children);
  struct menubar_agent_item* items = calloc(child_count > 0 ? child_count : 1,
                                            sizeof(struct menubar_agent_item));
  uint32_t count = 0;
  bool truncated = false;
  for (int i = 0; i < child_count; i++) {
    if (menubar_agent_deadline_passed(deadline)) {
      truncated = true;
      break;
    }

    AXUIElementRef child = (AXUIElementRef)CFArrayGetValueAtIndex(children, i);
    CGRect frame;
    // Items that are about to leave the bar are kept without a size for a
    // moment, they can not be captured.
    if (!ax_copy_frame(child, &frame)
        || frame.size.width <= 0
        || frame.size.height <= 0) {
      continue;
    }

    if (menubar_agent_deadline_passed(deadline)) {
      truncated = true;
      break;
    }

    char* identifier = NULL;
    bool descent_truncated = false;
    pid_t owner = menubar_agent_resolve_owner(child,
                                              agent_pid,
                                              deadline,
                                              &identifier,
                                              NULL,
                                              &descent_truncated);
    if (descent_truncated) truncated = true;
    char* owner_name = workspace_copy_app_name_for_pid(owner);
    if (!owner_name) owner_name = string_copy("");

    struct menubar_agent_item* item = items + count++;
    item->owner = owner_name;
    item->name = identifier;
    item->wid = wid;
    item->frame = frame;
    item->crop = (CGRect){{ frame.origin.x - window_frame.origin.x,
                            frame.origin.y - window_frame.origin.y },
                          frame.size                                  };
  }
  CFRelease(children);

  menubar_agent_items_sort(items, count);

  // Items without an identifier are named Item-0, Item-1, ... per owner,
  // counted from the right edge of the bar.
  for (uint32_t i = 0; i < count; i++) {
    if (items[i].name) continue;
    uint32_t index = 0;
    for (uint32_t j = 0; j < i; j++) {
      if (!items[j].name || strncmp(items[j].name, "Item-", 5) == 0) {
        if (strcmp(items[i].owner, items[j].owner) == 0) index++;
      }
    }
    char name[32];
    snprintf(name, sizeof(name), "Item-%u", index);
    items[i].name = string_copy(name);
  }

  if (complete) *complete = !truncated;
  *out = items;
  return count;
}

void menubar_agent_items_free(struct menubar_agent_item* items, uint32_t count) {
  if (!items) return;
  for (uint32_t i = 0; i < count; i++) {
    if (items[i].owner) free(items[i].owner);
    if (items[i].name) free(items[i].name);
  }
  free(items);
}

uint32_t menubar_agent_copy_items(struct menubar_agent_item** items) {
  @autoreleasepool {
    uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
    if (!g_cached_valid || now - g_cached_time > MENUBAR_AGENT_CACHE_NS) {
      struct menubar_agent_item* fresh = NULL;
      bool complete = false;
      uint32_t fresh_count = menubar_agent_read_items(&fresh, &complete);
      if (complete || !g_cached_items || !g_cached_complete) {
        // Replace the provisional partial cache too, so every retry scans
        // with fresh results until one scan completes and settles the list.
        menubar_agent_items_free(g_cached_items, g_cached_count);
        g_cached_items = fresh;
        g_cached_count = fresh_count;
        g_cached_complete = complete;
      } else {
        // Deadline expiry: keep the last complete list instead of caching
        // a truncated one (a truncated list would drop items, and every
        // read rescans from child 0 so the same items would starve).
        menubar_agent_items_free(fresh, fresh_count);
      }
      // Stamp at completion, not with the pre-scan sample: a scan may run
      // longer than the TTL, and stamping it early would expire the fresh
      // list the moment it lands.
      g_cached_time = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX);
      g_cached_valid = true;
    }

    *items = NULL;
    if (!g_cached_items || g_cached_count == 0) return 0;

    struct menubar_agent_item* copy = calloc(g_cached_count,
                                             sizeof(struct menubar_agent_item));
    for (uint32_t i = 0; i < g_cached_count; i++) {
      copy[i] = g_cached_items[i];
      copy[i].owner = string_copy(g_cached_items[i].owner);
      copy[i].name = string_copy(g_cached_items[i].name);
    }
    *items = copy;
    return g_cached_count;
  }
}

bool menubar_agent_press(CGRect frame) {
  @autoreleasepool {
    pid_t agent_pid = menubar_agent_pid();
    if (!agent_pid || !AXIsProcessTrusted()) return false;

    uint64_t deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW_APPROX)
                        + MENUBAR_AGENT_SCAN_BUDGET_NS;

    CFArrayRef children = menubar_agent_copy_agent_children(agent_pid,
                                                            deadline,
                                                            NULL);
    if (!children) return false;

    CGPoint center = CGPointMake(CGRectGetMidX(frame), CGRectGetMidY(frame));
    bool pressed = false;
    int child_count = CFArrayGetCount(children);
    for (int i = 0; i < child_count; i++) {
      if (menubar_agent_deadline_passed(deadline)) break;

      AXUIElementRef child = (AXUIElementRef)CFArrayGetValueAtIndex(children,
                                                                    i       );
      CGRect child_frame;
      if (!ax_copy_frame(child, &child_frame)
          || !CGRectContainsPoint(child_frame, center)) {
        continue;
      }

      AXUIElementRef element = NULL;
      menubar_agent_resolve_owner(child, agent_pid, deadline, NULL, &element, NULL);
      if (!element) break;

      AXUIElementSetMessagingTimeout(element, AX_MESSAGING_TIMEOUT);
      pressed = AXUIElementPerformAction(element, kAXPressAction)
                == kAXErrorSuccess;
      CFRelease(element);
      break;
    }

    CFRelease(children);
    return pressed;
  }
}
