#include "slider.h"
#include "bar_manager.h"
#include "animation.h"

static bool slider_set_width(struct slider* slider, uint32_t width) {
  // The drag position is divided by this width; zero is never valid.
  if (width == 0) return false;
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
  uint32_t percentage = delta / width * 100.f + 0.5f;

  return min(percentage, 100);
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
  // drag can never divide by zero.
  slider->background.bounds.size.width = width > 0 ? width : 1;
  background_set_enabled(&slider->background, true);
  background_set_enabled(&slider->foreground, true);
}

uint32_t slider_get_length(struct slider* slider) {
  return slider->background.bounds.size.width;
}

void slider_calculate_bounds(struct slider* slider, uint32_t x, uint32_t y) {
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

struct slider_subdomain_context {
  struct slider* slider;
  bool needs_refresh;
};

static struct token slider_subdomain_token(const char* property) {
  return (struct token){ (char*)property, strlen(property) };
}

static bool slider_subdomain_background(FILE* rsp, const char* property, char* message, void* context) {
  struct slider_subdomain_context* subdomain_context = context;
  struct slider* slider = subdomain_context->slider;
  // Colour belongs to background only: parsing it into foreground would
  // register colour animations a reset cannot reliably cancel, and a
  // set_color reset would re-enable a disabled foreground. Skip it there.
  const char* first_dot = strchr(property, '.');
  struct token first_segment = { (char*)property,
                                 first_dot ? (int)(first_dot - property)
                                           : (int)strlen(property) };
  if (!token_equals(first_segment, PROPERTY_COLOR)) {
    // Each parse mutates '.' in its token buffer, so use a fresh copy.
    char* foreground_property = string_copy((char*)property);
    struct token foreground_token = { foreground_property, strlen(foreground_property) };
    background_parse_sub_domain(&slider->foreground,
                                rsp,
                                foreground_token,
                                message                 );
    free(foreground_property);
  }
  char* background_property = string_copy((char*)property);
  struct token background_token = { background_property, strlen(background_property) };
  subdomain_context->needs_refresh = background_parse_sub_domain(&slider->background,
                                                                 rsp,
                                                                 background_token,
                                                                 message                 );
  free(background_property);
  return true;
}

static bool slider_subdomain_knob(FILE* rsp, const char* property, char* message, void* context) {
  struct slider_subdomain_context* subdomain_context = context;
  subdomain_context->needs_refresh = text_parse_sub_domain(&subdomain_context->slider->knob,
                                                           rsp,
                                                           slider_subdomain_token(property),
                                                           message                 );
  return true;
}

bool slider_parse_sub_domain(struct slider* slider, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_PERCENTAGE)) {
    struct token token = get_token(&message);
    if (!slider->is_dragged) {
      ANIMATE(slider_set_percentage,
              slider,
              slider->percentage,
              token_to_uint32t(token));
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
    int width = token_to_int(token);
    if (width <= 0) {
      respond(rsp, "[!] Slider: width must be positive\n");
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
      struct slider_subdomain_context subdomain_context = { slider, false };
      const struct subdomain_entry subdomain_table[] = {
        { SUB_DOMAIN_BACKGROUND, slider_subdomain_background, &subdomain_context },
        { SUB_DOMAIN_KNOB,       slider_subdomain_knob,       &subdomain_context },
      };
      if (dispatch_subdomain(rsp,
                             property.text,
                             message,
                             subdomain_table,
                             array_count(subdomain_table))) {
        return subdomain_context.needs_refresh;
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
