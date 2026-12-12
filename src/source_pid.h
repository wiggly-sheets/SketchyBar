#pragma once
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdbool.h>

// Accessibility helpers shared with the MenuBarAgent reader.
// ax_copy_children returns a reference the caller has to release.
// Each helper sets a short messaging timeout on the element before querying.
bool ax_copy_frame(AXUIElementRef element, CGRect* out_frame);
CFArrayRef ax_copy_children(AXUIElementRef element);