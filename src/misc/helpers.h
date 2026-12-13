#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ApplicationServices/ApplicationServices.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include "env_vars.h"
#include "defines.h"
#include "extern.h"

#define array_count(a) (sizeof((a)) / sizeof(*(a)))
#define max(a, b) (a > b ? a : b)
#define min(a, b) (a < b ? a : b)
#define clamp(x, l, u) (min(max(x, l), u))

#define MAXLEN 512
#define FORK_TIMEOUT 60

extern int g_connection;

struct signal_args {
  struct env_vars env_vars;
  void *entity;
  void *param1;
};

static CGPoint g_nirvana = {-9999, -9999};

static double deg_to_rad = 2.* M_PI / 360.;

struct token {
  char *text;
  unsigned int length;
};

struct notification {
  char* name;
  char* info;
};

static inline struct notification* notification_create() {
  struct notification* notification = malloc(sizeof(struct notification));
  memset(notification, 0, sizeof(struct notification));
  return notification;
}

static inline void notification_destroy(struct notification* notification) {
  if (notification->name) free(notification->name);
  if (notification->info) free(notification->info);
  free(notification);
}

static inline double function_linear(double x) {
  return x;
}

static inline double function_square(double x) {
  return x*x;
}

static inline double function_tanh(double x) {
  double a = 0.52;
  return a * tanh(2. * atanh(1. / (2. * a)) * (x  - 0.5)) + 0.5;
}

static inline double function_sin(double x) {
  return sin(M_PI / 2. * x);
}

static inline double function_exp(double x) {
  return x*exp(x - 1.);
}

static inline double function_circ(double x) {
    return sqrt(1.f - powf(x - 1.f, 2.f));
}

static inline char* format_bool(bool b) {
  return b ? "on" : "off";
}

static inline char* escape_string(char* string) {
  if (!string) return NULL;
  size_t len = strlen(string);
  char* buffer = malloc(6*len + 1);
  size_t cursor = 0;
  const char* hex = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)string[i];
    if (c == '"' || c == '\\') {
      buffer[cursor++] = '\\';
      buffer[cursor++] = c;
    }
    else if (c == '\n') {
      buffer[cursor++] = '\\';
      buffer[cursor++] = 'n';
    }
    else if (c < 0x20) {
      buffer[cursor++] = '\\';
      buffer[cursor++] = 'u';
      buffer[cursor++] = '0';
      buffer[cursor++] = '0';
      buffer[cursor++] = hex[c >> 4];
      buffer[cursor++] = hex[c & 0xf];
    }
    else {
      buffer[cursor++] = c;
    }
  }
  buffer[cursor] = '\0';
  return buffer;
}

static inline void respond(FILE* rsp, char* response, ...) {
  time_t t = time(NULL);
  struct tm ltime = *localtime(&t);
  printf("[%d-%02d-%02d %02d:%02d:%02d] ",
         ltime.tm_year + 1900,
         ltime.tm_mon + 1,
         ltime.tm_mday,
         ltime.tm_hour,
         ltime.tm_min,
         ltime.tm_sec                     );

  va_list args_rsp;
  va_list args_stdout;
  va_start(args_rsp, response);
  va_copy(args_stdout, args_rsp);
  vfprintf(rsp, response, args_rsp);
  vfprintf(stdout, response, args_stdout);
  va_end(args_rsp);
  va_end(args_stdout);
}

static inline struct key_value_pair get_key_value_pair(char *token, char split) {
  struct key_value_pair key_value_pair;
  key_value_pair.key = token;

  while (*token) {
    if (token[0] == split) break;
    ++token;
  }

  if (*token != split) {
    key_value_pair.key = NULL;
    key_value_pair.value = NULL;
  } else if (token[1]) {
    *token = '\0';
    key_value_pair.value = token + 1;
  } else {
    *token = '\0';
    key_value_pair.value = NULL;
  }

  return key_value_pair;
}

