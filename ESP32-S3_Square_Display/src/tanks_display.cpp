// tanks_display.cpp — built-in Tanks screen.
//
//   One column per configured tank (1-4), spread across the screen:
//     name at the top, level in % below it, then a tall tank outline that
//     fills from the bottom. Fill colour follows the tank type (water blue,
//     fuel amber, waste brown...). Quarter marks inside the tank.
//   Warning: fresh water / fuel / other tanks turn red at or below the warning
//   level; waste and black water turn red at or above (100 - warning level).
//   Missing or out-of-date data shows "--" and an empty tank.

#include "tanks_display.h"
#include "ui.h"
#include "screen_config_c_api.h"
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include <string.h>

// ─── Geometry (480 x 480) ───────────────────────────────────────────────────
#define NAME_Y       14
#define PCT_Y        48
#define TANK_TOP    118
#define TANK_BOTTOM 462
#define TANK_MAX_W  120
#define TANK_BORDER   3
#define TANK_PAD      5

// ─── Colours ────────────────────────────────────────────────────────────────
#define COL_OUTLINE   lv_color_make(150, 170, 200)
#define COL_EMPTY     lv_color_make(25, 35, 55)
#define COL_MARK      lv_color_make(90, 105, 130)
#define COL_NAME      lv_color_make(200, 200, 200)
#define COL_WARN      lv_color_make(220, 60, 60)

typedef enum { T_WATER, T_FUEL, T_WASTE, T_BLACK, T_OIL, T_LIVEWELL, T_GAS, T_BALLAST, T_OTHER } TankType;

typedef struct {
    lv_obj_t* bg;
    int count;                    // configured tanks shown
    int slot[TANKS_MAX];          // column -> config slot (0=TL,1=TR,2=BL,3=BR)
    TankType type[TANKS_MAX];
    lv_obj_t* pct[TANKS_MAX];
    lv_obj_t* body[TANKS_MAX];
    lv_obj_t* fill[TANKS_MAX];
    lv_coord_t inner_h[TANKS_MAX];
    int last_pct[TANKS_MAX];      // -1 = "--", -2 = never drawn
    int last_warn[TANKS_MAX];
} TanksScreen;

static TanksScreen t[NUM_SCREENS];

// ─── Settings (own NVS namespace, not part of ScreenConfig) ─────────────────
static char g_names[NUM_SCREENS][TANKS_MAX][TANKS_NAME_LEN];
static int8_t g_warn[NUM_SCREENS];
static bool g_loaded = false;

static void settings_load() {
    if (g_loaded) return;
    g_loaded = true;
    memset(g_names, 0, sizeof(g_names));
    for (int s = 0; s < NUM_SCREENS; s++) g_warn[s] = 20;
    Preferences p;
    if (!p.begin("tanks", true)) return;          // nothing saved yet
    for (int s = 0; s < NUM_SCREENS; s++) {
        char key[8];
        snprintf(key, sizeof(key), "w%d", s);
        g_warn[s] = (int8_t)p.getChar(key, 20);
        for (int i = 0; i < TANKS_MAX; i++) {
            snprintf(key, sizeof(key), "n%d%d", s, i);
            String v = p.getString(key, "");
            strncpy(g_names[s][i], v.c_str(), TANKS_NAME_LEN - 1);
        }
    }
    p.end();
}

extern "C" const char* tanks_get_name(int s, int slot) {
    settings_load();
    if (s < 0 || s >= NUM_SCREENS || slot < 0 || slot >= TANKS_MAX) return "";
    return g_names[s][slot];
}

extern "C" void tanks_set_name(int s, int slot, const char* name) {
    settings_load();
    if (s < 0 || s >= NUM_SCREENS || slot < 0 || slot >= TANKS_MAX) return;
    strncpy(g_names[s][slot], name ? name : "", TANKS_NAME_LEN - 1);
    g_names[s][slot][TANKS_NAME_LEN - 1] = '\0';
}

extern "C" int tanks_get_warn_pct(int s) {
    settings_load();
    if (s < 0 || s >= NUM_SCREENS) return 20;
    return g_warn[s];
}

extern "C" void tanks_set_warn_pct(int s, int pct) {
    settings_load();
    if (s < 0 || s >= NUM_SCREENS) return;
    if (pct < 0) pct = 0;
    if (pct > 50) pct = 50;
    g_warn[s] = (int8_t)pct;
}

