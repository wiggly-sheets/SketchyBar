#include "bar_manager.h"
#include "volume.h"
#include "image.h"

void bar_manager_handle_volume_change(struct bar_manager* bar_manager, struct volume_info* volume) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  char volume_str[16];
  snprintf(volume_str, 16, "%d", (int)(volume->effective_volume*100. + 0.5));
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(volume_str));
  if (volume->volume < 0) snprintf(volume_str, 16, "unknown");
  else snprintf(volume_str, 16, "%d", volume->volume);
  env_vars_set(&env_vars, string_copy("VOLUME"), string_copy(volume_str));
  env_vars_set(&env_vars,
               string_copy("MUTED"),
               string_copy(volume->muted < 0 ? "unknown"
                           : volume->muted ? "true" : "false"));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_VOLUME_CHANGE,
                                    &env_vars                       );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_wifi_change(struct bar_manager* bar_manager, char* ssid) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(ssid));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_WIFI_CHANGE,
                                    &env_vars                     );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_brightness_change(struct bar_manager* bar_manager, float brightness) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  char brightness_str[16];
  snprintf(brightness_str, 16, "%d", (int)(brightness*100. + 0.5));
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(brightness_str));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_BRIGHTNESS_CHANGE,
                                    &env_vars                           );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_power_source_change(struct bar_manager* bar_manager, char* state) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(state));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_POWER_SOURCE_CHANGE,
                                    &env_vars                             );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_battery_change(struct bar_manager* bar_manager, char* state) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(state));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_BATTERY_CHANGE,
                                    &env_vars                             );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_media_change(struct bar_manager* bar_manager, char* info) {
  struct env_vars env_vars;
  env_vars_init(&env_vars);
  env_vars_set(&env_vars, string_copy("INFO"), string_copy(info));
  bar_manager_custom_events_trigger(bar_manager,
                                    COMMAND_SUBSCRIBE_MEDIA_CHANGE,
                                    &env_vars                      );
  env_vars_destroy(&env_vars);
}

void bar_manager_handle_media_cover_change(struct bar_manager* bar_manager, CGImageRef image) {
  bool needs_refresh = false;
  if (image_set_image(&bar_manager->current_artwork, image, CGRectNull, false)){
    for (int i = 0; i < bar_manager->bar_item_count; i++) {
      struct bar_item* bar_item = bar_manager->bar_items[i];
      needs_refresh |= bar_item_set_media_cover(bar_item,
                                                &bar_manager->current_artwork);
    }
  }

  if (needs_refresh) bar_manager_refresh(bar_manager, false);
}