// Returns a malloc'd copy of indent with one tab appended, matching the
// deeper_indent copies that used to be open-coded at serialize sites.
// Caller frees the result.
static inline char* indent_deeper(const char* indent) {
  if (!indent) indent = "";
  char* result = malloc(strlen(indent) + 2);
  if (!result) return NULL;
  strcpy(result, indent);
  strcat(result, "\t");
  return result;
}

struct subdomain_entry {
  const char* name;
  bool (*handler)(FILE* rsp, const char* property, char* message, void* context);
  void* context;
};

// Splits property at the first '.', finds the entry whose name matches the
// key, and calls its handler with the remainder (everything after the dot,
// or "" when there is no dot). Returns the handler's result, or false if no
// entry matches. Does not modify property.
static inline bool dispatch_subdomain(FILE* rsp,
                                      const char* property,
                                      char* message,
                                      const struct subdomain_entry* table,
                                      size_t count) {
  if (!property || !table) return false;
  const char* dot = strchr(property, '.');
  size_t key_length = dot ? (size_t)(dot - property) : strlen(property);
  const char* remainder = dot ? dot + 1 : "";
  for (size_t i = 0; i < count; i++) {
    if (!table[i].name || !table[i].handler) continue;
    if (strlen(table[i].name) == key_length
        && strncmp(table[i].name, property, key_length) == 0) {
      return table[i].handler(rsp, remainder, message, table[i].context);
    }
  }
  return false;
}

// Parser-table variant: handlers are the components' existing parse
// functions (component, rsp, property token, message), so tables can point
// straight at them with a void* component instead of identity wrappers.
// Returns whether an entry matched; *result receives the parser's return
// value, keeping "no match" distinct from "matched, nothing changed".
// dispatch_subdomain above stays for callers whose handlers do not have
// the parser signature.
typedef bool (*subdomain_parser)(void* component, FILE* rsp, struct token property, char* message);

struct subdomain_parser_entry {
  const char* name;
  subdomain_parser parser;
  void* component;
};

static inline bool dispatch_subdomain_parsers(FILE* rsp,
                                              const char* property,
                                              char* message,
                                              const struct subdomain_parser_entry* table,
                                              size_t count,
                                              bool* result) {
  if (!property || !table || !result) return false;
  const char* dot = strchr(property, '.');
  size_t key_length = dot ? (size_t)(dot - property) : strlen(property);
  const char* remainder = dot ? dot + 1 : "";
  for (size_t i = 0; i < count; i++) {
    if (!table[i].name || !table[i].parser) continue;
    if (strlen(table[i].name) == key_length
        && strncmp(table[i].name, property, key_length) == 0) {
      struct token property_token = { (char*)remainder, strlen(remainder) };
      *result = table[i].parser(table[i].component, rsp, property_token, message);
      return true;
    }
  }
  return false;
}

// Implemented in bar_property.c; declared here so both the defining TU
// and message.c check the signatures against one declaration.
bool handle_bar_display_property(FILE* rsp, struct token display_token);
bool handle_bar_label_rotation_property(FILE* rsp, struct token token);

static inline void pack_key_value_pair(char* cursor, struct key_value_pair* key_value_pair) {
  uint32_t key_len = strlen(key_value_pair->key);
  uint32_t val_len = key_value_pair->value ? strlen(key_value_pair->value) : 0;
  memcpy(cursor, key_value_pair->key, key_len);
  cursor += key_len;
  *cursor++ = '\0';
  memcpy(cursor, key_value_pair->value, val_len);
  cursor += val_len;
  *cursor++ = '\0';
  *cursor++ = '\0';
}

static inline bool is_root(void) {
  return getuid() == 0 || geteuid() == 0;
}

static inline bool string_equals(const char *a, const char *b) {
  return a && b && strcmp(a, b) == 0;
}

