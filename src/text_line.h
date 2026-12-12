#pragma once
#include <CoreText/CoreText.h>

// CoreText line state shared by struct text and struct badge. Both create and
// measure their lines through text.h. It lives in its own header because
// text.h includes badge.h (struct text holds struct badge by value), so
// badge.h must not include text.h.
struct text_line {
  CTLineRef line;
  // Owned reference to the attributed string the line was built from; the
  // rendered leading-space count is measured from it.
  CFAttributedStringRef attributed_string;
  CGFloat ascent;
  CGFloat descent;
};
