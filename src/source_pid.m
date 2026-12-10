#include "source_pid.h"
#include "misc/helpers.h"
#include <AppKit/AppKit.h>
#include <pthread.h>
#include <math.h>

// The Accessibility API attribute for the extras menu bar (status items area)
// This is documented in Apple's Accessibility Programming Guide
#define kAXExtrasMenuBarAttribute CFSTR("AXExtrasMenuBar")

// Same timeout the MenuBarAgent reader uses, so a single unresponsive app can
// not block the main thread for long.
static const float SOURCE_PID_MESSAGING_TIMEOUT = 0.25f;

// Aggregate budget for one scan. Per-call timeouts bound a single query, this
// bounds apps x children so one hung app can not block the main thread for
// the whole scan. Bailing leaves apps UNTRIED for the next cycle.
static const uint64_t SOURCE_PID_SCAN_BUDGET_NS = 1000000000ULL; // ~1 second

// Whether an app was already asked for its extras menu bar. A failed lookup is
// remembered, otherwise every item update would query the app again.
typedef enum {
    EXTRAS_MENU_BAR_UNTRIED = 0,
    EXTRAS_MENU_BAR_PRESENT,
    EXTRAS_MENU_BAR_ABSENT,
} extras_menu_bar_state;

// Cache for running applications and their extras menu bars
typedef struct {
    pid_t pid;
    char* name;
    AXUIElementRef app_element;
    AXUIElementRef extras_menu_bar;
    extras_menu_bar_state extras_state;
} cached_app_t;

// The cached apps, copied out of the cache for a scan so no accessibility
// call is made while the cache mutex is held
typedef struct {
    pid_t pid;
    AXUIElementRef app_element;
    AXUIElementRef extras_menu_bar;
    extras_menu_bar_state extras_state;
} app_lookup_t;

static cached_app_t* g_cached_apps = NULL;
static int g_cached_apps_count = 0;
static pthread_mutex_t g_cache_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool g_initialized = false;
static uint64_t g_last_refresh_time = 0;
// Round-robin snapshot start, so a hung app early in the cache does not
// consume every scan budget before later apps are reached.
static int g_snapshot_rotation = 0;
static const uint64_t CACHE_REFRESH_INTERVAL_NS = 5000000000ULL; // 5 seconds in nanoseconds

// Helper to calculate distance between two points
static double point_distance(CGPoint a, CGPoint b) {
    double dx = a.x - b.x;
    double dy = a.y - b.y;
    return sqrt(dx * dx + dy * dy);
}

// Helper to get the center of a rect
static CGPoint rect_center(CGRect rect) {
    return CGPointMake(rect.origin.x + rect.size.width / 2.0,
                       rect.origin.y + rect.size.height / 2.0);
}

bool source_pid_needs_workaround(void) {
    // macOS Tahoe (26.x) changed menu bar item ownership to Control Center
    // Check at runtime using NSProcessInfo
    NSOperatingSystemVersion version = [[NSProcessInfo processInfo] operatingSystemVersion];
    // macOS Tahoe is version 26.x
    return version.majorVersion >= 26;
}

void source_pid_cache_init(void) {
    if (g_initialized) return;
    g_initialized = true;
    source_pid_cache_refresh();
}

