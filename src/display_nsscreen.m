#include "display_nsscreen.h"

#import <AppKit/AppKit.h>

static NSScreen* screen_for_display(uint32_t did) {
  for (NSScreen* screen in [NSScreen screens]) {
    NSNumber* screen_number = screen.deviceDescription[@"NSScreenNumber"];
    if (screen_number && screen_number.unsignedIntValue == did) return screen;
  }
  return nil;
}

int display_nsscreen_top_safe_area_inset(uint32_t did) {
  #if __MAC_OS_X_VERSION_MAX_ALLOWED >= 120000
  if (__builtin_available(macos 12.0, *)) {
    @autoreleasepool {
      NSScreen* screen = screen_for_display(did);
      if (screen) return (int)screen.safeAreaInsets.top;
    }
  }
  #endif
  return 0;
}

int display_nsscreen_top_inset(uint32_t did) {
  @autoreleasepool {
    NSScreen* screen = screen_for_display(did);
    if (screen) {
      NSRect frame = screen.frame;
      NSRect visible_frame = screen.visibleFrame;
      CGFloat top_inset = NSMaxY(frame) - NSMaxY(visible_frame);

      // visibleFrame includes the full reserved strip above normal app windows.
      // On Tahoe that is one pixel taller than the visually aligned menu-bar area,
      // so subtract one pixel to keep SketchyBar flush with the native menu bar.
      top_inset -= 1;
      if (top_inset < 0) top_inset = 0;
      return (int)(top_inset + 0.5);
    }
  }

  return -1;
}

int display_nsscreen_bottom_inset(uint32_t did) {
  @autoreleasepool {
    NSScreen* screen = screen_for_display(did);
    if (screen) {
      // visibleFrame leaves out whatever the Dock reserves, so a positive
      // bottom inset means the Dock sits at the bottom of this display.
      CGFloat bottom_inset = screen.visibleFrame.origin.y - screen.frame.origin.y;
      if (bottom_inset < 0) bottom_inset = 0;
      return (int)(bottom_inset + 0.5);
    }
  }

  return -1;
}