static inline char* get_type_description(uint32_t type, uint32_t mouse_button_code) {
  switch (type) {
    case kCGEventLeftMouseUp:
      return "left";
    case kCGEventRightMouseUp:
      return "right";
    case kCGEventOtherMouseUp:
      return mouse_button_code == kCGMouseButtonCenter ? "middle" : "other";
    default:
      return "other";
  }
}

static inline char* get_modifier_description(uint32_t modifier) {
    static char description[64];
    description[0] = '\0';

    if (modifier & kCGEventFlagMaskShift)
        strcat(description, "shift,");
    if (modifier & kCGEventFlagMaskControl)
        strcat(description, "ctrl,");
    if (modifier & kCGEventFlagMaskAlternate)
        strcat(description, "alt,");
    if (modifier & kCGEventFlagMaskCommand)
        strcat(description, "cmd,");
    if (modifier & kCGEventFlagMaskSecondaryFn)
        strcat(description, "fn,");

    int len = strlen(description);
    if (len > 0 && description[len - 1] == ',') {
        description[len - 1] = '\0';
    }

    return description[0] ? description : "none";
}

static inline char** token_split(struct token token, char split, uint32_t* count) {
  if (!token.text || token.length == 0) return NULL;
  char** list = NULL;
  *count = 0;

  int prev = -1;
  for (int i = 0; i < token.length + 1; i++) {
    if (token.text[i] == split || token.text[i] == '\0') {
      list = realloc(list, sizeof(char*) * ++*count);
      token.text[i] = '\0';
      list[*count - 1] = &token.text[prev + 1];
      prev = i;
    }
  }
  return list;
}

static inline bool token_equals(struct token token, char *match) {
  char *at = match;
  for (int i = 0; i < token.length; ++i, ++at) {
    if ((*at == 0) || (token.text[i] != *at)) {
      return false;
    }
  }
  return *at == 0;
}

static inline char *token_to_string(struct token token) {
  char *result = malloc(token.length + 1);
  if (!result) return NULL;

  memcpy(result, token.text, token.length);
  result[token.length] = '\0';
  return result;
}

static inline struct token token_from_cstr(const char* text) {
  return (struct token){ (char*)text, strlen(text) };
}

static inline uint32_t token_to_uint32t(struct token token) {
  char buffer[token.length + 1];
  memcpy(buffer, token.text, token.length);
  buffer[token.length] = '\0';
  return strtoul(buffer, NULL, 0);
}

static inline int token_to_int(struct token token) {
  char buffer[token.length + 1];
  memcpy(buffer, token.text, token.length);
  buffer[token.length] = '\0';
  return (int) strtol(buffer, NULL, 0);
}

static inline float token_to_float(struct token token) {
  char buffer[token.length + 1];
  memcpy(buffer, token.text, token.length);
  buffer[token.length] = '\0';
  return strtof(buffer, NULL);
}

// Bit-level finiteness test for stored floats: isfinite may fold under
// -ffast-math, and NaN passes every ordinary comparison.
static inline bool float_is_finite(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof bits);
  return (bits & 0x7fffffffu) < 0x7f800000u;
}

static inline bool token_to_int64(struct token token, int64_t* out) {
  if (!token.text || token.length == 0) return false;

  const char* text = token.text;
  uint32_t length = token.length;
  uint32_t i = 0;
  bool negative = false;
  if (text[i] == '-' || text[i] == '+') {
    negative = text[i] == '-';
    i++;
    if (i >= length) return false;
  }

  uint32_t base = 10;
  if (text[i] == '0' && i + 2 < length
      && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
    char after = text[i + 2];
    bool hex_digit = (after >= '0' && after <= '9')
                     || (after >= 'a' && after <= 'f')
                     || (after >= 'A' && after <= 'F');
    if (hex_digit) {
      base = 16;
      i += 2;
    }
  } else if (text[i] == '0' && i + 1 < length) {
    base = 8;
  }

  uint64_t limit = negative ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
  uint64_t value = 0;
  bool any_digit = false;
  for (; i < length; i++) {
    char c = text[i];
    uint32_t digit;
    if (c >= '0' && c <= '9') digit = (uint32_t)(c - '0');
    else if (c >= 'a' && c <= 'z') digit = (uint32_t)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'Z') digit = (uint32_t)(c - 'A' + 10);
    else return false;
    if (digit >= base) return false;
    if (value > (limit - digit) / base) return false;
    value = value * base + digit;
    any_digit = true;
  }
  if (!any_digit) return false;

  if (negative) {
    *out = value == (uint64_t)INT64_MAX + 1u ? INT64_MIN : -(int64_t)value;
  } else {
    *out = (int64_t)value;
  }
  return true;
}



