/* Markup seam: escapes colour the runs and never reach the drawn string. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"
#include "text_markup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_stubs.h"

static int failures;

static void expect(bool condition, const char* what) {
  if (condition) return;
  fprintf(stderr, "FAIL %s\n", what);
  failures++;
}

static CFAttributedStringRef markup_attr_string(const char* string) {
  struct text text = { 0 };
  text_init(&text);
  text.markup = true;
  text_set_string(&text, string_copy((char*)string), true);
  CFAttributedStringRef attr = text_markup_create_attributed_string(&text);
  // attr is an independent object; destroying text releases only its own line.
  text_destroy(&text);
  return attr;
}

static bool has_context_colour(CFAttributedStringRef attr, CFIndex index) {
  return CFAttributedStringGetAttribute(attr, index,
                                        kCTForegroundColorFromContextAttributeName,
                                        NULL) == kCFBooleanTrue;
}

static CGColorRef explicit_colour(CFAttributedStringRef attr, CFIndex index) {
  return (CGColorRef)CFAttributedStringGetAttribute(attr,
                                                    index,
                                                    kCTForegroundColorAttributeName,
                                                    NULL);
}

// Copy family: each copy targets a destroyed/cleared dest, then both sides are
// destroyed. ASan checks the ownership handoff (image refs, strings, fonts).
static void test_copy_family(void) {
  struct text text_source = { 0 };
  struct text text_target = { 0 };
  text_init(&text_source);
  text_init(&text_target);

  CGColorSpaceRef color_space = CGColorSpaceCreateDeviceRGB();
  CGContextRef bitmap = CGBitmapContextCreate(NULL, 1, 1, 8, 4, color_space,
                                              kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(color_space);
  CGImageRef pixel = CGBitmapContextCreateImage(bitmap);
  CGContextRelease(bitmap);
  image_set_image(&text_source.background.image, pixel,
                  (CGRect){{0, 0}, {1, 1}}, true);

  text_destroy(&text_target);
  text_copy(&text_target, &text_source);
  expect(text_target.background.image.image_ref != NULL,
         "text_copy carries background image");
  text_destroy(&text_source);
  text_destroy(&text_target);

  struct badge badge_source = { 0 };
  struct badge badge_target = { 0 };
  badge_init(&badge_source);
  badge_init(&badge_target);
  badge_destroy(&badge_target);
  badge_copy(&badge_target, &badge_source);
  badge_destroy(&badge_source);
  badge_destroy(&badge_target);

  struct ring ring_source = { 0 };
  struct ring ring_target = { 0 };
  ring_init(&ring_source);
  ring_init(&ring_target);
  ring_destroy(&ring_target);
  ring_copy(&ring_target, &ring_source);
  ring_destroy(&ring_source);
  ring_destroy(&ring_target);

  struct slider slider_source = { 0 };
  struct slider slider_target = { 0 };
  slider_init(&slider_source);
  slider_init(&slider_target);
  slider_destroy(&slider_target);
  slider_copy(&slider_target, &slider_source);
  slider_destroy(&slider_source);
  slider_destroy(&slider_target);
}

// SF symbol load: success sizes like the load path; a failed load restores the
// old name, percentage and image ref.
static void test_image_symbol(void) {
  struct image image = { 0 };
  image_init(&image);
  // image_load takes ownership of path (it frees it via res_path).
  if (!image_load(&image, string_copy("sf.star.fill"), stderr)) {
    // Variable symbol rendering unavailable on this system: nothing to check.
    image_destroy(&image);
    return;
  }

  expect(image.symbol_name != NULL, "symbol load stores name");
  expect(image.image_ref != NULL, "symbol load creates image");
  if (image.image_ref)
    expect(image.size.width == (float)CGImageGetWidth(image.image_ref),
           "symbol load sizes like load path");

  char* old_name = image.symbol_name ? string_copy(image.symbol_name) : NULL;
  double old_percentage = image.symbol_percentage;
  CGImageRef old_ref = image.image_ref;
  expect(!image_load(&image, string_copy("sf.this_symbol_does_not_exist_zz"),
                     stderr),
         "invalid symbol load fails");
  expect(image.symbol_name && old_name
         && strcmp(image.symbol_name, old_name) == 0,
         "failed load keeps symbol name");
  expect(image.symbol_percentage == old_percentage,
         "failed load keeps percentage");
  expect(image.image_ref == old_ref, "failed load keeps image ref");
  if (old_name) free(old_name);

  // get_token reads one past the terminator to skip token separators, so
  // give it the double-null layout production message buffers have.
  char percentage[4] = "50";
  struct token percentage_property = { PROPERTY_PERCENTAGE,
                                       strlen(PROPERTY_PERCENTAGE) };
  expect(image_parse_sub_domain(&image, stderr, percentage_property,
                                percentage),
         "percentage parse reports refresh");
  expect(image.image_ref != NULL
         && image.size.width == (float)CGImageGetWidth(image.image_ref),
         "reload keeps load-path sizing");

  image_destroy(&image);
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

  /* Run colour attributes, built directly by text_markup (finding 6).
     The parser supports the truecolour form ESC[38;2;r;g;bm named in
     text_markup.h; a plain \e[31m has no params branch in text_markup.c
     and stays a context-colour run, so explicit colour uses 38;2. */
  CFAttributedStringRef plain_attr = markup_attr_string("AB");
  expect(plain_attr != NULL, "plain attributed string built");
  if (plain_attr) {
    expect(CFAttributedStringGetLength(plain_attr) == 2, "plain run length");
    expect(has_context_colour(plain_attr, 0), "plain run uses context colour");
    expect(explicit_colour(plain_attr, 0) == NULL,
           "plain run has no baked text colour");
    CFRelease(plain_attr);
  }

  CFAttributedStringRef red_attr =
    markup_attr_string("\x1b[38;2;255;0;0mred\x1b[0mplain");
  expect(red_attr != NULL, "red attributed string built");
  if (red_attr) {
    CGColorRef red = explicit_colour(red_attr, 0);
    expect(CFAttributedStringGetLength(red_attr) == 8, "red markup length");
    expect(red != NULL, "red run has explicit colour");
    if (red) {
      const CGFloat* comps = CGColorGetComponents(red);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "red run colour components");
    }
    expect(!has_context_colour(red_attr, 0), "red run is not context colour");
    expect(explicit_colour(red_attr, 5) == NULL,
           "plain after reset has no baked colour");
    expect(has_context_colour(red_attr, 5),
           "plain after reset uses context colour");
    CFRelease(red_attr);
  }

  /* Explicit colour persists across a non-colour escape (ESC[1m);
     only ESC[0m/39m returns the following run to context colour. */
  CFAttributedStringRef persist_attr =
    markup_attr_string("\x1b[38;2;255;0;0mR\x1b[1mX\x1b[0mY");
  expect(persist_attr != NULL, "persist attributed string built");
  if (persist_attr) {
    CGColorRef rx = explicit_colour(persist_attr, 1);
    expect(CFAttributedStringGetLength(persist_attr) == 3, "persist markup length");
    expect(rx != NULL, "run after ESC[1m keeps explicit colour");
    if (rx) {
      const CGFloat* comps = CGColorGetComponents(rx);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "run after ESC[1m is still red");
    }
    expect(!has_context_colour(persist_attr, 1), "run after ESC[1m is not context colour");
    expect(explicit_colour(persist_attr, 2) == NULL,
           "run after ESC[0m has no baked colour");
    expect(has_context_colour(persist_attr, 2),
           "run after ESC[0m uses context colour");
    CFRelease(persist_attr);
  }

  /* Combined SGR: 38;2;r;g;b;1 is standard red plus bold. */
  CFAttributedStringRef combined_attr =
    markup_attr_string("\x1b[38;2;255;0;0;1mZ");
  expect(combined_attr != NULL, "combined attributed string built");
  if (combined_attr) {
    CGColorRef combined = explicit_colour(combined_attr, 0);
    expect(CFAttributedStringGetLength(combined_attr) == 1, "combined markup length");
    expect(combined != NULL, "combined run has explicit colour");
    if (combined) {
      const CGFloat* comps = CGColorGetComponents(combined);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "combined run is red");
    }
    CFRelease(combined_attr);
  }

  CFAttributedStringRef bold_first_attr =
    markup_attr_string("\x1b[1;38;2;255;0;0mZ");
  expect(bold_first_attr != NULL, "bold-first attributed string built");
  if (bold_first_attr) {
    CGColorRef bold_first = explicit_colour(bold_first_attr, 0);
    expect(CFAttributedStringGetLength(bold_first_attr) == 1, "bold-first markup length");
    expect(bold_first != NULL, "bold-first run has explicit colour");
    if (bold_first) {
      const CGFloat* comps = CGColorGetComponents(bold_first);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "bold-first run is red");
    }
    CFRelease(bold_first_attr);
  }

  /* Truecolour components above 255 clamp to 255, never wrap. */
  CFAttributedStringRef clamp_attr =
    markup_attr_string("\x1b[38;2;300;0;0mC");
  expect(clamp_attr != NULL, "clamp attributed string built");
  if (clamp_attr) {
    CGColorRef clamped = explicit_colour(clamp_attr, 0);
    expect(CFAttributedStringGetLength(clamp_attr) == 1, "clamp markup length");
    expect(clamped != NULL, "clamp run has explicit colour");
    if (clamped) {
      const CGFloat* comps = CGColorGetComponents(clamped);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "300 clamps to 255");
    }
    CFRelease(clamp_attr);
  }

  /* All truecolour channels above 255 clamp to 255. */
  CFAttributedStringRef clamp_all_attr =
    markup_attr_string("\x1b[38;2;300;400;500mW");
  expect(clamp_all_attr != NULL, "clamp-all attributed string built");
  if (clamp_all_attr) {
    CGColorRef clamped_all = explicit_colour(clamp_all_attr, 0);
    expect(clamped_all != NULL, "clamp-all run has explicit colour");
    if (clamped_all) {
      const CGFloat* comps = CGColorGetComponents(clamped_all);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1] - 1.0) < 0.01
             && fabs(comps[2] - 1.0) < 0.01, "300/400/500 all clamp to 255");
    }
    CFRelease(clamp_all_attr);
  }

  /* Runs beyond the initial capacity grow instead of freezing colour. */
  char many_runs[8192];
  many_runs[0] = '\0';
  size_t many_used = 0;
  for (int i = 0; i < 130; i++)
    many_used += snprintf(many_runs + many_used, sizeof many_runs - many_used,
                          i % 2 ? "\x1b[38;2;0;255;0mX" : "\x1b[38;2;255;0;0mX");
  CFAttributedStringRef many_runs_attr = markup_attr_string(many_runs);
  expect(many_runs_attr != NULL, "many-runs attributed string built");
  if (many_runs_attr) {
    CGColorRef last = explicit_colour(many_runs_attr, 129);
    expect(CFAttributedStringGetLength(many_runs_attr) == 130, "many-runs length");
    expect(last != NULL, "run 129 has explicit colour");
    if (last) {
      const CGFloat* comps = CGColorGetComponents(last);
      expect(fabs(comps[0]) < 0.01 && fabs(comps[1] - 1.0) < 0.01
             && fabs(comps[2]) < 0.01, "run 129 is green not frozen at cap");
    }
    CFRelease(many_runs_attr);
  }

  /* ESC[m (empty params) resets like ESC[0m. */
  CFAttributedStringRef empty_reset_attr =
    markup_attr_string("\x1b[38;2;255;0;0mR\x1b[mY");
  expect(empty_reset_attr != NULL, "empty-reset attributed string built");
  if (empty_reset_attr) {
    expect(CFAttributedStringGetLength(empty_reset_attr) == 2, "empty-reset markup length");
    expect(explicit_colour(empty_reset_attr, 1) == NULL,
           "run after ESC[m has no baked colour");
    expect(has_context_colour(empty_reset_attr, 1),
           "run after ESC[m uses context colour");
    CFRelease(empty_reset_attr);
  }

  /* Excess params: escape consumed through 'm', raw bytes never render. */
  CFAttributedStringRef many_attr = markup_attr_string(
    "\x1b[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1mAB");
  expect(many_attr != NULL, "excess-param attributed string built");
  if (many_attr) {
    CFStringRef rendered = CFAttributedStringGetString(many_attr);
    expect(CFAttributedStringGetLength(many_attr) == 2, "excess-param markup length");
    expect(CFStringGetCharacterAtIndex(rendered, 0) == 'A'
           && CFStringGetCharacterAtIndex(rendered, 1) == 'B',
           "excess-param escape does not render literal");
    CFRelease(many_attr);
  }

  /* Huge param value saturates safely and the escape is consumed. */
  CFAttributedStringRef huge_attr =
    markup_attr_string("\x1b[999999999999999999999999mAB");
  expect(huge_attr != NULL, "huge-param attributed string built");
  if (huge_attr) {
    expect(CFAttributedStringGetLength(huge_attr) == 2, "huge-param markup length");
    CFRelease(huge_attr);
  }

  /* Unsupported SGR components are skipped, never reprocessed as resets. */
  CFAttributedStringRef bg_attr =
    markup_attr_string("\x1b[38;2;255;0;0mA\x1b[48;2;0;0;0mB");
  expect(bg_attr != NULL, "background-skip attributed string built");
  if (bg_attr) {
    CGColorRef bg_red = explicit_colour(bg_attr, 1);
    expect(CFAttributedStringGetLength(bg_attr) == 2, "background-skip markup length");
    expect(bg_red != NULL, "run after ESC[48;2m keeps explicit colour");
    if (bg_red) {
      const CGFloat* comps = CGColorGetComponents(bg_red);
      expect(fabs(comps[0] - 1.0) < 0.01 && fabs(comps[1]) < 0.01
             && fabs(comps[2]) < 0.01, "run after ESC[48;2m is still red");
    }
    expect(!has_context_colour(bg_attr, 1), "run after ESC[48;2m is not context colour");
    CFRelease(bg_attr);
  }

  CFAttributedStringRef palette_attr =
    markup_attr_string("\x1b[38;5;0mA");
  expect(palette_attr != NULL, "palette attributed string built");
  if (palette_attr) {
    expect(CFAttributedStringGetLength(palette_attr) == 1, "palette markup length");
    expect(explicit_colour(palette_attr, 0) == NULL,
           "38;5;0 run has no explicit colour");
    expect(has_context_colour(palette_attr, 0),
           "38;5;0 run uses context colour");
    CFRelease(palette_attr);
  }

  /* Malformed escapes: no crash, and the literal bytes stay in the string. */
  const char* trailing_esc = "AB\x1b";
  CFAttributedStringRef bad1 = markup_attr_string(trailing_esc);
  expect(bad1 != NULL, "lone trailing ESC does not crash");
  if (bad1) {
    expect(CFAttributedStringGetLength(bad1) == strlen(trailing_esc),
           "lone trailing ESC kept literal");
    CFRelease(bad1);
  }

  const char* unknown_final = "\x1b[38;2;255xred";
  CFAttributedStringRef bad2 = markup_attr_string(unknown_final);
  expect(bad2 != NULL, "unknown escape final byte does not crash");
  if (bad2) {
    expect(CFAttributedStringGetLength(bad2) == strlen(unknown_final),
           "unknown escape final byte kept literal");
    CFRelease(bad2);
  }

  test_copy_family();
  test_image_symbol();

  printf("plain=%.2f markup=%.2f %s\n", plain_width, markup_width,
         failures ? "FAIL" : "PASS markup");
  text_destroy(&plain);
  text_destroy(&markup);
  return failures ? 1 : 0;
}
