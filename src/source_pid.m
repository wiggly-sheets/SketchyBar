#include "source_pid.h"

// The MenuBarAgent reader uses the same timeout, so a single unresponsive
// app can not block the main thread for long.
static const float SOURCE_PID_MESSAGING_TIMEOUT = 0.25f;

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
