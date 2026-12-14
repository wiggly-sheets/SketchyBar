#pragma once
#include "shadow.h"
#include "misc/defines.h"
#include "symbol.h"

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
// Copies the full image state: scalars by struct assignment; owned
// pointers (path, symbol_name, image_ref, data_ref) are released then
// deepened so dest owns independent copies; link is borrowed and shared.
// data_ref is recomputed from the copied image_ref. background_copy
// already does this; callers of background_copy need nothing more.
void image_copy_state(struct image* image, struct image* source);
bool image_set_image(struct image* image, CGImageRef new_image_ref, CGRect bounds, bool forced);
bool image_load(struct image* image, char* path, FILE* rsp);
bool image_set_scale(struct image* image, float scale);

CGSize image_get_size(struct image* image);
void image_calculate_bounds(struct image* image, CGFloat x, CGFloat y);
void image_draw(struct image* image, CGContextRef context);
void image_clear_pointers(struct image* image);
void image_destroy(struct image* image);

void image_serialize(struct image* image, char* indent, FILE* rsp);
bool image_parse_sub_domain(struct image* image, FILE* rsp, struct token property, char* message);
