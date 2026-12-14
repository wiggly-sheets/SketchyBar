#include "power.h"
#include "event.h"
#include "misc/helpers.h"

static uint32_t g_power_source = 0;

static void power_handler(void* context) {
  CFTypeRef info = IOPSCopyPowerSourcesInfo();
  if (!info) return;
  CFStringRef type = IOPSGetProvidingPowerSourceType(info);
  if (!type) {
    CFRelease(info);
    return;
  }

  if (CFStringCompare(type, POWER_AC_KEY, 0) == 0) {
    if (g_power_source != POWER_AC) {
      g_power_source = POWER_AC;
      char source[8];
      snprintf(source, 8, "AC");
      struct event event = { (void*) source, POWER_SOURCE_CHANGED };
      event_post(&event);
    }
  } else if (CFStringCompare(type, POWER_BATTERY_KEY, 0) == 0) {
    if (g_power_source != POWER_BATTERY) {
      g_power_source = POWER_BATTERY;
      char source[8];
      snprintf(source, 8, "BATTERY");

      struct event event = { (void*) source, POWER_SOURCE_CHANGED };
      event_post(&event);
    }
  }
  CFRelease(info);
}

void forced_power_event(void) {
  g_power_source = 0;
  power_handler(NULL);
}

void begin_receiving_power_events(void) {
  /* Register once (mirrors begin_receiving_battery_events): a duplicate
     source would leak and fire the handler per registration. */
  static bool registered = false;
  if (registered) return;

  CFRunLoopSourceRef source = IOPSNotificationCreateRunLoopSource(power_handler, NULL);
  if (!source) return;
  CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
  registered = true;
}

/* Battery change notifications */

/* Safely store a CFStringRef in a char[]. A missing key yields an empty
   string rather than NULL: keys such as battery health and transport type are
   absent in common states (AC only, not charging) and callers measure length. */
static char *power_cfstring_or_empty(CFStringRef s1) {
  char *s2 = s1 ? cfstring_copy(s1) : NULL;

  if (! s2) s2 = calloc(1, 1);

  return s2;
}

/* Store a CFNumberRef in a long. A missing key yields -1, never uninitialised. */
static long power_cfnumber_or_unknown(CFNumberRef n1) {
  int n2 = -1;

  if (n1) CFNumberGetValue(n1, kCFNumberIntType, &n2);

  return n2;
}

static void battery_handler(void *context) {
  /* Power source (UPS Power, Battery Power, AC Power) */
  char *source;

  /* Battery health (Poor, Fair, Good) */
  char *health;

  /* Battery capacities */
  int current, max = 1;
  double percentage = -1;

  /* Time to full/empty (minutes) */
  int empty, full;

  /* Transport (Serial, USB, Ethernet, Internal) */
  char *transport;

  /*
    Final JSON payload to be posted.  Largest possible payload is 135
    bytes plus the lengths of the string values.

    {"source":"","health":"","percentage":100,"current":100,"max":100,
    "charging":false,"empty":-1,"full":-1,"transport":""}

    Absent numeric keys (power_cfnumber_or_unknown) yield -1, the unknown
    marker also used for percentage when current/max are missing.
  */
  int length = 256;
  char *json;

  /* Get the list of power sources */
  CFTypeRef info = IOPSCopyPowerSourcesInfo();
  if (! info) return;

  CFArrayRef sources = IOPSCopyPowerSourcesList(info);
  if (! sources) {
    CFRelease(info);
    return;
  }

  /* Loop through each power source */
  /* TODO: What if there is more than one power source? */
  for (CFIndex i = 0; i < CFArrayGetCount(sources); ++i) {
    length = 256;
    /* Dictionary containing health, capacity, charging, and transport data */
    CFDictionaryRef cfDesc = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(sources, i));
    if (! cfDesc) continue;

    /* Source */
    source = power_cfstring_or_empty(IOPSGetProvidingPowerSourceType(info));
    length += strlen(source);

    /* Health */
    health = power_cfstring_or_empty(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSBatteryHealthKey)));
    length += strlen(health);

    /* Capacity (percentage reset per source: a source without capacity
       keys must not inherit the previous source's percentage) */
    percentage = -1;
    current = power_cfnumber_or_unknown(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSCurrentCapacityKey)));
    max = power_cfnumber_or_unknown(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSMaxCapacityKey)));

    if ((current >= 0) && (max) && (max > 0)) {
      percentage = ((double)current / (double)max) * 100;
    }

    /* Time to full/empty */
    full = power_cfnumber_or_unknown(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSTimeToFullChargeKey)));
    empty = power_cfnumber_or_unknown(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSTimeToEmptyKey)));

    /* Transport */
    transport = power_cfstring_or_empty(CFDictionaryGetValue(cfDesc, CFSTR(kIOPSTransportTypeKey)));
    length += strlen(transport);

    /* Charging */
    CFBooleanRef charging = CFDictionaryGetValue(cfDesc, CFSTR(kIOPSIsChargingKey));

    /* Post event in JSON format */
    json = malloc(length);
    snprintf(json, length,
	     /* source      health      percentage current max     charge  empty   full    transport */
             "{%s:\"%s\",%s:\"%s\",%s:%0.0f,%s:%d,%s:%d,%s:%s,%s:%d,%s:%d,%s:\"%s\"}",
             "\"source\"", source,
             "\"health\"", health,
	     "\"percentage\"", percentage,
	     "\"current\"", current,
             "\"max\"", max,
	     "\"charging\"", ((charging == kCFBooleanTrue) ? "true" : "false"),
	     "\"empty\"", empty,
	     "\"full\"", full,
	     "\"transport\"", transport);
    struct event event = {(void *)json, BATTERY_CHANGED};
    event_post(&event);

    /* Free mallocated memory */
    free(source);
    free(health);
    free(transport);
    free(json);
  }

  CFRelease(info);
  CFRelease(sources);
}

void forced_battery_event(void) {
  battery_handler(NULL);
}

void begin_receiving_battery_events(void) {
  /* Register the run-loop source once: every subscription used to add
     another source and multiplied script runs per change. The immediate
     update below still fires on every call, so a newly subscribed item
     refreshes at subscribe time as before. */
  static bool registered = false;
  if (!registered) {
    // Mirror begin_receiving_power_events: check the source, and only mark
    // registered once it is actually installed, so a failed create retries.
    CFRunLoopSourceRef source = IOPSNotificationCreateRunLoopSource(battery_handler, NULL);
    if (!source) return;
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    registered = true;
  }

  /* Call the handler to update the bar item immediately */
  battery_handler(NULL);
}
