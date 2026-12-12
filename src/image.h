#pragma once
#include "shadow.h"
#include "misc/defines.h"
#include "symbol.h"

extern CGImageRef workspace_icon_for_app(char* app);

struct image {
  bool enabled;

  float scale;
  float rotation;
  CGSize size;
  CGRect bounds;

  char* path;

  // SF Symbols variable rendering
  char* symbol_name;
  double symbol_percentage;
  int symbol_mode;
  uint32_t symbol_color;
  bool has_symbol_color;

  CGImageRef image_ref;
  CFDataRef data_ref;

  struct shadow shadow;

  struct color border_color;
  float border_width;
  uint32_t corner_radius;

  int padding_left;
  int padding_right;
  int y_offset;

  struct image* link;
};

void image_init(struct image* image);
bool image_set_enabled(struct image* image, bool enabled);
// Copies only the image reference; dest must already be destroyed/cleared
// and path/symbol state is invisible here. See image_copy_state.
void image_copy(struct image* image, CGImageRef source);
// Deep-copies the state image_copy cannot see from a bare CGImageRef: path,
// symbol_name, the borrowed link, and data_ref recomputed from the copied
// image_ref. Takes ownership of the destination's previous
// path/symbol_name/data_ref, so call it after image_copy on a cleared
// destination. background_copy already does this; callers of background_copy
// need nothing more. Scalars (symbol mode/percentage/colour, rotation, bounds)
// come from the struct assignment background_copy does.
void image_copy_state(struct image* image, struct image* source);
bool image_set_image(struct image* image, CGImageRef new_image_ref, CGRect bounds, bool forced);
bool image_load(struct image* image, char* path, FILE* rsp);
bool image_set_scale(struct image* image, float scale);
bool image_set_rotation(struct image* image, float rotation);

CGSize image_get_size(struct image* image);
void image_calculate_bounds(struct image* image, uint32_t x, uint32_t y);
void image_draw(struct image* image, CGContextRef context);
void image_clear_pointers(struct image* image);
void image_destroy(struct image* image);

void image_serialize(struct image* image, char* indent, FILE* rsp);
bool image_parse_sub_domain(struct image* image, FILE* rsp, struct token property, char* message);
