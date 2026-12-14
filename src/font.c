#include "font.h"
#include "animation.h"
#include "bar_manager.h"

void font_register(char* font_path) {
  CFStringRef url_string = CFStringCreateWithCString(kCFAllocatorDefault,
                                                     font_path,
                                                     kCFStringEncodingUTF8);
  if (url_string) {
    CFURLRef url_ref = CFURLCreateWithString(kCFAllocatorDefault,
                                             url_string,
                                             NULL                );
    if (url_ref) {
      CTFontManagerRegisterFontsForURL(url_ref,
                                       kCTFontManagerScopeProcess,
                                       NULL                       );
      CFRelease(url_ref);
    }
    CFRelease(url_string);
  }
  free(font_path);
}

static bool font_parse_feature_pair(const char* feature, int* name_out, int* selector_out) {
  const char* colon = strchr(feature, ':');
  if (!colon) return false;

  struct token name_token = { (char*)feature, (uint32_t)(colon - feature) };
  struct token value_token = { (char*)colon + 1, strlen(colon + 1) };
  int64_t name;
  int64_t selector;
  if (!token_to_int64(name_token, &name) || !token_to_int64(value_token, &selector))
    return false;
  if (name < INT32_MIN || name > INT32_MAX || selector < INT32_MIN || selector > INT32_MAX)
    return false;
  *name_out = (int)name;
  *selector_out = (int)selector;
  return true;
}

