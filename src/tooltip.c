#include "tooltip.h"
#include "bar_item.h"
#include "bar_manager.h"

#define TOOLTIP_PADDING 8

void tooltip_init(struct tooltip* tooltip) {
  tooltip->host = NULL;
  tooltip->adid = 0;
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
  tooltip->adid = 0;
  window_close(&tooltip->window);
}

// Safe on an unopened tooltip: window_close no-ops without an id and the text
// was initialised by tooltip_init. Hotload destroys then re-inits.
void tooltip_destroy(struct tooltip* tooltip) {
  tooltip_hide(tooltip);
  text_destroy(&tooltip->text);
}

void tooltip_show(struct tooltip* tooltip, struct bar_item* host, CGRect anchor) {
  // Capture identity before hide clears it: a re-show for the same host
  // (PROPERTY_TOOLTIP) passes the stored anchor, which a relayout may
  // have stranded from the host window's current origin.
  struct bar_item* previous_host = tooltip->host;
  uint32_t previous_adid = tooltip->adid;
  tooltip_hide(tooltip);
  if (!host->tooltip || strlen(host->tooltip) == 0) return;

  text_set_string(&tooltip->text, string_copy(host->tooltip), false);
  uint32_t width = text_get_length(&tooltip->text, false);
  uint32_t height = text_get_height(&tooltip->text) + TOOLTIP_PADDING;
  background_set_height(&tooltip->text.background, height);

  // Derive the host window's adid now, while anchor still equals that
  // window's origin (bar_item_mouse_entered passes it fresh). Later
  // relayouts move the window, so identity must not be re-derived from
  // the origin afterwards; bar_manager_tooltip_bar reads this stored
  // adid. The caller (bar_item.c, outside this partition) cannot pass
  // the exact window, so origin coincidence remains the derivation, but
  // mirrored displays share origins across adids: disambiguate multiple
  // matches by, in order, previous same-host adid, the host popup adid
  // (hover sets it from the exact wid before mouse-entered, hover.c),
  // the active adid, then first match. Zero matches on a same-host
  // re-show (stored anchor) keep the previous adid.
  uint32_t adid = 0;
  uint32_t first_match = 0;
  bool match_previous = false;
  bool match_popup = false;
  bool match_active = false;
  for (uint32_t i = 1; i <= host->num_windows; i++) {
    struct window* window = bar_item_peek_window(host, i);
    if (window && CGPointEqualToPoint(window->origin, anchor.origin)) {
      if (!first_match) first_match = i;
      if (host == previous_host && i == previous_adid) match_previous = true;
      if (i == host->popup.adid) match_popup = true;
      if (i == g_bar_manager.active_adid) match_active = true;
    }
  }
  if (match_previous) adid = previous_adid;
  else if (match_popup) adid = host->popup.adid;
  else if (match_active) adid = g_bar_manager.active_adid;
  else if (first_match) adid = first_match;
  else if (host == previous_host) adid = previous_adid;

  struct bar* bar = adid ? bar_manager_find_bar_by_adid(&g_bar_manager, adid)
                         : bar_manager_get_bar_by_point(&g_bar_manager, anchor.origin);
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
  tooltip->adid = adid;
  tooltip->anchor = anchor;
}
