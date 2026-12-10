#pragma once
#include "bar_manager.h"

void bar_manager_handle_mouse_entered_window(struct bar_manager* bar_manager, uint32_t wid, CGPoint point);
void bar_manager_handle_mouse_exited_window(struct bar_manager* bar_manager, uint32_t wid, CGPoint point);