extern "C" void tanks_settings_save(int s) {
    settings_load();
    if (s < 0 || s >= NUM_SCREENS) return;
    Preferences p;
    if (!p.begin("tanks", false)) { Serial.println("[TANKS] NVS open failed"); return; }
    char key[8];
    snprintf(key, sizeof(key), "w%d", s);
    p.putChar(key, g_warn[s]);
    for (int i = 0; i < TANKS_MAX; i++) {
        snprintf(key, sizeof(key), "n%d%d", s, i);
        p.putString(key, g_names[s][i]);
    }
    p.end();
}

// ─── Helpers ────────────────────────────────────────────────────────────────
static lv_obj_t* screen_obj(int n) {
    switch (n) {
        case 0: return ui_Screen1;  case 1: return ui_Screen2;
        case 2: return ui_Screen3;  case 3: return ui_Screen4;
        case 4: return ui_Screen5;  default: return NULL;
    }
}

static lv_color_t parse_color(const char* hex, lv_color_t fallback) {
    if (!hex || hex[0] != '#') return fallback;
    unsigned int r, g, b;
    if (sscanf(hex, "#%02x%02x%02x", &r, &g, &b) == 3)
        return lv_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b);
    return fallback;
}

// "tanks.fuel.1.currentLevel" -> type "fuel", id "1"
static void split_path(const char* path, String& type, String& id) {
    type = ""; id = "";
    String p(path);
    if (!p.startsWith("tanks.")) return;
    int a = 6, b = p.indexOf('.', a);
    if (b < 0) return;
    type = p.substring(a, b);
    int c = p.indexOf('.', b + 1);
    id = (c < 0) ? p.substring(b + 1) : p.substring(b + 1, c);
}

static TankType type_of(const String& type) {
    if (type == "freshWater")  return T_WATER;
    if (type == "fuel")        return T_FUEL;
    if (type == "wasteWater")  return T_WASTE;
    if (type == "blackWater")  return T_BLACK;
    if (type == "lubrication") return T_OIL;
    if (type == "liveWell")    return T_LIVEWELL;
    if (type == "gas")         return T_GAS;
    if (type == "ballast")     return T_BALLAST;
    return T_OTHER;
}

static const char* type_name(TankType tt) {
    switch (tt) {
        case T_WATER: return "Water";      case T_FUEL: return "Fuel";
        case T_WASTE: return "Waste";      case T_BLACK: return "Black water";
        case T_OIL: return "Oil";          case T_LIVEWELL: return "Live well";
        case T_GAS: return "Gas";          case T_BALLAST: return "Ballast";
        default: return "Tank";
    }
}

static lv_color_t type_color(TankType tt) {
    switch (tt) {
        case T_WATER:    return lv_color_make(60, 140, 230);
        case T_FUEL:     return lv_color_make(230, 160, 40);
        case T_WASTE:    return lv_color_make(150, 115, 75);
        case T_BLACK:    return lv_color_make(120, 100, 90);
        case T_OIL:      return lv_color_make(200, 180, 60);
        case T_LIVEWELL: return lv_color_make(60, 190, 150);
        case T_GAS:      return lv_color_make(180, 180, 190);
        case T_BALLAST:  return lv_color_make(100, 160, 200);
        default:         return lv_color_make(150, 170, 200);
    }
}

static lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t col, const char* txt) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_label_set_text(l, txt);
    return l;
}

