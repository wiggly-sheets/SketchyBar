#include "slider.h"
#include "bar_manager.h"
#include "animation.h"

static bool slider_set_width(struct slider* slider, uint32_t width) {
  // The drag position is divided by this width; zero is never valid. The cap
  // keeps the signed bar-item length sum from wrapping.
  if (width == 0 || width > SLIDER_WIDTH_MAX) return false;
  if (width == slider->background.bounds.size.width) return false;
  slider->background.bounds.size.width = width;
  return true;
}

static bool slider_set_foreground_color(struct slider* slider, uint32_t color) {
  if (slider->foreground_color == color) return false;
  slider->foreground_color = color;
  return background_set_color(&slider->foreground, color);
}

static bool slider_set_percentage(struct slider* slider, uint32_t percentage) {
  if (percentage == slider->percentage) return false;
  slider->percentage = max(min(percentage, 100), 0);
  return true;
}

uint32_t slider_get_percentage_for_point(struct slider* slider, CGPoint point) {
  float width = slider->background.bounds.size.width;
  // A zero width makes this inf/NaN, and casting that to uint32_t is
  // undefined; there is no meaningful percentage without a width.
  if (width <= 0.f) return 0;
  float delta = point.x - slider->background.bounds.origin.x;
  if (delta < 0) delta = 0;
  float percentage = delta / width * 100.f + 0.5f;
  if (!(percentage > 0.f)) return 0;
  return percentage >= 100.f ? 100 : (uint32_t)percentage;
}

void slider_cancel_drag(struct slider* slider) {
  slider->is_dragged = false;
}

bool slider_handle_drag(struct slider* slider, CGPoint point) {
  uint32_t percentage = slider_get_percentage_for_point(slider, point);
  slider->is_dragged = true;
  return slider_set_percentage(slider, percentage);
}

void slider_init(struct slider* slider) {
  slider->percentage = 0;
  slider->is_dragged = false;

  slider->foreground_color = 0xff0000ff;
  text_init(&slider->knob);
  background_init(&slider->background);
  background_init(&slider->foreground);
  // After background_init: it zeroes the bounds this default lives in.
  slider->background.bounds.size.width = 100;
  background_set_color(&slider->background, 0xff000000);
  background_set_color(&slider->foreground, slider->foreground_color);
}

// Precondition: dest must already be destroyed/cleared (see bar_item_inherit_from_item); slider_copy does not free dest contents, matching text_copy/badge_copy.
void slider_copy(struct slider* slider, struct slider* source) {
  if (slider == source) return;
  *slider = *source;
  slider_clear_pointers(slider);
  background_copy(&slider->background, &source->background);
  background_copy(&slider->foreground, &source->foreground);
  text_copy(&slider->knob, &source->knob);
}

void slider_clear_pointers(struct slider* slider) {
  background_clear_pointers(&slider->background);
  background_clear_pointers(&slider->foreground);
  text_clear_pointers(&slider->knob);
}

void slider_setup(struct slider* slider, uint32_t width) {
  // The add-message path already rejects zero; clamp any other caller so a
  // drag can never divide by zero and the length stays within the cap.
  slider->background.bounds.size.width = width == 0 ? 1
                                         : width > SLIDER_WIDTH_MAX ? SLIDER_WIDTH_MAX : width;
  background_set_enabled(&slider->background, true);
  background_set_enabled(&slider->foreground, true);
}

uint32_t slider_get_length(struct slider* slider) {
  return slider->background.bounds.size.width;
}

