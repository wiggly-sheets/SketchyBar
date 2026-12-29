/* Markup seam: escapes colour the runs and never reach the drawn string. */
#include "misc/helpers.h"
#include "bar_manager.h"
#include "mach.h"
#include "text.h"
#include "text_markup.h"
#include "symbol.h"
#include "ring.h"
#include "graph.h"
#include "custom_events.h"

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

// Asserts that the run at index carries an explicit colour with the given
// components; what names the run in the failure output.
static void expect_explicit_rgb(CFAttributedStringRef attr, CFIndex index,
                                CGFloat red, CGFloat green, CGFloat blue,
                                const char* what) {
  CGColorRef color = explicit_colour(attr, index);
  expect(color != NULL, what);
  if (!color) return;
  const CGFloat* components = CGColorGetComponents(color);
  expect(fabs(components[0] - red) < 0.01 && fabs(components[1] - green) < 0.01
         && fabs(components[2] - blue) < 0.01, what);
}

static CGImageRef test_pixel(void) {
  CGColorSpaceRef color_space = CGColorSpaceCreateDeviceRGB();
  CGContextRef bitmap = CGBitmapContextCreate(NULL, 1, 1, 8, 4, color_space,
                                              kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(color_space);
  CGImageRef pixel = CGBitmapContextCreateImage(bitmap);
  CGContextRelease(bitmap);
  return pixel;
}

// Copy family: each copy targets a destroyed/cleared dest, then both sides are
// destroyed. ASan checks the ownership handoff (image refs, strings, fonts).
static void test_copy_family(void) {
  struct text text_source = { 0 };
  struct text text_target = { 0 };
  text_init(&text_source);
  text_init(&text_target);

  CGImageRef pixel = test_pixel();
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
  if (!symbol_variable_rendering_available()) {
    // No variable rendering on this system: nothing to check.
    image_destroy(&image);
    return;
  }
  expect(image_load(&image, string_copy("sf.star.fill"), stderr),
         "symbol load succeeds");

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

  // NaN passes every comparison, so it must be clamped by the bit test or it
  // reaches symbol_create_image.
  char invalid_percentage[8] = "nan";
  struct token invalid_percentage_property = { PROPERTY_PERCENTAGE,
                                               strlen(PROPERTY_PERCENTAGE) };
  image_parse_sub_domain(&image, stderr, invalid_percentage_property,
                         invalid_percentage);
  expect(image.symbol_percentage == 0.f, "non-finite percentage clamps");

  image_destroy(&image);
}

// icon.font.typographical_width is documented (README) and must reach the
// font parser, whose subdomain entry is "typographical_width".
static void test_font_typographical_width(void) {
  struct text text = { 0 };
  text_init(&text);

  char property_text[] = "font.typographical_width";
  struct token property = { property_text, strlen(property_text) };
  // get_token reads one past the terminator, so keep the double-null layout
  // production message buffers have.
  char message[8] = "true";
  expect(text_parse_sub_domain(&text, stderr, property, message),
         "font.typographical_width parses");
  expect(text.font.typographical_width, "typographical_width flag set");

  text_destroy(&text);
}

static char* read_stream_contents(FILE* stream) {
  fflush(stream);
  long size = ftell(stream);
  rewind(stream);
  char* buffer = calloc((size_t)size + 1, 1);
  if (buffer && fread(buffer, 1, (size_t)size, stream) != (size_t)size) {
    free(buffer);
    return NULL;
  }
  return buffer;
}

// Image serialization round-trips symbol mode by name and emits the colour
// and rotation state it used to drop.
static void test_image_serialize(void) {
  struct image image = { 0 };
  image_init(&image);
  image.symbol_name = string_copy("star.fill");
  image.symbol_mode = IMAGE_SYMBOL_MODE_DRAW;
  image.symbol_color = 0xff00ff00;
  image.has_symbol_color = true;
  image.rotation = 45.f;

  FILE* stream = tmpfile();
  expect(stream != NULL, "tmpfile opens");
  if (stream) {
    image_serialize(&image, "", stream);
    char* buffer = read_stream_contents(stream);
    expect(buffer != NULL, "serialize buffer alloc");
    if (buffer) {
      expect(strstr(buffer, "\"symbol_name\"") == NULL,
             "symbol name not serialized (path carries it)");
      expect(strstr(buffer, "\"symbol_mode\": \"draw\"") != NULL,
             "symbol mode serialized by name");
      expect(strstr(buffer, "\"symbol_color\": \"0xff00ff00\"") != NULL,
             "symbol color serialized");
      expect(strstr(buffer, "\"rotation\": 45.0") != NULL,
             "rotation serialized");
      free(buffer);
    }
    fclose(stream);
  }

  struct image parsed = { 0 };
  image_init(&parsed);
  // get_token reads one past the terminator, so keep the double-null layout
  // production message buffers have.
  char mode_message[8] = "draw";
  struct token mode_property = { PROPERTY_SYMBOL_MODE,
                                 strlen(PROPERTY_SYMBOL_MODE) };
  image_parse_sub_domain(&parsed, stderr, mode_property, mode_message);
  expect(parsed.symbol_mode == IMAGE_SYMBOL_MODE_DRAW,
         "serialized mode name parses back");

  char invalid_mode_message[8] = "bogus";
  struct token invalid_mode_property = { PROPERTY_SYMBOL_MODE,
                                         strlen(PROPERTY_SYMBOL_MODE) };
  image_parse_sub_domain(&parsed, stderr, invalid_mode_property,
                         invalid_mode_message);
  expect(parsed.symbol_mode == IMAGE_SYMBOL_MODE_DRAW,
         "unknown mode keeps the old value");

  char color_message[16] = "0xff00ff00";
  struct token color_property = { PROPERTY_SYMBOL_COLOR,
                                  strlen(PROPERTY_SYMBOL_COLOR) };
  image_parse_sub_domain(&parsed, stderr, color_property, color_message);
  expect(parsed.has_symbol_color && parsed.symbol_color == 0xff00ff00,
         "serialized symbol colour parses back");

  char rotation_message[8] = "45";
  struct token rotation_property = { PROPERTY_ROTATION,
                                     strlen(PROPERTY_ROTATION) };
  image_parse_sub_domain(&parsed, stderr, rotation_property,
                         rotation_message);
  expect(parsed.rotation == 45.f, "serialized rotation parses back");
  image_destroy(&parsed);
  image_destroy(&image);
}

// Media artwork draws through image->link, a borrowed pointer to
// g_bar_manager.current_artwork: text_copy must keep it, or clones stay blank.
static void test_copy_keeps_image_link(void) {
  struct image artwork = { 0 };
  image_init(&artwork);

  struct text source = { 0 };
  struct text target = { 0 };
  text_init(&source);
  text_init(&target);
  text_destroy(&target);

  source.background.image.link = &artwork;
  text_copy(&target, &source);
  expect(target.background.image.link == &artwork,
         "text_copy keeps the borrowed image link");

  text_destroy(&source);
  text_destroy(&target);
  image_destroy(&artwork);
}

// max_chars truncates the raw string, so it cannot work with markup escapes;
// the combination is rejected at parse time instead of silently ignored.
static void test_max_chars_markup_conflict(void) {
  struct text text = { 0 };
  text_init(&text);

  char markup_message[8] = "true";
  struct token markup_property = { PROPERTY_MARKUP, strlen(PROPERTY_MARKUP) };
  expect(text_parse_sub_domain(&text, stderr, markup_property, markup_message),
         "markup enables");

  char max_chars_message[8] = "5";
  struct token max_chars_property = { PROPERTY_MAX_CHARS,
                                      strlen(PROPERTY_MAX_CHARS) };
  expect(!text_parse_sub_domain(&text, stderr, max_chars_property,
                                max_chars_message),
         "max_chars rejected while markup is on");
  expect(text.max_chars == 0, "max_chars unchanged after rejection");
  text_destroy(&text);

  struct text reverse = { 0 };
  text_init(&reverse);
  char reverse_max_chars[8] = "5";
  expect(text_parse_sub_domain(&reverse, stderr, max_chars_property,
                               reverse_max_chars),
         "max_chars enables without markup");
  char reverse_markup[8] = "true";
  expect(!text_parse_sub_domain(&reverse, stderr, markup_property,
                                reverse_markup),
         "markup rejected while max_chars is on");
  expect(!reverse.markup, "markup stays off after rejection");
  text_destroy(&reverse);
}

// A zero slider width makes a drag divide by zero, and casting the inf/NaN
// result to uint32_t is undefined: the setter rejects it, setup clamps it,
// and the lookup stays defined even if a width of zero slips through.
static void test_slider_width_guard(void) {
  struct slider slider = { 0 };
  slider_init(&slider);
  expect(slider_get_length(&slider) == 100, "slider_init keeps its default width");

  char width_message[8] = "0";
  struct token width_property = { PROPERTY_WIDTH, strlen(PROPERTY_WIDTH) };
  slider_parse_sub_domain(&slider, stderr, width_property, width_message);
  expect(slider_get_length(&slider) == 100, "zero width rejected by setter");

  char negative_width[8] = "-5";
  slider_parse_sub_domain(&slider, stderr, width_property, negative_width);
  expect(slider_get_length(&slider) == 100,
         "negative width rejected, not wrapped");

  slider_setup(&slider, 0);
  expect(slider_get_length(&slider) == 1, "setup clamps zero width");

  slider.background.bounds.size.width = 0;
  expect(slider_get_percentage_for_point(&slider, CGPointMake(50, 0)) == 0,
         "zero-width drag lookup is defined");

  slider_destroy(&slider);
}

// The marker END angle must be the drawn arc endpoint: default start_angle
// 270 with a quarter span lands right-middle clockwise, left-middle counter.
static void test_ring_arc_angle(void) {
  struct ring ring = { 0 };
  ring.start_angle = 270.f;

  ring.clockwise = true;
  float clockwise_end = ring_arc_angle(&ring, 0.25f);
  expect(fabsf(cosf(clockwise_end) - 1.f) < 1e-4f
         && fabsf(sinf(clockwise_end)) < 1e-4f,
         "clockwise quarter arc ends at right");

  ring.clockwise = false;
  float counterclockwise_end = ring_arc_angle(&ring, 0.25f);
  expect(fabsf(cosf(counterclockwise_end) + 1.f) < 1e-4f
         && fabsf(sinf(counterclockwise_end)) < 1e-4f,
         "counterclockwise quarter arc ends at left");

  // 270 degrees plus 65536 whole turns, exactly representable as a float.
  ring.start_angle = 23593230.f;
  ring.clockwise = true;
  float huge_clockwise_end = ring_arc_angle(&ring, 0.25f);
  expect(fabsf(cosf(huge_clockwise_end) - 1.f) < 1e-4f
         && fabsf(sinf(huge_clockwise_end)) < 1e-4f,
         "huge clockwise quarter arc ends at right");

  ring.clockwise = false;
  float huge_counterclockwise_end = ring_arc_angle(&ring, 0.25f);
  expect(fabsf(cosf(huge_counterclockwise_end) + 1.f) < 1e-4f
         && fabsf(sinf(huge_counterclockwise_end)) < 1e-4f,
         "huge counterclockwise quarter arc ends at left");
}

// Markup rendering skips the invalid UTF-8 byte, so the two spaces after it
// are the rendered leading spaces and must count like plain "  AB".
static void test_markup_leading_spaces_after_invalid_utf8(void) {
  struct text plain = { 0 };
  text_init(&plain);
  text_set_string(&plain, string_copy("  AB"), true);

  struct text markup = { 0 };
  text_init(&markup);
  markup.markup = true;
  text_set_string(&markup,
                  string_copy("\x1b[38;2;255;0;0m\xff  AB"), true);

  expect(fabs((double)markup.width - (double)plain.width) < 1.0,
         "markup leading spaces after skipped byte count");
  text_destroy(&plain);
  text_destroy(&markup);
}

// An empty image load destroys an existing image/link and must report the
// refresh without running the success tail that would resurrect a path.
static void test_image_empty_load_clears(void) {
  struct image image = { 0 };
  struct image artwork = { 0 };
  image_init(&image);
  image_init(&artwork);

  CGImageRef pixel = test_pixel();
  image_set_image(&image, pixel, (CGRect){{0, 0}, {10, 20}}, true);
  image.link = &artwork;

  expect(image_load(&image, string_copy(""), stderr),
         "empty load after image reports refresh");
  expect(image.image_ref == NULL && image.link == NULL && image.path == NULL,
         "empty load clears image, link and path");
  expect(!image.enabled && CGSizeEqualToSize(image.size, CGSizeZero)
         && CGRectEqualToRect(image.bounds, CGRectZero)
         && CGSizeEqualToSize(image_get_size(&image), CGSizeZero),
         "empty load clears enabled state and size");

  CGImageRef pixel2 = test_pixel();
  image_set_image(&image, pixel2, (CGRect){{0, 0}, {10, 20}}, true);
  image_destroy(&image);
  expect(!image.enabled && CGSizeEqualToSize(image.size, CGSizeZero)
         && CGRectEqualToRect(image.bounds, CGRectZero)
         && CGSizeEqualToSize(image_get_size(&image), CGSizeZero),
         "image_destroy clears enabled state and size");
  image_destroy(&artwork);
}

static void test_badge_padding_saturation(void) {
  struct badge badge = { 0 };
  badge_init(&badge);
  badge_set_value(&badge, string_copy("A"));
  badge.background.enabled = true;
  badge.background.padding_left = 2147483647;
  badge.background.padding_right = 2147483647;
  badge_calculate_bounds(&badge, CGRectMake(0, 0, 10, 10));
  expect((uint32_t)badge.background.bounds.size.width == UINT32_MAX,
         "badge padding total saturates at UINT32_MAX");
  badge_destroy(&badge);
}

static void test_ring_line_width_parse(void) {
  struct ring ring = { 0 };
  ring_init(&ring);
  struct token property = { PROPERTY_LINE_WIDTH, strlen(PROPERTY_LINE_WIDTH) };

  char nan_message[8] = "nan";
  expect(!ring_parse_sub_domain(&ring, stderr, property, nan_message),
         "nan line_width rejected");
  expect(ring.line_width == 2.f, "nan line_width leaves value unchanged");

  char inf_message[8] = "inf";
  expect(!ring_parse_sub_domain(&ring, stderr, property, inf_message),
         "inf line_width rejected");
  expect(ring.line_width == 2.f, "inf line_width leaves value unchanged");

  char wide_message[8] = "30";
  ring_parse_sub_domain(&ring, stderr, property, wide_message);
  expect(ring.line_width == 30.f,
         "line_width above width stored raw, clamped only at render");

  struct token width_property = { (char*)PROPERTY_WIDTH,
                                  strlen(PROPERTY_WIDTH) };
  char width_message[8] = "100";
  ring_parse_sub_domain(&ring, stderr, width_property, width_message);
  expect(ring.width == 100 && ring.line_width == 30.f,
         "growing width preserves stored line_width");
  ring_destroy(&ring);
}

static void test_slider_knob_font_refresh(void) {
  struct slider slider = { 0 };
  slider_init(&slider);
  text_set_string(&slider.knob, string_copy("AB"), true);
  float old_height = slider.knob.bounds.size.height;
  expect(old_height > 0.f, "knob has bounds before font change");

  font_set_size(&slider.knob.font, 28.f);
  slider.percentage = 50;
  slider_calculate_bounds(&slider, 0, 0);
  expect(slider.knob.bounds.size.height > old_height,
         "knob font change refreshes bounds height");
  expect(fabs((double)slider.knob.bounds.origin.x
              - (50.0 - (double)slider.knob.bounds.size.width / 2.0)) < 1.5,
         "knob offset uses refreshed width at 50 percent");
  slider_destroy(&slider);
}

static void test_text_copy_scalars(void) {
  struct text source = { 0 };
  struct text target = { 0 };
  text_init(&source);
  text_init(&target);
  text_set_string(&source, string_copy("ABC"), true);
  source.drawing = false;
  source.highlight = true;
  source.has_const_width = true;
  source.custom_width = 123;
  source.x_offset = 7;
  source.y_offset = -3;
  source.padding_left = 4;
  source.padding_right = 5;
  source.max_chars = 9;
  source.align = SLOT_RIGHT;
  source.scroll_duration = 77;
  source.scroll = 12.5f;
  color_set_hex(&source.color, 0x11223344);
  color_set_hex(&source.highlight_color, 0x55667788);
  source.shadow.enabled = true;
  color_set_hex(&source.shadow.color, 0x99aabbcc);

  text_destroy(&target);
  text_copy(&target, &source);
  expect(!target.drawing && target.highlight && target.has_const_width
         && target.custom_width == 123 && target.x_offset == 7
         && target.y_offset == -3 && target.padding_left == 4
         && target.padding_right == 5 && target.max_chars == 9
         && target.align == SLOT_RIGHT && target.scroll_duration == 77
         && target.scroll == 12.5f && target.color.hex == 0x11223344
         && target.highlight_color.hex == 0x55667788
         && target.shadow.enabled && target.shadow.color.hex == 0x99aabbcc,
         "text_copy carries scalar state");
  text_destroy(&source);
  text_destroy(&target);
}

static void test_serialize_font_state(void) {
  struct text text = { 0 };
  text_init(&text);
  text.max_chars = 5;
  text.font.features = string_copy("kern:1");
  text.font.typographical_width = true;

  FILE* stream = tmpfile();
  expect(stream != NULL, "text serialize tmpfile opens");
  if (stream) {
    text_serialize(&text, "", stream);
    char* output = read_stream_contents(stream);
    expect(output != NULL, "text serialize read back");
    if (output) {
      expect(strstr(output, "\"max_chars\": 5") != NULL,
             "text serialize emits max_chars");
      expect(strstr(output, "\"font_features\": \"kern:1\"") != NULL,
             "text serialize emits font features");
      expect(strstr(output, "\"font_typographical_width\": \"on\"") != NULL,
             "text serialize emits typographical width");
      free(output);
    }
    fclose(stream);
  }
  text_destroy(&text);

  struct badge badge = { 0 };
  badge_init(&badge);
  badge.font.features = string_copy("liga:1");
  badge.font.typographical_width = true;

  stream = tmpfile();
  expect(stream != NULL, "badge serialize tmpfile opens");
  if (stream) {
    badge_serialize(&badge, "", stream);
    char* output = read_stream_contents(stream);
    expect(output != NULL, "badge serialize read back");
    if (output) {
      expect(strstr(output, "\"font_features\": \"liga:1\"") != NULL,
             "badge serialize emits font features");
      expect(strstr(output, "\"font_typographical_width\": \"on\"") != NULL,
             "badge serialize emits typographical width");
      free(output);
    }
    fclose(stream);
  }
  badge_destroy(&badge);
}

static void expect_token_int64(const char* text, bool ok, int64_t expected) {
  struct token token = { (char*)text, strlen(text) };
  int64_t out = 0;
  bool result = token_to_int64(token, &out);
  expect(result == ok, "token_to_int64 validity");
  if (ok && result) expect(out == expected, "token_to_int64 value");
}

static void test_token_to_int64(void) {
  expect_token_int64("", false, 0);
  expect_token_int64("12x", false, 0);
  expect_token_int64("08", false, 0);
  expect_token_int64("010", true, 8);
  expect_token_int64("0x10", true, 16);
  expect_token_int64("0Xff", true, 255);
  expect_token_int64("-9223372036854775808", true, INT64_MIN);
  expect_token_int64("9223372036854775807", true, INT64_MAX);
  expect_token_int64("9223372036854775808", false, 0);
  expect_token_int64("-9223372036854775809", false, 0);
  expect_token_int64("+", false, 0);
  expect_token_int64("4294967296", true, 4294967296LL);
}

static void test_clamp_corner_radius_fractional(void) {
  expect(clamp_corner_radius(1.5, (CGSize){10, 3}) == 1.5,
         "fractional corner radius keeps its half when clamped to size");
  expect(clamp_corner_radius(-1, (CGSize){10, 10}) == 0,
         "negative corner radius clamps to zero");
}

static void test_custom_events_limit(void) {
  struct custom_events events;
  custom_events_init(&events);
  expect(events.count == 19, "built-in event count");
  for (int i = 0; events.count < 64; i++) {
    char* name = malloc(32);
    snprintf(name, 32, "test_event_%d", i);
    expect(custom_events_append(&events, name, NULL),
           "event append below limit");
  }
  expect(!custom_events_append(&events, string_copy("overflow_event"), NULL),
         "event append rejected at 64");
  expect(custom_events_append(&events, string_copy("test_event_0"), NULL),
         "duplicate event append is harmless");
  expect(events.count == 64, "event count stays at 64");
  custom_events_destroy(&events);
}

static void test_graph_rtl_override(void) {
  struct graph graph = { 0 };
  graph_init(&graph);
  graph.rtl = true;
  char off_msg[] = "off";
  char on_msg[] = "on";
  char auto_msg[] = "auto";
  struct token property = { PROPERTY_RTL, strlen(PROPERTY_RTL) };
  expect(graph_parse_sub_domain(&graph, NULL, property, off_msg),
         "graph rtl off parses");
  expect(graph.rtl_override == GRAPH_RTL_OFF, "graph rtl off overrides auto");
  expect(graph_parse_sub_domain(&graph, NULL, property, on_msg),
         "graph rtl on parses");
  expect(graph.rtl_override == GRAPH_RTL_ON, "graph rtl on overrides auto");
  expect(graph_parse_sub_domain(&graph, NULL, property, auto_msg),
         "graph rtl auto parses");
  expect(graph.rtl_override == GRAPH_RTL_AUTO, "graph rtl auto restores placement");
}

static void test_image_corner_radius_parse(void) {
  struct image image = { 0 };
  image_init(&image);
  struct token property = { (char*)PROPERTY_CORNER_RADIUS,
                            strlen(PROPERTY_CORNER_RADIUS) };

  char negative[8] = "-5";
  image_parse_sub_domain(&image, stderr, property, negative);
  expect(image.corner_radius == 0, "negative corner radius clamps to zero");

  char normal[8] = "12";
  image_parse_sub_domain(&image, stderr, property, normal);
  expect(image.corner_radius == 12, "corner radius parses");
  image_destroy(&image);
}

static void test_slider_background_mirror_twice(void) {
  struct slider slider = { 0 };
  slider_init(&slider);
  background_get_clip(&slider.foreground, 1);

  CGImageRef pixel = test_pixel();
  image_set_image(&slider.foreground.image, pixel,
                  (CGRect){{0, 0}, {1, 1}}, true);

  char property_text[] = "background.height";
  struct token property = { property_text, strlen(property_text) };
  char message[8] = "33";
  expect(slider_parse_sub_domain(&slider, stderr, property, message),
         "first slider background parse");
  slider_calculate_bounds(&slider, 0, 0);
  expect(slider.foreground.configured_height == 33
         && slider.foreground.clips != NULL
         && slider.foreground.image.image_ref != NULL,
         "height sync preserves foreground clips and image");
  char message2[8] = "44";
  expect(slider_parse_sub_domain(&slider, stderr, property, message2),
         "second slider background parse");
  slider_calculate_bounds(&slider, 0, 0);
  expect(slider.foreground.configured_height == 44
         && slider.foreground.clips != NULL
         && slider.foreground.image.image_ref != NULL,
         "second height sync preserves foreground clips and image");
  slider_destroy(&slider);
}

static void test_badge_string_shows(void) {
  struct badge badge = { 0 };
  badge_init(&badge);
  expect(!badge.drawing, "fresh badge starts hidden");

  char message[4] = "X";
  struct token property = { (char*)PROPERTY_STRING, strlen(PROPERTY_STRING) };
  badge_parse_sub_domain(&badge, stderr, property, message);
  expect(badge.drawing && badge.string && strcmp(badge.string, "X") == 0,
         "badge.string shows the badge");
  badge_destroy(&badge);
}

static void test_slider_background_animated_mirror(void) {
  struct slider slider = { 0 };
  slider_init(&slider);

  char property_text[] = "background.height";
  struct token property = { property_text, strlen(property_text) };
  char message[8] = "44";
  g_bar_manager.animator.duration = 100;
  slider_parse_sub_domain(&slider, stderr, property, message);
  g_bar_manager.animator.duration = 0;
  expect(slider.background.configured_height != 44
         && slider.foreground.configured_height != 44,
         "animated background height is scheduled, not yet applied");

  // Simulate the animator applying the final frame.
  animator_cancel(&g_bar_manager.animator, &slider.background,
                  (animator_function*)background_set_height);
  slider_calculate_bounds(&slider, 0, 0);
  expect(slider.background.configured_height == 44
         && slider.foreground.configured_height == 44,
         "animated background height converges foreground at layout");
  slider_destroy(&slider);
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

  /* Run colour attributes, built directly by text_markup.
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
    expect(CFAttributedStringGetLength(red_attr) == 8, "red markup length");
    expect_explicit_rgb(red_attr, 0, 1, 0, 0, "red run colour");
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
    expect(CFAttributedStringGetLength(persist_attr) == 3, "persist markup length");
    expect_explicit_rgb(persist_attr, 1, 1, 0, 0, "run after ESC[1m is still red");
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
    expect(CFAttributedStringGetLength(combined_attr) == 1, "combined markup length");
    expect_explicit_rgb(combined_attr, 0, 1, 0, 0, "combined run is red");
    CFRelease(combined_attr);
  }

  CFAttributedStringRef bold_first_attr =
    markup_attr_string("\x1b[1;38;2;255;0;0mZ");
  expect(bold_first_attr != NULL, "bold-first attributed string built");
  if (bold_first_attr) {
    expect(CFAttributedStringGetLength(bold_first_attr) == 1, "bold-first markup length");
    expect_explicit_rgb(bold_first_attr, 0, 1, 0, 0, "bold-first run is red");
    CFRelease(bold_first_attr);
  }

  /* Truecolour components above 255 clamp to 255, never wrap. */
  CFAttributedStringRef clamp_attr =
    markup_attr_string("\x1b[38;2;300;0;0mC");
  expect(clamp_attr != NULL, "clamp attributed string built");
  if (clamp_attr) {
    expect(CFAttributedStringGetLength(clamp_attr) == 1, "clamp markup length");
    expect_explicit_rgb(clamp_attr, 0, 1, 0, 0, "300 clamps to 255");
    CFRelease(clamp_attr);
  }

  /* All truecolour channels above 255 clamp to 255. */
  CFAttributedStringRef clamp_all_attr =
    markup_attr_string("\x1b[38;2;300;400;500mW");
  expect(clamp_all_attr != NULL, "clamp-all attributed string built");
  if (clamp_all_attr) {
    expect_explicit_rgb(clamp_all_attr, 0, 1, 1, 1,
                        "300/400/500 all clamp to 255");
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
    expect(CFAttributedStringGetLength(many_runs_attr) == 130, "many-runs length");
    expect_explicit_rgb(many_runs_attr, 129, 0, 1, 0,
                        "run 129 is green not frozen at cap");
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
    expect(CFAttributedStringGetLength(bg_attr) == 2, "background-skip markup length");
    expect_explicit_rgb(bg_attr, 1, 1, 0, 0, "run after ESC[48;2m is still red");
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
  test_font_typographical_width();
  test_image_serialize();
  test_copy_keeps_image_link();
  test_max_chars_markup_conflict();
  test_slider_width_guard();
  test_ring_arc_angle();
  test_markup_leading_spaces_after_invalid_utf8();
  test_image_empty_load_clears();
  test_badge_padding_saturation();
  test_badge_string_shows();
  test_ring_line_width_parse();
  test_slider_knob_font_refresh();
  test_text_copy_scalars();
  test_serialize_font_state();
  test_token_to_int64();
  test_clamp_corner_radius_fractional();
  test_custom_events_limit();
  test_graph_rtl_override();
  test_image_corner_radius_parse();
  test_slider_background_mirror_twice();
  test_slider_background_animated_mirror();

  printf("plain=%.2f markup=%.2f %s\n", plain_width, markup_width,
         failures ? "FAIL" : "PASS markup");
  text_destroy(&plain);
  text_destroy(&markup);
  return failures ? 1 : 0;
}