static inline struct token get_token(char **message) {
  struct token token;

  token.text = *message;
  while (**message) {
    ++(*message);
  }
  token.length = *message - token.text;

  if ((*message)[0] == '\0' && (*message)[1] != '\0') {
    ++(*message);
  } else {
    // NOTE(koekeishiya): don't go past the null-terminator
  }

  return token;
}

static inline bool evaluate_boolean_state(struct token state, bool previous_state) {
  if (token_equals(state, ARGUMENT_COMMON_VAL_ON)
      || token_equals(state, ARGUMENT_COMMON_VAL_YES)
      || token_equals(state, ARGUMENT_COMMON_VAL_TRUE)
      || token_equals(state, ARGUMENT_COMMON_VAL_ONE)
      || token_equals(state, ARGUMENT_COMMON_VAL_NOT_OFF)
      || token_equals(state, ARGUMENT_COMMON_VAL_NOT_NO)
      || token_equals(state, ARGUMENT_COMMON_VAL_NOT_FALSE)
      || token_equals(state, ARGUMENT_COMMON_VAL_NOT_ZERO) )
    return true;
  else if (token_equals(state, ARGUMENT_COMMON_VAL_TOGGLE))
    return !previous_state;
  else return false;
}

static inline uint32_t get_set_bit_position(uint32_t mask) {
  if (mask == 0) return UINT32_MAX;
  uint32_t pos = 0;
  while (!(mask & 1)) {
    mask >>= 1;
    pos++;
  }
  return pos;
}

static inline CGFloat clamp_corner_radius(CGFloat radius, CGSize size) {
  CGFloat clamped = min(radius, min(size.width, size.height) / 2.f);
  if (clamped < 0) clamped = 0;
  // Truncate to uint32 for parity with HEAD, whose uint32_t corner_radius
  // assignment truncated the size/2 clamp (fractional .5 was dropped).
  return (CGFloat)(uint32_t)clamped;
}

static inline void clip_rect(CGContextRef context, CGRect region, float clip, uint32_t corner_radius) {
  CGMutablePathRef path = CGPathCreateMutable();
  CGFloat corner = clamp_corner_radius(corner_radius, region.size);
  CGPathAddRoundedRect(path, NULL, region, corner, corner);
  CGContextSetBlendMode(context, kCGBlendModeDestinationOut);
  CGContextSetRGBFillColor(context, 0.f, 0.f, 0.f, clip);
  CGContextAddPath(context, path);
  CGContextDrawPath(context, kCGPathFillStroke);
  CGContextSetBlendMode(context, kCGBlendModeNormal);
  CFRelease(path);
}

static inline CGRect cgrect_mirror_y(CGRect rect, float y) {
  CGRect mirrored_rect = rect;
  mirrored_rect.origin.y = 2*y - rect.origin.y;
  return mirrored_rect;
}

static inline bool cgrect_contains_point(CGRect* r, CGPoint* p) {
  return p->x >= r->origin.x && p->x <= r->origin.x + r->size.width &&
         p->y >= r->origin.y && p->y <= r->origin.y + r->size.height;
}