static void slider_sync_foreground_scalars(struct slider* slider) {
  // Derive foreground scalars from the background every layout so animated
  // background changes (which return false at parse time) still converge.
  // Colour, clips, image and derived bounds stay foreground-owned.
  struct background* background = &slider->background;
  struct background* foreground = &slider->foreground;
  foreground->enabled = background->enabled;
  foreground->clip = background->clip;
  foreground->overrides_height = background->overrides_height;
  foreground->configured_height = background->configured_height;
  foreground->padding_left = background->padding_left;
  foreground->padding_right = background->padding_right;
  foreground->x_offset = background->x_offset;
  foreground->y_offset = background->y_offset;
  foreground->border_width = background->border_width;
  foreground->corner_radius = background->corner_radius;
  foreground->shadow = background->shadow;
  foreground->border_color = background->border_color;
  foreground->gradient_enabled = background->gradient_enabled;
  foreground->gradient_angle = background->gradient_angle;
  foreground->gradient_color_1 = background->gradient_color_1;
  foreground->gradient_color_2 = background->gradient_color_2;
  foreground->image.enabled = background->image.enabled;
  foreground->image.rotation = background->image.rotation;
  foreground->image.corner_radius = background->image.corner_radius;
  foreground->image.border_width = background->image.border_width;
  foreground->image.border_color = background->image.border_color;
  foreground->image.padding_left = background->image.padding_left;
  foreground->image.padding_right = background->image.padding_right;
  foreground->image.y_offset = background->image.y_offset;
  foreground->image.shadow = background->image.shadow;
  image_set_scale(&foreground->image, background->image.scale);
}

void slider_calculate_bounds(struct slider* slider, uint32_t x, uint32_t y) {
  slider_sync_foreground_scalars(slider);
  if (slider->knob.font.font_changed && slider->knob.string)
    text_set_string(&slider->knob, slider->knob.string, true);

  background_calculate_bounds(&slider->background,
                              x,
                              y,
                              slider->background.bounds.size.width,
                              slider->background.bounds.size.height);

  background_calculate_bounds(&slider->foreground,
                              x,
                              y,
                              slider->background.bounds.size.width
                              * ((float)slider->percentage)/100.f,
                              slider->background.bounds.size.height);

  int32_t raw_offset = ((float)slider->percentage)/100.f
                        * slider->background.bounds.size.width
                        - slider->knob.bounds.size.width / 2.;

  uint32_t knob_offset = max(min(raw_offset,
                                 slider->background.bounds.size.width
                                 - (slider->knob.bounds.size.width + 1.f)), 0.f);

  text_calculate_bounds(&slider->knob, x + knob_offset, y);
}

void slider_draw(struct slider* slider, CGContextRef context) {
  background_draw(&slider->background, context);
  background_draw(&slider->foreground, context);
  text_draw(&slider->knob, context);
  if (slider->knob.drawing) badge_draw(&slider->knob.badge, context);
}

void slider_destroy(struct slider* slider) {
  background_destroy(&slider->background);
  background_destroy(&slider->foreground);
  text_destroy(&slider->knob);
  slider_clear_pointers(slider);
}

void slider_serialize(struct slider* slider, char* indent, FILE* rsp) {
  fprintf(rsp, "%s\"highlight_color\": \"0x%x\",\n"
               "%s\"percentage\": \"%d\",\n"
               "%s\"width\": \"%d\",\n",
               indent, slider->foreground_color,
               indent, slider->percentage,
               indent, (int)slider->background.bounds.size.width);

  char* deeper_indent = indent_deeper(indent);

  fprintf(rsp, "%s\"background\": {\n", indent);
  background_serialize(&slider->background, deeper_indent, rsp, false);
  fprintf(rsp, "\n%s},\n", indent);

  fprintf(rsp, "%s\"knob\": {\n", indent);
  text_serialize(&slider->knob, deeper_indent, rsp);
  fprintf(rsp, "\n%s}", indent);
  free(deeper_indent);
}

