#pragma once

#include <stdio.h>

static char nk_tip_text[192];

static inline void nk_tip_set(const char *text)
{
    snprintf(nk_tip_text, sizeof(nk_tip_text), "%s", text);
}