static inline char *string_escape_quote(char *s) {
  if (!s) return NULL;

  char *cursor = s;
  int num_quotes = 0;

  while (*cursor) {
    if (*cursor == '"') ++num_quotes;
    ++cursor;
  }

  if (!num_quotes) return NULL;

  int size_in_bytes = (int)(cursor - s) + num_quotes;
  char *result = malloc(sizeof(char) * (size_in_bytes+1));
  result[size_in_bytes] = '\0';

  for (char *dst = result, *cursor = s; *cursor; ++cursor) {
    if (*cursor == '"') *dst++ = '\\';
    *dst++ = *cursor;
  }

  return result;
}

static inline CFArrayRef cfarray_of_cfnumbers(void *values, size_t size, int count, CFNumberType type) {
  CFNumberRef temp[count];

  for (int i = 0; i < count; ++i) {
    temp[i] = CFNumberCreate(NULL, type, ((char *)values) + (size * i));
  }

  CFArrayRef result = CFArrayCreate(NULL, (const void **)temp, count, &kCFTypeArrayCallBacks);

  for (int i = 0; i < count; ++i) {
    CFRelease(temp[i]);
  }

  return result;
}

static inline char *cfstring_copy(CFStringRef string) {
  CFIndex num_bytes = CFStringGetMaximumSizeForEncoding(CFStringGetLength(string), kCFStringEncodingUTF8);
  char *result = malloc(num_bytes + 1);
  if (!result) return NULL;

  if (!CFStringGetCString(string, result, num_bytes + 1, kCFStringEncodingUTF8)) {
    free(result);
    result = NULL;
  }

  return result;
}

static inline char *string_copy(char *s) {
  int length = strlen(s);
  char *result = malloc(length + 1);
  if (!result) return NULL;

  memcpy(result, s, length);
  result[length] = '\0';
  return result;
}

static inline char* resolve_path(char* path) {
  if (!path) return NULL;

  if (path[0] == '~') {
    char* home = getenv("HOME");
    char buf[512];
    snprintf(buf, sizeof(buf), "%s%s", home, &path[1]);
    free(path);
    return string_copy(buf);
  }
  return path;
}

static inline bool file_exists(char *filename) {
  struct stat buffer;

  if (stat(filename, &buffer) != 0) {
    return false;
  }

  if (buffer.st_mode & S_IFDIR) {
    return false;
  }

  return true;
}

static inline bool ensure_executable_permission(char *filename) {
  struct stat buffer;

  if (stat(filename, &buffer) != 0) {
    return false;
  }

  bool is_executable = buffer.st_mode & S_IXUSR;
  if (!is_executable && chmod(filename, S_IXUSR | buffer.st_mode) != 0) {
    return false;
  }
  return true;
}