// Get the frame of an accessibility element. Sets a short messaging timeout
// so a hung app can not block the caller indefinitely.
bool ax_copy_frame(AXUIElementRef element, CGRect* out_frame) {
    if (!element) return false;
    AXUIElementSetMessagingTimeout(element, SOURCE_PID_MESSAGING_TIMEOUT);

    AXValueRef position_value = NULL;
    AXValueRef size_value = NULL;
    CGPoint position;
    CGSize size;

    AXError err = AXUIElementCopyAttributeValue(element, kAXPositionAttribute,
                                                 (CFTypeRef*)&position_value);
    if (err != kAXErrorSuccess || !position_value) {
        return false;
    }

    err = AXUIElementCopyAttributeValue(element, kAXSizeAttribute,
                                         (CFTypeRef*)&size_value);
    if (err != kAXErrorSuccess || !size_value) {
        CFRelease(position_value);
        return false;
    }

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
CFArrayRef ax_copy_children(AXUIElementRef element) {
    if (!element) return NULL;
    AXUIElementSetMessagingTimeout(element, SOURCE_PID_MESSAGING_TIMEOUT);

    CFTypeRef children = NULL;
    if (AXUIElementCopyAttributeValue(element, kAXChildrenAttribute,
                                      &children) != kAXErrorSuccess) {
        return NULL;
    }
    if (children && CFGetTypeID(children) != CFArrayGetTypeID()) {
        CFRelease(children);
        return NULL;
    }
    return (CFArrayRef)children;
}

// Check if an accessibility element is enabled
bool ax_element_enabled(AXUIElementRef element) {
    if (!element) return false;
    AXUIElementSetMessagingTimeout(element, SOURCE_PID_MESSAGING_TIMEOUT);

    CFBooleanRef enabled_ref = NULL;
    AXError err = AXUIElementCopyAttributeValue(element, kAXEnabledAttribute,
                                                 (CFTypeRef*)&enabled_ref);
    if (err != kAXErrorSuccess || !enabled_ref) {
        return false;
    }

    bool enabled = CFBooleanGetValue(enabled_ref);
    CFRelease(enabled_ref);
    return enabled;
}

static void free_cached_app(cached_app_t* app) {
    if (app->name) {
        free(app->name);
        app->name = NULL;
    }
    if (app->extras_menu_bar) {
        CFRelease(app->extras_menu_bar);
        app->extras_menu_bar = NULL;
    }
    if (app->app_element) {
        CFRelease(app->app_element);
        app->app_element = NULL;
    }
}

void source_pid_cache_refresh(void) {
    // Throttle refreshes to avoid performance issues
    uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);

    pthread_mutex_lock(&g_cache_mutex);

    // Check throttle inside the lock to avoid race conditions
    if (g_last_refresh_time > 0 && (now - g_last_refresh_time) < CACHE_REFRESH_INTERVAL_NS) {
        pthread_mutex_unlock(&g_cache_mutex);
        return; // Skip refresh if we refreshed recently
    }

    g_last_refresh_time = now;

    // Free existing cache
    if (g_cached_apps) {
        for (int i = 0; i < g_cached_apps_count; i++) {
            free_cached_app(&g_cached_apps[i]);
        }
        free(g_cached_apps);
        g_cached_apps = NULL;
        g_cached_apps_count = 0;
    }

    // Get list of running applications
    NSArray* running_apps = [[NSWorkspace sharedWorkspace] runningApplications];
    g_cached_apps_count = (int)[running_apps count];
    g_cached_apps = calloc(g_cached_apps_count, sizeof(cached_app_t));

    int actual_count = 0;
    for (NSRunningApplication* app in running_apps) {
        // Skip apps that can't have menu bar items
        if (app.activationPolicy == NSApplicationActivationPolicyProhibited) {
            continue;
        }

        pid_t pid = app.processIdentifier;

        cached_app_t* cached = &g_cached_apps[actual_count];
        cached->pid = pid;
        cached->name = app.localizedName ? strdup([app.localizedName UTF8String]) : NULL;
        cached->app_element = AXUIElementCreateApplication(pid);
        if (cached->app_element) {
            AXUIElementSetMessagingTimeout(cached->app_element,
                                           SOURCE_PID_MESSAGING_TIMEOUT);
        }
        cached->extras_menu_bar = NULL;
        cached->extras_state = EXTRAS_MENU_BAR_UNTRIED;

        actual_count++;
    }
    g_cached_apps_count = actual_count;

    pthread_mutex_unlock(&g_cache_mutex);
}

// Try to get the extras menu bar for an application (lazy initialization).
// The state is remembered, so a failed lookup is not repeated.
static AXUIElementRef lookup_extras_menu_bar(app_lookup_t* app) {
    if (app->extras_state == EXTRAS_MENU_BAR_PRESENT) {
        return app->extras_menu_bar;
    }

    if (app->extras_state == EXTRAS_MENU_BAR_ABSENT) {
        return NULL;
    }

    if (!app->app_element) {
        return NULL;
    }

    // Check if accessibility is trusted
    if (!AXIsProcessTrusted()) {
        return NULL;
    }

    // Try to get the extras menu bar attribute
    AXUIElementRef extras_bar = NULL;
    AXError error = AXUIElementCopyAttributeValue(app->app_element,
                                                   kAXExtrasMenuBarAttribute,
                                                   (CFTypeRef*)&extras_bar);

    if (error == kAXErrorSuccess && extras_bar) {
        AXUIElementSetMessagingTimeout(extras_bar, SOURCE_PID_MESSAGING_TIMEOUT);
        app->extras_menu_bar = extras_bar;
        app->extras_state = EXTRAS_MENU_BAR_PRESENT;
        return extras_bar;
    }

    // Only a missing attribute/value is permanent. Transient errors
    // (messaging timeout -> kAXErrorCannotComplete, API disabled) leave the
    // state untried so the next throttled refresh can retry.
    if (extras_bar) CFRelease(extras_bar);
    if (error == kAXErrorAttributeUnsupported || error == kAXErrorNoValue) {
        app->extras_state = EXTRAS_MENU_BAR_ABSENT;
    }
    return NULL;
}

// Copies the cached apps so the scan can run without holding the cache mutex
static app_lookup_t* snapshot_cached_apps(int* out_count) {
    *out_count = 0;

    pthread_mutex_lock(&g_cache_mutex);
    int count = g_cached_apps_count;
    app_lookup_t* apps = count > 0 ? calloc(count, sizeof(app_lookup_t)) : NULL;
    if (count > 0 && !apps) {
        pthread_mutex_unlock(&g_cache_mutex);
        return NULL;
    }
    int start = count > 0 ? g_snapshot_rotation % count : 0;
    g_snapshot_rotation = start + 1;
    for (int k = 0; k < count; k++) {
        int i = (start + k) % count;
        apps[k].pid = g_cached_apps[i].pid;
        apps[k].extras_state = g_cached_apps[i].extras_state;
        if (g_cached_apps[i].app_element) {
            apps[k].app_element = (AXUIElementRef)CFRetain(g_cached_apps[i].app_element);
        }
        if (g_cached_apps[i].extras_menu_bar) {
            apps[k].extras_menu_bar = (AXUIElementRef)CFRetain(g_cached_apps[i].extras_menu_bar);
        }
    }
    pthread_mutex_unlock(&g_cache_mutex);

    *out_count = count;
    return apps;
}

