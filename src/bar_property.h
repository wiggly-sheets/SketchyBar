#pragma once
#include <stdio.h>
#include "misc/helpers.h"

// Implemented in bar_property.c; declared here so both the defining TU
// and message.c check the signatures against one declaration.
bool handle_bar_display_property(FILE* rsp, struct token display_token);
bool handle_bar_label_rotation_property(FILE* rsp, struct token token);