static inline bool sync_exec(char *command, struct env_vars *env_vars) {
  if (env_vars) {
    for (int i = 0; i < env_vars->count; i++) {
      setenv(env_vars->vars[i]->key, env_vars->vars[i]->value, 1);
    }
  }

  char *exec[] = { "/usr/bin/env", "sh", "-c", command, NULL};
  // execvp returns -1 on failure (and never returns on success); -1 would
  // convert to bool true, so compare explicitly.
  return execvp(exec[0], exec) == 0;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static inline bool fork_exec(char *command, struct env_vars* env_vars) {
  int pid = vfork();
  if (pid == -1) return false;
  if (pid !=  0) return true;

  alarm(FORK_TIMEOUT);
  // sync_exec only returns when execvp fails (success replaces the
  // process image), so reaching here is an exec failure: exit nonzero
  // instead of reporting sync_exec's false as exit status 0.
  sync_exec(command, env_vars);
  _exit(1);
}
#pragma clang diagnostic pop

static inline int mission_control_index(uint64_t sid) {
  uint64_t result = 0;
  int desktop_cnt = 1;

  // WindowServer answers nothing while it reconfigures displays or wakes.
  CFArrayRef display_spaces_ref = SLSCopyManagedDisplaySpaces(g_connection);
  if (!display_spaces_ref) return 0;
  int display_spaces_count = CFArrayGetCount(display_spaces_ref);

  for (int i = 0; i < display_spaces_count; ++i) {
    CFDictionaryRef display_ref = CFArrayGetValueAtIndex(display_spaces_ref, i);
    CFArrayRef spaces_ref = CFDictionaryGetValue(display_ref, CFSTR("Spaces"));
    if (!spaces_ref) continue;
    int spaces_count = CFArrayGetCount(spaces_ref);

    for (int j = 0; j < spaces_count; ++j) {
      CFDictionaryRef space_ref = CFArrayGetValueAtIndex(spaces_ref, j);
      CFNumberRef sid_ref = CFDictionaryGetValue(space_ref, CFSTR("id64"));
      if (!sid_ref) {
        ++desktop_cnt;
        continue;
      }
      CFNumberGetValue(sid_ref, CFNumberGetType(sid_ref), &result);
      if (sid == result) goto out;

      ++desktop_cnt;
    }
  }

  desktop_cnt = 0;
out:
  CFRelease(display_spaces_ref);
  return desktop_cnt;
}

static inline uint64_t dsid_from_sid(uint32_t sid) {
  uint64_t result = 0;
  int desktop_cnt = 1;

  // WindowServer answers nothing while it reconfigures displays or wakes.
  CFArrayRef display_spaces_ref = SLSCopyManagedDisplaySpaces(g_connection);
  if (!display_spaces_ref) return 0;
  int display_spaces_count = CFArrayGetCount(display_spaces_ref);

  for (int i = 0; i < display_spaces_count; ++i) {
    CFDictionaryRef display_ref = CFArrayGetValueAtIndex(display_spaces_ref, i);
    CFArrayRef spaces_ref = CFDictionaryGetValue(display_ref, CFSTR("Spaces"));
    if (!spaces_ref) continue;
    int spaces_count = CFArrayGetCount(spaces_ref);

    for (int j = 0; j < spaces_count; ++j) {
      CFDictionaryRef space_ref = CFArrayGetValueAtIndex(spaces_ref, j);
      CFNumberRef sid_ref = CFDictionaryGetValue(space_ref, CFSTR("id64"));
      if (!sid_ref) {
        ++desktop_cnt;
        continue;
      }
      CFNumberGetValue(sid_ref, CFNumberGetType(sid_ref), &result);
      if (sid == desktop_cnt) goto out;

      ++desktop_cnt;
    }
  }

  result = 0;
out:
  CFRelease(display_spaces_ref);
  return result;
}

static inline CGImageRef space_capture(uint32_t sid) {
  uint64_t dsid = dsid_from_sid(sid);
  CGImageRef image = NULL;
  if (dsid) {
    CFArrayRef result = SLSHWCaptureSpace(g_connection, dsid, 0);
    if (!result) return NULL;
    uint32_t count = CFArrayGetCount(result);
    if (count > 0) {
      image = (CGImageRef)CFRetain(CFArrayGetValueAtIndex(result, 0));
    }
    CFRelease(result);
  }
  return image;
}

static inline uint32_t display_id_for_space(uint32_t sid) {
  uint64_t dsid = dsid_from_sid(sid);
  if (!dsid) return 0;
  CFStringRef uuid_string = SLSCopyManagedDisplayForSpace(g_connection, dsid);
  if (!uuid_string) return 0;

  CFUUIDRef uuid = CFUUIDCreateFromString(NULL, uuid_string);
  uint32_t id = CGDisplayGetDisplayIDFromUUID(uuid);

  CFRelease(uuid);
  CFRelease(uuid_string);

  return id;
}

static inline void error(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    exit(EXIT_FAILURE);
}

static inline int get_wid_from_cg_event(CGEventRef event) {
  return CGEventGetIntegerValueField(event, 0x33);
}