static bool font_create_ctfont(struct font* font) {

  CFStringRef family_ref = font->family
                           ? CFStringCreateWithCString(NULL,
                                                       font->family,
                                                       kCFStringEncodingUTF8)
                           : NULL;
  if (!family_ref) {
    // Invalid UTF-8 (or missing) family: creation falls back to an ASCII
    // default instead of feeding NULL into the descriptor dictionaries.
    family_ref = CFStringCreateWithCString(NULL, "Helvetica",
                                           kCFStringEncodingUTF8);
  }

  CFStringRef style_ref = font->style
                          ? CFStringCreateWithCString(NULL,
                                                      font->style,
                                                      kCFStringEncodingUTF8)
                          : NULL;
  if (!style_ref) {
    style_ref = CFStringCreateWithCString(NULL, "Regular",
                                          kCFStringEncodingUTF8);
  }

  CFNumberRef size_ref = CFNumberCreate(NULL,
                                        kCFNumberFloat32Type,
                                        &font->size          );

  if (!family_ref || !style_ref || !size_ref) {
    if (family_ref) CFRelease(family_ref);
    if (style_ref) CFRelease(style_ref);
    if (size_ref) CFRelease(size_ref);
    return false;
  }

  const void *keys[] = { kCTFontFamilyNameAttribute,
                         kCTFontStyleNameAttribute,
                         kCTFontSizeAttribute       };

  const void *values[] = { family_ref, style_ref, size_ref };
  CFDictionaryRef attr = CFDictionaryCreate(NULL,
                                            keys,
                                            values,
                                            array_count(keys),
                                            &kCFTypeDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks);

  if (!attr) {
    CFRelease(size_ref);
    CFRelease(style_ref);
    CFRelease(family_ref);
    return false;
  }

  CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attr);

  if (!descriptor) {
    CFRelease(attr);
    CFRelease(size_ref);
    CFRelease(style_ref);
    CFRelease(family_ref);
    return false;
  }

  if (font->features) {
    char* features_copy = string_copy(font->features);
    if (!features_copy) {
      CFRelease(descriptor);
      CFRelease(attr);
      CFRelease(size_ref);
      CFRelease(style_ref);
      CFRelease(family_ref);
      return false;
    }

    char* feature = strtok(features_copy, ",");

    CFMutableArrayRef settings = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    if (!settings) {
      free(features_copy);
      CFRelease(descriptor);
      CFRelease(attr);
      CFRelease(size_ref);
      CFRelease(style_ref);
      CFRelease(family_ref);
      return false;
    }

    while (feature) {
      const void* setting_keys[2];
      const void* setting_values[2];
      CFTypeRef owned[2] = { NULL, NULL };

      int feature_name = 0;
      int feature_selector = 0;

      if (font_parse_feature_pair(feature, &feature_name, &feature_selector)) {
        CFNumberRef name = CFNumberCreate(NULL, kCFNumberIntType, &feature_name);
        CFNumberRef value = CFNumberCreate(NULL, kCFNumberIntType, &feature_selector);

        if (!name || !value) {
          if (name) CFRelease(name);
          if (value) CFRelease(value);
          feature = strtok(NULL, ",");
          continue;
        }

        setting_keys[0] = kCTFontFeatureTypeIdentifierKey;
        setting_keys[1] = kCTFontFeatureSelectorIdentifierKey;
        setting_values[0] = name;
        setting_values[1] = value;
        owned[0] = name;
        owned[1] = value;
      } else {
        // '+feat' or 'feat' to enable, '-feat' to disable
        int feature_value = 1;
        if (feature[0] == '+' || feature[0] == '-') {
          feature_value = feature[0] == '+' ? 1 : 0;
          feature++;
        }

        if (strlen(feature) != 4) {
          feature = strtok(NULL, ",");
          continue;
        }

        CFStringRef tag = CFStringCreateWithCString(NULL, feature, kCFStringEncodingUTF8);
        CFNumberRef value = CFNumberCreate(NULL, kCFNumberIntType, &feature_value);

        if (!tag || !value) {
          if (tag) CFRelease(tag);
          if (value) CFRelease(value);
          feature = strtok(NULL, ",");
          continue;
        }

        setting_keys[0] = kCTFontOpenTypeFeatureTag;
        setting_keys[1] = kCTFontOpenTypeFeatureValue;
        setting_values[0] = tag;
        setting_values[1] = value;
        owned[0] = tag;
        owned[1] = value;
      }

      CFDictionaryRef setting = CFDictionaryCreate(NULL,
                                                   setting_keys,
                                                   setting_values,
                                                   array_count(setting_keys),
                                                   &kCFTypeDictionaryKeyCallBacks,
                                                   &kCFTypeDictionaryValueCallBacks);

      if (!setting) {
        CFRelease(owned[0]);
        CFRelease(owned[1]);
        feature = strtok(NULL, ",");
        continue;
      }

      CFArrayAppendValue(settings, setting);

      CFRelease(setting);
      CFRelease(owned[0]);
      CFRelease(owned[1]);

      feature = strtok(NULL, ",");
    }

    if (CFArrayGetCount(settings) > 0) {
      const void* feature_keys[] = { kCTFontFeatureSettingsAttribute };
      const void* feature_values[] = { settings };

      CFDictionaryRef feature_attr = CFDictionaryCreate(NULL,
                                                        feature_keys,
                                                        feature_values,
                                                        array_count(feature_keys),
                                                        &kCFTypeDictionaryKeyCallBacks,
                                                        &kCFTypeDictionaryValueCallBacks);

      if (feature_attr) {
        CTFontDescriptorRef new_descriptor = CTFontDescriptorCreateCopyWithAttributes(descriptor, feature_attr);
        if (new_descriptor) {
          CFRelease(descriptor);
          descriptor = new_descriptor;
        }
        CFRelease(feature_attr);
      }
    }

    CFRelease(settings);
    free(features_copy);
  }

  CTFontRef new_font = CTFontCreateWithFontDescriptor(descriptor, 0.0, NULL);
  if (new_font) {
    if (font->ct_font) CFRelease(font->ct_font);
    font->ct_font = new_font;
  }

  CFRelease(descriptor);
  CFRelease(attr);
  CFRelease(size_ref);
  CFRelease(style_ref);
  CFRelease(family_ref);
  return new_font != NULL;
}

bool font_ensure_current(struct font* font) {
  if (!font->font_changed) return font->ct_font != NULL;
  if (font_create_ctfont(font)) font->font_changed = false;
  return font->ct_font != NULL;
}

void font_init(struct font* font) {
  // font_create_ctfont reads these, so they cannot rely on a zeroed caller.
  font->ct_font = NULL;
  font->font_changed = false;
  font->features = NULL;
  font->size = 14.f;
  font->style = string_copy("Bold");
  font->family = string_copy("Hack Nerd Font");
  font->typographical_width = false;
  font->font_changed = !font_create_ctfont(font);
}

