// tanks_display.h — built-in Tanks screen: up to 4 tank levels as vertical bars.
//
// Tank paths use the screen's quad_tl/tr/bl/br path fields (Signal K
// tanks.<type>.<id>.currentLevel, a 0-1 ratio). Tank names and the warning
// level are kept in their own NVS namespace ("tanks"), so the ScreenConfig
// layout (and everyone's saved screens) is unchanged.
#pragma once

#include "lvgl.h"
#include <stdint.h>

#define TANKS_MAX        4
#define TANKS_NAME_LEN  24
#define TANKS_STALE_MS  (10UL * 60UL * 1000UL)   // tank data older than 10 min shows --

#ifdef __cplusplus
extern "C" {
#endif

void tanks_display_create(int screen_num);     // 0-4
void tanks_display_destroy(int screen_num);
// levels: 0-1 ratio per tank slot (TL, TR, BL, BR), NAN = no data
void tanks_display_update(int screen_num, const float levels[TANKS_MAX]);

// Settings kept outside ScreenConfig
const char* tanks_get_name(int screen_num, int slot);           // "" = automatic
void        tanks_set_name(int screen_num, int slot, const char* name);
int         tanks_get_warn_pct(int screen_num);                 // 0 = off, default 20
void        tanks_set_warn_pct(int screen_num, int pct);
void        tanks_settings_save(int screen_num);

#ifdef __cplusplus
}
#endif