// Stores the results of a scan back into the cache. An app that is already
// resolved in the cache is left untouched, so a stale scan can not replace it.
static void store_app_lookups(app_lookup_t* apps, int count) {
    pthread_mutex_lock(&g_cache_mutex);
    for (int i = 0; i < count; i++) {
        cached_app_t* cached = NULL;
        for (int j = 0; j < g_cached_apps_count; j++) {
            if (g_cached_apps[j].pid == apps[i].pid) {
                cached = &g_cached_apps[j];
                break;
            }
        }
        if (!cached || cached->extras_state != EXTRAS_MENU_BAR_UNTRIED) continue;

        cached->extras_state = apps[i].extras_state;
        if (apps[i].extras_menu_bar) {
            cached->extras_menu_bar = (AXUIElementRef)CFRetain(apps[i].extras_menu_bar);
        }
    }
    pthread_mutex_unlock(&g_cache_mutex);
}

static void free_app_lookups(app_lookup_t* apps, int count) {
    for (int i = 0; i < count; i++) {
        if (apps[i].extras_menu_bar) CFRelease(apps[i].extras_menu_bar);
        if (apps[i].app_element) CFRelease(apps[i].app_element);
    }
    free(apps);
}

pid_t source_pid_for_window(CGRect window_bounds) {
    if (!source_pid_needs_workaround()) {
        return 0;
    }

    if (!AXIsProcessTrusted()) {
        return 0;
    }

    // Throttled rebuild of the app list, so an app that starts later or gains a
    // status item later is looked up again.
    source_pid_cache_refresh();

    int app_count = 0;
    app_lookup_t* apps = snapshot_cached_apps(&app_count);
    if (!apps) {
        return 0;
    }

    CGPoint window_center = rect_center(window_bounds);
    pid_t result_pid = 0;
    uint64_t scan_deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC)
                             + SOURCE_PID_SCAN_BUDGET_NS;
    bool deadline_exceeded = false;

    // Prioritize apps that already have a cached extras menu bar
    // by iterating through them first
    for (int pass = 0; pass < 2 && result_pid == 0 && !deadline_exceeded; pass++) {
        for (int i = 0; i < app_count && result_pid == 0 && !deadline_exceeded; i++) {
            app_lookup_t* app = &apps[i];
            bool known_present = app->extras_state == EXTRAS_MENU_BAR_PRESENT;

            // First pass: only check apps with cached extras menu bars
            // Second pass: try to get extras menu bars for remaining apps
            if (pass == 0 && !known_present) continue;
            if (pass == 1 && known_present) continue;

            if (clock_gettime_nsec_np(CLOCK_MONOTONIC) >= scan_deadline) {
                deadline_exceeded = true;
                break;
            }

            AXUIElementRef extras_bar = lookup_extras_menu_bar(app);
            if (!extras_bar) continue;

            CFArrayRef children = ax_copy_children(extras_bar);
            if (!children) continue;

            CFIndex child_count = CFArrayGetCount(children);
            for (CFIndex j = 0; j < child_count; j++) {
                if (clock_gettime_nsec_np(CLOCK_MONOTONIC) >= scan_deadline) {
                    deadline_exceeded = true;
                    break;
                }

                AXUIElementRef child = (AXUIElementRef)CFArrayGetValueAtIndex(children, j);
                AXUIElementSetMessagingTimeout(child, SOURCE_PID_MESSAGING_TIMEOUT);

                if (!ax_element_enabled(child)) continue;

                if (clock_gettime_nsec_np(CLOCK_MONOTONIC) >= scan_deadline) {
                    deadline_exceeded = true;
                    break;
                }

                CGRect child_frame;
                if (!ax_copy_frame(child, &child_frame)) continue;

                // Check if the centers are close enough (within 1 point)
                CGPoint child_center = rect_center(child_frame);
                double distance = point_distance(window_center, child_center);

                if (distance <= 1.0) {
                    result_pid = app->pid;
                    break;
                }
            }

            CFRelease(children);
        }
    }

    store_app_lookups(apps, app_count);
    free_app_lookups(apps, app_count);
    return result_pid;
}

char* source_name_for_window(CGRect window_bounds) {
    if (!source_pid_needs_workaround()) {
        return NULL;
    }

    pid_t source_pid = source_pid_for_window(window_bounds);
    if (source_pid == 0) {
        return NULL;
    }

    pthread_mutex_lock(&g_cache_mutex);

    char* result = NULL;
    for (int i = 0; i < g_cached_apps_count; i++) {
        if (g_cached_apps[i].pid == source_pid && g_cached_apps[i].name) {
            result = strdup(g_cached_apps[i].name);
            break;
        }
    }

    pthread_mutex_unlock(&g_cache_mutex);
    return result;
}