static bool font_set_style(struct font* font, char* style, bool forced) {
  if (!style) return false;
  if (!forced && font->style && string_equals(font->style, style)) {
    free(style);
    return false;
  }
  if (font->style && style != font->style) free(font->style);
  font->style = style;
  font->font_changed = true;

  return true;
}

static bool font_set_family(struct font* font, char* family, bool forced) {
  if (!family) return false;
  if (!forced && font->family && string_equals(font->family, family)) {
    free(family);
    return false;
  }
  if (font->family) free(font->family);
  font->family = family;
  font->font_changed = true;

  return true;
}

bool font_set_size(struct font* font, float size) {
  if (!float_is_finite(size) || !(size > 0.f)) return false;
  if (font->size == size) return false;

  font->size = size;
  font->font_changed = true;

  return true;
}

static bool font_set_typographical_width(struct font* font, bool typographical_width) {
  if (font->typographical_width == typographical_width) return false;

  font->typographical_width = typographical_width;
  font->font_changed = true;

  return true;
}

void font_copy(struct font* dst, struct font* src) {
  if (dst == src) return;
  if (dst->ct_font) { CFRelease(dst->ct_font); dst->ct_font = NULL; }
  font_set_family(dst, string_copy(src->family), true);
  font_set_style(dst, string_copy(src->style), true);
  font_set_size(dst, src->size);
  font_set_typographical_width(dst, src->typographical_width);
  if (dst->features) {
    free(dst->features);
    dst->features = NULL;
  }
  if (src->features) {
    dst->features = string_copy(src->features);
    dst->font_changed = true;
  }
}

static bool font_set_features(struct font* font, char* features) {
  if (!features) return false;
  if (font->features && string_equals(font->features, features)) {
    free(features);
    return false;
  }
  if (font->features) free(font->features);
  font->features = features;
  font->font_changed = true;

  return true;
}

bool font_set(struct font* font, char* font_string, bool forced) {
  if (!font_string) return false;

  float size = 10.0f;
  char font_properties[2][255] = { {}, {} };
  sscanf(font_string,
         "%254[^:]:%254[^:]:%f",
         font_properties[0],
         font_properties[1],
         &size                  );

  free(font_string);

  bool change = font_set_family(font, string_copy(font_properties[0]), forced);
  change |= font_set_style(font, string_copy(font_properties[1]), forced);
  change |= font_set_size(font, size);

  return change;
}

void font_clear_pointers(struct font* font) {
  font->ct_font = NULL;
  font->family = NULL;
  font->style = NULL;
  font->features = NULL;
}

void font_destroy(struct font* font) {
  if (font->style) free(font->style);
  if (font->family) free(font->family);
  if (font->features) free(font->features);
  if (font->ct_font) CFRelease(font->ct_font);
  font_clear_pointers(font);
}

bool font_parse_sub_domain(struct font* font, FILE* rsp, struct token property, char* message) {
  bool needs_refresh = false;
  if (token_equals(property, PROPERTY_FONT_SIZE)) {
    struct token token = get_token(&message);
    ANIMATE_FLOAT(font_set_size,
                  font,
                  font->size,
                  token_to_float(token));
  } else if (token_equals(property, PROPERTY_FONT_FAMILY)) {
    struct token token = get_token(&message);
    needs_refresh = font_set_family(font, token_to_string(token), false);
  } else if (token_equals(property, PROPERTY_FONT_STYLE)) {
    struct token token = get_token(&message);
    needs_refresh = font_set_style(font, token_to_string(token), false);
  } else if (token_equals(property, PROPERTY_FONT_FEATURES)) {
    struct token token = get_token(&message);
    needs_refresh = font_set_features(font, token_to_string(token));
  } else if (token_equals(property, ARGUMENT_TYPOGRAPHICAL_WIDTH)) {
    struct token token = get_token(&message);
    needs_refresh = font_set_typographical_width(font, evaluate_boolean_state(token, font->typographical_width));
  } else {
    respond(rsp, "[!] Text: Invalid property '%.*s'\n", (int)property.length, property.text);
  }

  return needs_refresh;
}