static lv_obj_t* make_box(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

// ─── Create / destroy ───────────────────────────────────────────────────────
extern "C" void tanks_display_destroy(int n) {
    if (n < 0 || n >= NUM_SCREENS) return;
    if (t[n].bg) lv_obj_del(t[n].bg);
    memset(&t[n], 0, sizeof(t[n]));
}

extern "C" void tanks_display_create(int n) {
    if (n < 0 || n >= NUM_SCREENS) return;
    tanks_display_destroy(n);
    settings_load();
    lv_obj_t* scr = screen_obj(n);
    if (!scr) return;

    // Hide the gauge needles and icons on this screen
    extern lv_obj_t* ui_Needle;    extern lv_obj_t* ui_Needle2;
    extern lv_obj_t* ui_Needle3;   extern lv_obj_t* ui_Needle4;
    extern lv_obj_t* ui_Needle5;
    extern lv_obj_t* ui_Lower_Needle;  extern lv_obj_t* ui_Lower_Needle2;
    extern lv_obj_t* ui_Lower_Needle3; extern lv_obj_t* ui_Lower_Needle4;
    extern lv_obj_t* ui_Lower_Needle5;
    extern lv_obj_t* ui_TopIcon1; extern lv_obj_t* ui_TopIcon2;
    extern lv_obj_t* ui_TopIcon3; extern lv_obj_t* ui_TopIcon4;
    extern lv_obj_t* ui_TopIcon5;
    extern lv_obj_t* ui_BottomIcon1; extern lv_obj_t* ui_BottomIcon2;
    extern lv_obj_t* ui_BottomIcon3; extern lv_obj_t* ui_BottomIcon4;
    extern lv_obj_t* ui_BottomIcon5;
    lv_obj_t* top_n[] = {ui_Needle,ui_Needle2,ui_Needle3,ui_Needle4,ui_Needle5};
    lv_obj_t* bot_n[] = {ui_Lower_Needle,ui_Lower_Needle2,ui_Lower_Needle3,ui_Lower_Needle4,ui_Lower_Needle5};
    lv_obj_t* top_i[] = {ui_TopIcon1,ui_TopIcon2,ui_TopIcon3,ui_TopIcon4,ui_TopIcon5};
    lv_obj_t* bot_i[] = {ui_BottomIcon1,ui_BottomIcon2,ui_BottomIcon3,ui_BottomIcon4,ui_BottomIcon5};
    lv_obj_t* hide[] = { top_n[n], bot_n[n], top_i[n], bot_i[n] };
    for (lv_obj_t* o : hide) if (o) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);

    TanksScreen& s = t[n];
    const ScreenConfig& cfg = screen_configs[n];

    s.bg = lv_obj_create(scr);
    lv_obj_set_size(s.bg, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s.bg, 0, 0);
    lv_obj_set_style_bg_color(s.bg, parse_color(cfg.number_bg_color, lv_color_black()), 0);
    lv_obj_set_style_bg_opa(s.bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s.bg, 0, 0);
    lv_obj_set_style_radius(s.bg, 0, 0);
    lv_obj_set_style_pad_all(s.bg, 0, 0);
    lv_obj_clear_flag(s.bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    // Which slots have a path
    const char* paths[TANKS_MAX] = { cfg.quad_tl_path, cfg.quad_tr_path, cfg.quad_bl_path, cfg.quad_br_path };
    s.count = 0;
    for (int i = 0; i < TANKS_MAX; i++) if (paths[i][0]) s.slot[s.count++] = i;

    if (s.count == 0) {
        lv_obj_t* l = make_label(s.bg, &inter_24, COL_NAME, "No tanks set up.\nAdd tank paths in the\nweb setup (Gauge Calibration).");
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
        return;
    }

    // Count tanks of each type, so automatic names can be numbered ("Fuel 1", "Fuel 2")
    String types[TANKS_MAX], ids[TANKS_MAX];
    for (int c = 0; c < s.count; c++) {
        split_path(paths[s.slot[c]], types[c], ids[c]);
        s.type[c] = type_of(types[c]);
    }

    const int colw = 480 / s.count;
    const int tw = (colw - 36 < TANK_MAX_W) ? colw - 36 : TANK_MAX_W;
    const int th = TANK_BOTTOM - TANK_TOP;
    const lv_font_t* name_font = (s.count >= 4) ? &inter_16 : &inter_24;
    const lv_font_t* pct_font  = &inter_48;

    for (int c = 0; c < s.count; c++) {
        const int cx = colw * c + colw / 2;

        // Name: user's name, else from the path type (+ number when repeated)
        String name = tanks_get_name(n, s.slot[c]);
        if (name.length() == 0) {
            name = type_name(s.type[c]);
            int same = 0;
            for (int k = 0; k < s.count; k++) if (types[k] == types[c]) same++;
            if (same > 1) name += " " + String(ids[c].toInt() + 1);
        }
        lv_obj_t* nl = make_label(s.bg, name_font, COL_NAME, name.c_str());
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(nl, colw - 8);
        lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nl, cx - (colw - 8) / 2, NAME_Y);

        s.pct[c] = make_label(s.bg, pct_font, lv_color_white(), "--");
        lv_obj_set_width(s.pct[c], colw - 4);
        lv_obj_set_style_text_align(s.pct[c], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(s.pct[c], cx - (colw - 4) / 2, PCT_Y);

        // Tank outline
        lv_obj_t* body = make_box(s.bg);
        lv_obj_set_size(body, tw, th);
        lv_obj_set_pos(body, cx - tw / 2, TANK_TOP);
        lv_obj_set_style_radius(body, 14, 0);
        lv_obj_set_style_bg_color(body, COL_EMPTY, 0);
        lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(body, COL_OUTLINE, 0);
        lv_obj_set_style_border_width(body, TANK_BORDER, 0);
        lv_obj_set_style_pad_all(body, TANK_PAD, 0);
        s.body[c] = body;
        const int iw = tw - 2 * (TANK_BORDER + TANK_PAD);
        s.inner_h[c] = th - 2 * (TANK_BORDER + TANK_PAD);

        // Level fill, grows up from the bottom of the inner area
        s.fill[c] = make_box(body);
        lv_obj_set_style_radius(s.fill[c], 8, 0);
        lv_obj_set_style_bg_color(s.fill[c], type_color(s.type[c]), 0);
        lv_obj_set_style_bg_opa(s.fill[c], LV_OPA_COVER, 0);
        lv_obj_set_size(s.fill[c], iw, 0);
        lv_obj_align(s.fill[c], LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_flag(s.fill[c], LV_OBJ_FLAG_HIDDEN);

        // Quarter marks (drawn over the fill)
        for (int q = 1; q <= 3; q++) {
            lv_obj_t* m = make_box(body);
            lv_obj_set_size(m, iw, 2);
            lv_obj_set_style_bg_color(m, COL_MARK, 0);
            lv_obj_set_style_bg_opa(m, LV_OPA_70, 0);
            lv_obj_align(m, LV_ALIGN_BOTTOM_MID, 0, -(s.inner_h[c] * q / 4));
        }

        s.last_pct[c] = -2;
        s.last_warn[c] = -1;
    }
}

// ─── Update ─────────────────────────────────────────────────────────────────
extern "C" void tanks_display_update(int n, const float levels[TANKS_MAX]) {
    if (n < 0 || n >= NUM_SCREENS) return;
    TanksScreen& s = t[n];
    if (!s.bg) return;
    const int warn = tanks_get_warn_pct(n);

    for (int c = 0; c < s.count; c++) {
        float v = levels[s.slot[c]];
        int pct = -1;
        if (!isnan(v)) {
            if (v < 0) v = 0;
            if (v > 1) v = 1;
            pct = (int)lroundf(v * 100.0f);
        }

        int is_warn = 0;
        if (pct >= 0 && warn > 0) {
            bool waste = (s.type[c] == T_WASTE || s.type[c] == T_BLACK);
            is_warn = waste ? (pct >= 100 - warn) : (pct <= warn);
        }

        if (pct == s.last_pct[c] && is_warn == s.last_warn[c]) continue;
        s.last_pct[c] = pct;
        s.last_warn[c] = is_warn;

        char buf[12];
        if (pct < 0) strcpy(buf, "--"); else snprintf(buf, sizeof(buf), "%d%%", pct);
        lv_label_set_text(s.pct[c], buf);
        lv_obj_set_style_text_color(s.pct[c], is_warn ? COL_WARN : lv_color_white(), 0);

        lv_coord_t h = (pct < 0) ? 0 : (lv_coord_t)(s.inner_h[c] * pct / 100);
        if (h <= 0) {
            lv_obj_add_flag(s.fill[c], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(s.fill[c], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_height(s.fill[c], h);
            lv_obj_align(s.fill[c], LV_ALIGN_BOTTOM_MID, 0, 0);
            lv_obj_set_style_bg_color(s.fill[c], is_warn ? COL_WARN : type_color(s.type[c]), 0);
        }
        lv_obj_set_style_border_color(s.body[c], is_warn ? COL_WARN : COL_OUTLINE, 0);
    }
}
