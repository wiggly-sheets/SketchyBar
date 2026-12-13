#include "text_markup.h"
#include "text.h"

#define TEXT_MARKUP_INITIAL_RUNS 128

struct markup_run {
  CGColorRef color;
  bool explicit;
  CFIndex offset;
};

static const unsigned char* text_markup_parse_sgr_escape(const unsigned char* p,
                                                                  int* params,
                                                                  int* nparams_out,
                                                                  bool* overflow_out) {
  if (!p || p[0] != 0x1b || p[1] != '[') return NULL;

  const unsigned char* q = p + 2;
  int nparams = 0;
  bool overflow = false;
  if (*q != 'm') {
    for (;;) {
      int value = 0;
      bool digits = false;
      while (*q >= '0' && *q <= '9') {
        if (value < 100000) value = value * 10 + (*q - '0');
        digits = true;
        q++;
      }
      if (nparams < 32) params[nparams++] = digits ? value : 0;
      else overflow = true;
      if (*q == ';') {
        q++;
        if (*q == 'm') break;
        continue;
      }
      break;
    }
  }
  if (*q != 'm') return NULL;
  *nparams_out = nparams;
  *overflow_out = overflow;
  return q + 1;
}

CFAttributedStringRef text_markup_create_attributed_string(struct text* text) {
  CFMutableStringRef string = CFStringCreateMutable(NULL, 0);
  if (!string) return NULL;
  int run_capacity = TEXT_MARKUP_INITIAL_RUNS;
  struct markup_run* runs = malloc(run_capacity * sizeof *runs);
  if (!runs) {
    CFRelease(string);
    return NULL;
  }
  int run_count = 0;

  struct color current = text->color;
  bool current_explicit = false;
  runs[run_count] = (struct markup_run){ NULL, false, 0 };
  run_count++;

  const unsigned char* p = (const unsigned char*)text->string;
  while (*p) {
    if (p[0] == 0x1b && p[1] == '[') {
      int params[32];
      int nparams = 0;
      bool overflow = false;
      const unsigned char* escape_end =
        text_markup_parse_sgr_escape(p, params, &nparams, &overflow);

      if (escape_end) {
        if (overflow) {
          p = escape_end;
          continue;
        }
        if (nparams == 0) {
          current = text->color;
          current_explicit = false;
        }
        int i = 0;
        while (i < nparams) {
          if (params[i] == 0 || params[i] == 39) {
            current = text->color;
            current_explicit = false;
            i += 1;
          } else if (params[i] == 38 && i + 1 < nparams && params[i + 1] == 2) {
            int remaining = nparams - i - 2;
            if (remaining >= 3) {
              color_init(&current, 0xff000000u
                                   | ((uint32_t)(params[i + 2] > 255 ? 255 : params[i + 2])) << 16
                                   | ((uint32_t)(params[i + 3] > 255 ? 255 : params[i + 3])) << 8
                                   | ((uint32_t)(params[i + 4] > 255 ? 255 : params[i + 4])));
              current_explicit = true;
              i += 5;
            } else break;
          } else if (params[i] == 38 && i + 1 < nparams && params[i + 1] == 5) {
            if (nparams - i - 2 < 1) break;
            i += 3;
          } else if (params[i] == 48 && i + 1 < nparams && params[i + 1] == 2) {
            if (nparams - i - 2 < 3) break;
            i += 5;
          } else if (params[i] == 48 && i + 1 < nparams && params[i + 1] == 5) {
            if (nparams - i - 2 < 1) break;
            i += 3;
          } else i += 1;
        }

        if (run_count == run_capacity) {
          int new_capacity = run_capacity * 2;
          struct markup_run* grown = realloc(runs, new_capacity * sizeof *grown);
          if (grown) {
            runs = grown;
            run_capacity = new_capacity;
          }
        }
        if (run_count < run_capacity) {
          CGColorRef cg = NULL;
          if (current_explicit) {
            CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
            CGFloat comps[4] = { current.r, current.g, current.b, current.a };
            cg = CGColorCreate(cs, comps);
            CGColorSpaceRelease(cs);
          }
          runs[run_count] = (struct markup_run){ cg, current_explicit,
                                                 CFStringGetLength(string) };
          run_count++;
        }
        p = escape_end;
        continue;
      }
    }

    int char_len = 1;
    while ((p[char_len] & 0xC0) == 0x80) char_len++;
    CFStringRef chunk = CFStringCreateWithBytes(NULL, p, char_len,
                                                kCFStringEncodingUTF8, false);
    if (!chunk) { p++; continue; }
    CFStringAppend(string, chunk);
    CFRelease(chunk);
    p += char_len;
  }

  CFIndex total = CFStringGetLength(string);
  CFMutableAttributedStringRef attr_string = CFAttributedStringCreateMutable(NULL, total);
  if (!attr_string) {
    for (int i = 0; i < run_count; i++)
      if (runs[i].color) CFRelease(runs[i].color);
    free(runs);
    CFRelease(string);
    return NULL;
  }
  CFAttributedStringReplaceString(attr_string, CFRangeMake(0, 0), string);

  for (int i = 0; i < run_count; i++) {
    CFIndex end = (i + 1 < run_count) ? runs[i + 1].offset : total;
    if (end <= runs[i].offset) continue;
    CFRange range = CFRangeMake(runs[i].offset, end - runs[i].offset);
    if (text->font.ct_font)
      CFAttributedStringSetAttribute(attr_string, range,
                                     kCTFontAttributeName, text->font.ct_font);
    if (runs[i].explicit && runs[i].color) {
      CFAttributedStringSetAttribute(attr_string, range,
                                     kCTForegroundColorAttributeName, runs[i].color);
      CGColorRelease(runs[i].color);
      runs[i].color = NULL;
    } else
      CFAttributedStringSetAttribute(attr_string, range,
                                     kCTForegroundColorFromContextAttributeName, kCFBooleanTrue);
  }

  for (int i = 0; i < run_count; i++) if (runs[i].color) CFRelease(runs[i].color);
  free(runs);
  CFRelease(string);
  return attr_string;
}