static bool slider_subdomain_background(void* component, FILE* rsp, struct token property, char* message) {
  struct slider* slider = component;
  // Parse once into the background. Colour belongs there only: mirroring it
  // into the foreground would register colour animations a reset cannot
  // reliably cancel, and a set_color reset would re-enable a disabled
  // foreground. Non-colour state is mirrored into the foreground instead of
  // parsing (and decoding/responding) twice.
  const char* first_dot = memchr(property.text, '.', property.length);
  struct token first_segment = { property.text,
                                 first_dot ? (int)(first_dot - property.text)
                                           : (int)property.length };
  CGImageRef old_image_ref = slider->background.image.image_ref;
  struct image* old_link = slider->background.image.link;
  char* old_symbol_name = slider->background.image.symbol_name
                          ? string_copy(slider->background.image.symbol_name)
                          : NULL;
  bool changed = background_parse_sub_domain(&slider->background,
                                             rsp,
                                             property,
                                             message);

  bool symbol_unchanged = (!old_symbol_name && !slider->background.image.symbol_name)
                          || (old_symbol_name && slider->background.image.symbol_name
                              && strcmp(old_symbol_name,
                                        slider->background.image.symbol_name) == 0);
  bool identity_changed = slider->background.image.image_ref != old_image_ref
                          || slider->background.image.link != old_link
                          || !symbol_unchanged;
  free(old_symbol_name);

  if (changed && identity_changed && !token_equals(first_segment, PROPERTY_COLOR)) {
    struct color foreground_color = slider->foreground.color;
    background_destroy(&slider->foreground);
    background_copy(&slider->foreground, &slider->background);
    slider->foreground.color = foreground_color;
  }
  return changed;
}

bool slider_parse_sub_domain(struct slider* slider, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_PERCENTAGE)) {
    struct token token = get_token(&message);
    int64_t percentage;
    if (!token_to_int64(token, &percentage)) percentage = 0;
    if (percentage < 0) percentage = 0;
    if (percentage > 100) percentage = 100;
    if (!slider->is_dragged) {
      ANIMATE(slider_set_percentage,
              slider,
              slider->percentage,
              (uint32_t)percentage);
    }
  }
  else if (token_equals(property, PROPERTY_HIGHLIGHT_COLOR)) {
    struct token token = get_token(&message);
    ANIMATE_BYTES(slider_set_foreground_color,
                  slider,
                  slider->foreground_color,
                  token_to_uint32t(token)     );
  }
  else if (token_equals(property, PROPERTY_WIDTH)) {
    struct token token = get_token(&message);
    int64_t width;
    if (!token_to_int64(token, &width) || width <= 0) {
      respond(rsp, "[!] Slider: width must be positive\n");
    } else if (width > SLIDER_WIDTH_MAX) {
      respond(rsp, "[!] Slider: width must be at most %u\n", SLIDER_WIDTH_MAX);
    } else if (!slider->is_dragged) {
      ANIMATE(slider_set_width,
              slider,
              slider->background.bounds.size.width,
              (uint32_t)width                     );
    }
  }
  else if (token_equals(property, SUB_DOMAIN_KNOB)) {
    struct token dummy = { PROPERTY_STRING, strlen(PROPERTY_STRING)};
    needs_refresh = text_parse_sub_domain(&slider->knob,
                                          rsp,
                                          dummy,
                                          message        );
  }
  else {
    char* dot = memchr(property.text, '.', property.length);
    if (dot && dot != property.text + property.length - 1) {
      const struct subdomain_parser_entry subdomain_table[] = {
        { SUB_DOMAIN_BACKGROUND, slider_subdomain_background,                    slider },
        { SUB_DOMAIN_KNOB,       (subdomain_parser)text_parse_sub_domain,        &slider->knob },
      };
      bool result = false;
      if (dispatch_subdomain_parsers(rsp,
                                     property.text,
                                     message,
                                     subdomain_table,
                                     array_count(subdomain_table),
                                     &result)) {
        return result;
      }
      respond(rsp,
              "[!] Slider: Invalid subdomain '%.*s' \n",
              (int)(dot - property.text),
              property.text);
    }
    else {
      respond(rsp,
              "[!] Slider: Invalid property '%.*s'\n",
              (int)(dot ? dot - property.text : property.length),
              property.text);
    }
  }

  return needs_refresh;
}
