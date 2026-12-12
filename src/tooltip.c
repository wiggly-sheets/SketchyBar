#include "tooltip.h"
#include "bar_item.h"
#include "bar_manager.h"

#define TOOLTIP_PADDING 8

void tooltip_init(struct tooltip* tooltip) {
  tooltip->host = NULL;
  tooltip->anchor = CGRectNull;

  text_init(&tooltip->text);
  tooltip->text.padding_left = TOOLTIP_PADDING;
  tooltip->text.padding_right = TOOLTIP_PADDING;
  tooltip->text.background.enabled = true;
  tooltip->text.background.corner_radius = 5;
  color_set_hex(&tooltip->text.background.color, 0xf0202020);

  window_init(&tooltip->window);
}

void tooltip_hide(struct tooltip* tooltip) {
  tooltip->host = NULL;
  window_close(&tooltip->window);
}

// Safe on an unopened tooltip: window_close no-ops without an id and the text
// was initialised by tooltip_init. Hotload destroys then re-inits.
void tooltip_destroy(struct tooltip* tooltip) {
  tooltip_hide(tooltip);
  text_destroy(&tooltip->text);
}

void tooltip_show(struct tooltip* tooltip, struct bar_item* host, CGRect anchor) {
  tooltip_hide(tooltip);
  if (!host->tooltip || strlen(host->tooltip) == 0) return;

  text_set_string(&tooltip->text, string_copy(host->tooltip), false);
  uint32_t width = text_get_length(&tooltip->text, false);
  uint32_t height = text_get_height(&tooltip->text) + TOOLTIP_PADDING;
  background_set_height(&tooltip->text.background, height);

  struct bar* bar = bar_manager_get_bar_by_point(&g_bar_manager, anchor.origin);
  struct bar_geometry geometry = bar_manager_resolve_geometry(&g_bar_manager, bar);
  uint32_t did = 0, count = 0;
  CGGetDisplaysWithPoint(anchor.origin, 1, &did, &count);
  CGRect bounds = count > 0 ? CGDisplayBounds(did) : CGRectNull;
  // A side bar has no room above or below the item inside the strip, so the
  // tooltip sits beside it; popup_anchor_for_item shares that fan-out.
  // Item NULL: a popup-member host must not take the nested-popup branch;
  // tooltips always anchor beside the host item (HEAD tooltip fan-out).
  CGPoint origin = popup_anchor_for_item(NULL,
                                         anchor,
                                         &geometry,
                                         bounds,
                                         (CGSize) { width, height },
                                         SLOT_CENTER              );

  window_open(&tooltip->window, (CGRect){origin, {width, height}});
  if (tooltip->window.id) {
    window_disable_shadow(&tooltip->window);
    window_set_level(&tooltip->window, kCGPopUpMenuWindowLevel);
    window_order(&tooltip->window, NULL, W_ABOVE);
  }

  if (tooltip->window.surface && tooltip->window.surface->context) {
    CGContextRef context = tooltip->window.surface->context;
    CGContextClearRect(context, tooltip->window.frame);
    text_calculate_bounds(&tooltip->text, 0, height / 2);
    text_draw(&tooltip->text, context);
    CGContextFlush(context);
  }
  window_flush(&tooltip->window);

  tooltip->host = host;
  tooltip->anchor = anchor;
}
