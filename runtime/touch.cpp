// Touch controls for phones, in the Monster Hunter style: bronze-rimmed dark discs with cream glyphs and the game's
// button letter on a small badge.
//   - left thumb: floating mode hides the idle stick and places it at the initial touch; fixed mode uses the saved
//     layout position. The knob follows the thumb inside the rim; a light tilt walks, and sliding past the rim runs
//     [Touch] AutoR optionally holds the native R there, only with the weapon sheathed; it never sends camera input
//   - one common layout in town, quests and every weapon: A / X attack buttons, R aim, B dodge,
//     Y sheathe, optional shoulders and six named combo buttons; no layout-cycle control
//   - while a menu of the game's is open (the pause menu, the item pouch, a shop, a yes / no: its windows are drawn
//     on layer 97, nvn/vulkan/exec.c touch_hud_menu), the left stick keeps the selected mode and moves the hunter. A
//     screen drag outside the controls moves the cursor with d-pad taps; the stick does not select menu entries
//     The visible buttons keep their layout and positions when menus open or close. A screen drag elsewhere also
//     moves the cursor, a step every so far, as a list on a phone
//     A tap on a recognized menu cell outside visible controls selects and confirms it; game buttons keep their presses.
//   - the game's own HUD, moved out of the thumbs' way (nvn/vulkan/exec.c): a tap on the item bar (bottom middle)
//     uses the item, a swipe on it turns the bar; a tap on a Hunter Art's panel (top right) performs it; a tap on the
//     target camera's icon enables the lock-on, then cycles the target (the camera keeps turning to the selected monster;
//     a controller's right stick click does the same, runtime/host_input.c)
//   - a bow's charge button (X for Type 1, R for Type 2) retains its native charge-and-drag aiming gesture
//   - hold a game button and drag to turn the camera while keeping that button pressed; bow charge, sticks,
//     d-pad and item selection keep their own gestures
//   - anywhere else: dragging turns the camera by the angle moved, as in a phone game (the hunt camera's own angles,
//     runtime/hle/mousecam.c; elsewhere as the right stick); a double tap centres it (L)
// Every control can be moved and resized (the layout editor: a long press on the settings button, or the settings
// menu's Controls page), kept in touch_layout_common.txt; named templates also store all six combo definitions.
// Fingers come from the host's main thread (touch_event, touch_input: runtime/host_input.c); the game thread draws
// (touch_draw, from runtime/overlay.cpp's frame); the render thread says where the moved HUD parts are
// (touch_hud_piece / touch_hud_frame). While the port's settings menu is open, fingers are its mouse.
// Shown while no controller is connected ([Touch] Controls = Auto), always (On) or never (Off).
#include <SDL3/SDL.h>

#include "perfstats.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>
#include <vector>

#include "imgui_internal.h"

#include "config.h"
extern "C" {
#include "../updater/updater.h"
uint64_t plat_now_ns(void);
extern volatile uint64_t g_town_ns;  // (hle/quickhunt.c: a town's walking-around update)
int weapon_drawn(void);  // (hle/weapon.c: 1 the weapon out, 0 sheathed, -1 not known)
#include "hle/input.h"
#include "hle/itembar.h"
#include "hle/menuptr.h"
#include "hle/mousecam.h"
SDL_Window *ui_window(void);
bool host_input_press(const char *button, unsigned frames);
}
#include "haptics.h"  // (a short tick on the phone when a control is pressed)
#include "overlay.h"
#include "settings_locale.h"
#include "touch.h"

extern "C" int presence_in_quest(void);

volatile int g_touch_hud;
volatile float g_touch_zone_dx[TZ_COUNT], g_touch_zone_dy[TZ_COUNT];

namespace {

const float PI = 3.14159265f;
#define B(x) (1ull << (x))

// ------------------------------------------------------------------ the controls and their default places
enum Ctl {
    C_ATTACK, C_DODGE, C_R, C_ZR, C_ZL, C_L, C_MENU, C_MAP, C_SETTINGS, C_SHEATHE, C_RUN, C_HEAVY, C_LIGHT, C_CORNER,
    C_HMINUS, C_R3, C_HDPAD, C_COMBO, C_COMBO_END = C_COMBO + TOUCH_COMBOS - 1,
    C_RFIRE, C_RSECOND, C_RAIM, C_RSPECIAL, C_RDODGE, C_RSHEATHE, C_AMMO_UP, C_AMMO_DOWN,  // (a bow's or a bowgun's)
    C_LAYOUT, C_DPAD_TOGGLE, C_STICK, C_RSTICK, C_RSTICK_TOGGLE, C_LOCK,  // append saved controls so existing keys keep their identities
    C_DPAD, C_MPILL, C_FX, C_FY, C_MINUS, C_ML, C_MR,  // (the menu layout's: saved d-pad and fixed face buttons)
    C_MZL, C_MZR,                                       // (and ZL / ZR beside L / R, when [Touch] ShowMenuZL / ZR say so)
    C_COUNT
};
const int C_LAID = C_LOCK + 1;
enum Icon { I_ATTACK, I_DODGE, I_SHIELD, I_BURST, I_TARGET_SELECT, I_CAMERA, I_MENU, I_MAP, I_GEAR, I_SHEATHE, I_RUN, I_STICK, I_DPAD,
            I_LETTER, I_MINUS, I_COMBO, I_SHOT, I_BOW, I_RELOAD, I_SCOPE, I_CROUCH, I_COATING, I_MELEE, I_GATHER, I_UP, I_DOWN, I_LOCK };

struct Def {
    const char *key, *name;  // in touch_layout.txt; in the layout editor
    Icon icon;
    const char *letter;      // the game's button, on the badge
    uint64_t buttons;
    bool right;              // placed from the screen's right edge (else from the left)
    float x, y, r;           // the default centre (screen heights from that edge and from the bottom) and radius (the
                             // attack pill: half its thickness; the stick: its base)
};
// The attack pill lies along the right thumb's arc (rising to the right, 40 degrees), both halves as far from the
// screen's corner; R (aim) by its lower end, beside the light attack; B (dodge) below it, in the corner; the small
// buttons on an arc above it; the menus in a column at the left edge, below the status
const Def DEFS[C_COUNT] = {
    {"attack", "Attack  A / X", I_ATTACK, "", 0, true, .255f, .27f, .085f},
    {"dodge", "Dodge  B", I_DODGE, "B", B(BTN_B), true, .10f, .12f, .056f},
    {"guard", "Aim  R", I_SCOPE, "R", B(BTN_R), true, .505f, .095f, .058f},
    {"zr", "Special  ZR", I_BURST, "ZR", B(BTN_ZR), true, .075f, .68f, .045f},
    {"target", "Target  ZL", I_TARGET_SELECT, "ZL", B(BTN_ZL), true, .19f, .70f, .045f},
    {"camera", "Camera  L", I_CAMERA, "L", B(BTN_L), true, .31f, .64f, .045f},
    {"menu", "Menu  +", I_MENU, "+", B(BTN_PLUS), false, .065f, .55f, .046f},
    {"map", "Left stick click", I_MAP, "L3", B(BTN_LSTICK), false, .065f, .43f, .046f},  // (the minimap on / off; the whole map:
                                                                                  // the game's menu, Y)
    {"settings", "Settings", I_GEAR, "", 0, false, .065f, .67f, .040f},
    // sheathe: Y with the weapon out (sheathed, Y uses the item: the item bar's tap); left of the pill's upper half
    {"sheathe", "Sheathe  Y", I_SHEATHE, "Y", B(BTN_Y), true, .44f, .44f, .046f},
    {"run", "Run", I_RUN, "", 0, false, .29f, .52f, .044f},  // (not shown: the stick's rim runs; kept for the file's order)
    // the attack buttons as three of their own (STYLE_SEPARATE), and as one band round the screen's corner (STYLE_CORNER:
    // x, y the band's outer edge from the screen's edges, r the radius of its middle line at the bend)
    {"heavy", "Heavy attack  A", I_ATTACK, "A", B(BTN_A), true, .16f, .33f, .078f},
    {"light", "Light attack  X", I_ATTACK, "X", B(BTN_X), true, .34f, .17f, .078f},
    {"corner", "Attack and guard", I_ATTACK, "", 0, true, .03f, .03f, .26f},
    // off by default, like ZL, ZR, L and L3 ([Touch] Show*): the game's buttons a hunt can do without
    {"minus_hunt", "Minus  -", I_MINUS, "-", B(BTN_MINUS), false, .18f, .67f, .046f},
    {"r3", "Right stick click", I_LETTER, "R3", B(BTN_RSTICK), true, .075f, .56f, .045f},
    {"dpad_hunt", "D-pad", I_DPAD, "", 0, false, .33f, .60f, .105f},
    // the player's own ([Touch] Combo1..): what they press and their label are in the settings
    {"combo1", "", I_COMBO, "", 0, true, .60f, .30f, .052f},
    {"combo2", "", I_COMBO, "", 0, true, .60f, .44f, .052f},
    {"combo3", "", I_COMBO, "", 0, true, .60f, .58f, .052f},
    {"combo4", "", I_COMBO, "", 0, true, .73f, .30f, .052f},
    {"combo5", "", I_COMBO, "", 0, true, .73f, .44f, .052f},
    {"combo6", "", I_COMBO, "", 0, true, .73f, .58f, .052f},
    // a bow's or a bowgun's (their buttons: ranged_buttons): the shot large under the thumb, the rest in an arc round it,
    // the dodge in the corner, the ammo arrows beside the item bar
    {"fire", "Fire / shoot", I_SHOT, "", 0, true, .215f, .26f, .115f},
    {"second", "Reload / melee", I_RELOAD, "", 0, true, .365f, .13f, .07f},
    {"aim", "R", I_SCOPE, "R", B(BTN_R), true, .415f, .29f, .07f},
    {"rspecial", "Crouching fire / coating", I_CROUCH, "", 0, true, .33f, .445f, .058f},
    {"rdodge", "Dodge  B", I_DODGE, "B", B(BTN_B), true, .085f, .10f, .056f},
    {"rsheathe", "Sheathe  Y", I_SHEATHE, "Y", B(BTN_Y), true, .175f, .47f, .046f},
    {"ammo_up", "Next ammo", I_UP, "", 0, true, .94f, .44f, .05f},
    {"ammo_down", "Previous ammo", I_DOWN, "", 0, true, .94f, .28f, .05f},
    {"weapon_layout", "Weapon layout", I_LETTER, "GS", 0, false, .08f, .12f, .046f},
    {"dpad_toggle", "D-pad visibility", I_DPAD, "", 0, false, .18f, .79f, .043f},
    {"stick", "Movement", I_STICK, "", 0, false, .29f, .27f, .115f},
    {"right_stick", "Right stick", I_STICK, "", 0, true, .29f, .22f, .115f},
    {"right_stick_toggle", "Right stick visibility", I_STICK, "", 0, false, .52f, .90f, .043f},
    {"lock", "Lock large monster", I_LOCK, "", 0, true, .20f, .50f, .048f},
    // the menu layout's (the d-pad uses dpad_hunt's saved position)
    {"dpad", "D-pad", I_DPAD, "", 0, false, 0, 0, .145f},
    {"menu_pill", "Confirm and back", I_ATTACK, "", 0, true, 0, 0, .085f},
    {"x", "X", I_LETTER, "X", B(BTN_X), true, 0, 0, .05f},
    {"y", "Y", I_LETTER, "Y", B(BTN_Y), true, 0, 0, .05f},
    {"minus", "Minus  -", I_MINUS, "-", B(BTN_MINUS), false, 0, 0, .046f},
    {"ml", "L", I_LETTER, "L", B(BTN_L), true, 0, 0, .044f},  // (the shoulders: tabs in the item box, the shops)
    {"mr", "R", I_LETTER, "R", B(BTN_R), true, 0, 0, .044f},
    {"mzl", "ZL", I_LETTER, "ZL", B(BTN_ZL), true, 0, 0, .044f},  // (sections and more information: the item box, the smithy)
    {"mzr", "ZR", I_LETTER, "ZR", B(BTN_ZR), true, 0, 0, .044f},
};
// which layout a control belongs to: the hunt's (the pill, B, the map, the stick), the menus' (the d-pad, the diamond,
// Minus), or both
enum { STYLE_PILL, STYLE_SEPARATE, STYLE_CORNER, STYLE_COUNT };  // how the attacks and the guard are laid out
const int STYLE_CLASSIC = STYLE_COUNT;  // separate from the four legacy layouts' three attack styles
std::atomic<int> g_style{STYLE_PILL};                            // (Layout.style, for every thread)
std::atomic<int> g_right_stick_visible{0};
std::atomic<bool> g_virtual_right_stick_active{false};
std::atomic<int> g_ranged{0};     // the active profile's ranged controls: weapon profile in a quest, preset outside it
std::atomic<int> g_bow_type{0};   // the game's Bow Controls: 0 X draws, 1 R draws
const int PROFILE_WEAPON[TOUCH_WEAPON_LAYOUTS] = {0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
const int UNIVERSAL_LAYOUT = TOUCH_UNIVERSAL_PROFILE;
const int RESERVED_LAYOUT_BASE = UNIVERSAL_LAYOUT + 1, RESERVED_LAYOUT_COUNT = 4;
const int LAYOUT_SLOTS = RESERVED_LAYOUT_BASE + RESERVED_LAYOUT_COUNT;
bool reserved_layout(int slot) { return slot >= RESERVED_LAYOUT_BASE && slot < LAYOUT_SLOTS; }
/* The configured combo, falling back to the built-in defaults when the slot is empty. Weapon layouts
   get their own set (config_store's table); the universal and reserved layouts play the Charge Blade
   chord set (X+A / R+X / R+A) so a weapon with two-button inputs is never without them. */
uint32_t live_combo_or_default(int profile, int index);
uint32_t live_combo_or_default(int profile, int index) {
    if (index < 0 || index >= TOUCH_COMBOS) return 0;
    const uint32_t v = config_live_touch_combo(profile, index);
    if (v) return v;
    // An empty slot ALWAYS gets the Charge Blade chords. The live profile is a global atomic that
    // spends most of its life at 0 even while the universal layout is drawn, so limiting the fallback
    // to UNIVERSAL_LAYOUT made the buttons vanish in exactly that state. Player rebinds still win.
    static const uint32_t cb[6] = {5, 132, 129, 0, 0, 0};  // X+A, R+X, R+A
    return cb[index];
}
bool fixed_quest_attack_style(int profile) {
    if (profile < 0 || profile >= TOUCH_WEAPON_LAYOUTS) return false;
    int weapon = PROFILE_WEAPON[profile];
    return weapon != 4 && weapon != 6 && weapon != 10;  // bowguns and bow keep their ranged controls
}
int ranged_profile(int profile) {
    int weapon = profile >= 0 && profile < TOUCH_WEAPON_LAYOUTS ? PROFILE_WEAPON[profile] : 0;
    return weapon == 10 ? WEAPON_BOW : weapon == 4 || weapon == 6 ? WEAPON_BOWGUN : 0;
}
int legacy_ranged_profile(int mode) { return mode == 3 ? WEAPON_BOWGUN : 0; }
int legacy_style(int mode) { return mode < STYLE_COUNT ? mode : STYLE_PILL; }
int ranged_layout_profile(int profile) {
    if (profile >= TOUCH_WEAPON_LAYOUTS && profile < TOUCH_UNIVERSAL_PROFILE)
        return config_live_touch_show(TB_RANGED) ? legacy_ranged_profile(profile - TOUCH_WEAPON_LAYOUTS) : 0;
    return config_live_touch_show(TB_RANGED) ? ranged_profile(profile) : 0;
}
bool is_ranged(int i) { return i >= C_RFIRE && i <= C_AMMO_DOWN; }
bool is_ammo(int i) { return i == C_AMMO_UP || i == C_AMMO_DOWN; }
int show_setting(int i) {  // the [Touch] Show* a control follows (the settings button has none: it is the way back to them)
    switch (i) {
    case C_ATTACK: case C_HEAVY: case C_LIGHT: case C_CORNER: case C_MPILL: case C_FX: return TB_ATTACKS;
    case C_DODGE: case C_RDODGE: return TB_DODGE;
    case C_RFIRE: return TB_FIRE;
    case C_RSECOND: return TB_SECOND;
    case C_RAIM: return TB_GUARD;
    case C_RSPECIAL: return TB_RSPECIAL;
    case C_AMMO_UP: case C_AMMO_DOWN: return TB_AMMO;
    case C_RSHEATHE: case C_FY: return TB_SHEATHE;
    case C_R: case C_MR: return TB_GUARD;
    case C_SHEATHE: return TB_SHEATHE;
    case C_MENU: return TB_PLUS;
    case C_HMINUS: case C_MINUS: return TB_MINUS;
    case C_HDPAD: case C_DPAD: return TB_DPAD;
    case C_L: case C_ML: return TB_L;
    case C_ZL: return TB_ZL;
    case C_ZR: return TB_ZR;
    case C_MZL: return TB_MENU_ZL;
    case C_MZR: return TB_MENU_ZR;
    case C_MAP: return TB_L3;
    case C_R3: return TB_R3;
    case C_STICK: return TB_STICK;
    default: return -1;
    }
}
bool is_combo(int i) { return i >= C_COMBO && i <= C_COMBO_END; }
bool is_tab(int i) { return i == C_ML || i == C_MR || i == C_MZL || i == C_MZR; }  // (the menu's shoulders, drawn as tabs)
bool is_dpad(int i) { return i == C_DPAD || i == C_HDPAD; }
bool classic_control(int i) {
    return i == C_HEAVY || i == C_LIGHT || i == C_DODGE || i == C_SHEATHE || i == C_R || i == C_L ||
           i == C_ZL || i == C_ZR || i == C_MENU || i == C_HMINUS || i == C_MAP || i == C_R3 ||
           i == C_HDPAD || i == C_DPAD_TOGGLE || i == C_STICK || i == C_RSTICK_TOGGLE || i == C_LOCK || i == C_SETTINGS || is_combo(i);
}
bool in_mode(int i, bool menu, bool in_quest, int ranged = -1) {
    if (is_ammo(i)) return in_quest && !menu && config_live_touch_show(TB_AMMO) && weapon_ranged(weapon_hunter());
    if (i == C_LAYOUT || is_ranged(i)) return false;
    if (i == C_LOCK) return in_quest;
    if (i == C_RSTICK_TOGGLE) return true;
    if (i == C_RSTICK) return g_right_stick_visible.load();
    int show = show_setting(i);
    if (show >= 0 && !config_live_touch_show(show)) return false;
    // Show only combos that actually have a mask. live_combo_or_default covers both the file's
    // combo_mask and the built-in weapon defaults, so empty slots stay hidden instead of showing
    // unusable empty buttons.
    if (is_combo(i)) return live_combo_or_default(config_live_touch_profile(), i - C_COMBO) != 0;
    if (g_style.load() == STYLE_CLASSIC) return classic_control(i);
    if (ranged < 0) ranged = g_ranged.load();
    // Menu detection still controls cursor gestures and lock-on, never the visible buttons or their positions.
    menu = false;
    // (no run button: the thumb past the stick's rim runs; what a hunt can do without is off until asked for: [Touch] Show*)
    if (i == C_RUN) return false;
    if (i == C_DPAD_TOGGLE) return true;
    if (i == C_HDPAD) return !menu;
    if (i == C_DPAD) return menu;
    if (i == C_MPILL) return menu && config_live_touch_show(TB_DODGE);
    if (i == C_MZL || i == C_MZR) return menu && config_live_touch_show(show_setting(i));  // (asked for only)
    if (i == C_MINUS) return menu && config_live_touch_show(TB_MINUS);
    if (i > C_DPAD) return menu;
    if (menu) return i == C_MENU || i == C_SETTINGS || i == C_STICK ||
                     (i == C_HEAVY && !config_live_touch_show(TB_DODGE)) ||
                     (i == C_DODGE && !config_live_touch_show(TB_ATTACKS));
    if (is_ranged(i) ? !ranged : ranged && (i == C_ATTACK || i == C_HEAVY || i == C_LIGHT || i == C_CORNER ||
                                                              i == C_DODGE || i == C_SHEATHE))
        return false;
    int style = g_style.load();
    if (i == C_ATTACK) return style == STYLE_PILL || (style == STYLE_CORNER && !config_live_touch_show(TB_GUARD));
    if (i == C_HEAVY || i == C_LIGHT) return style == STYLE_SEPARATE;
    if (i == C_CORNER) return style == STYLE_CORNER && config_live_touch_show(TB_GUARD);
    if (i == C_R) return !ranged && (style != STYLE_CORNER || !config_live_touch_show(TB_ATTACKS));
    return true;
}
bool in_editor(int i, bool in_quest, int profile) {
    if (profile < 0) return false;
    if (i == C_LOCK) return true;
    if (i == C_RSTICK || i == C_RSTICK_TOGGLE) return true;
    if (i == C_HDPAD) return config_live_touch_controls() != TOUCH_OFF && config_live_touch_show(TB_DPAD);
    if (is_combo(i)) return live_combo_or_default(profile, i - C_COMBO) != 0;
    if (g_style.load() == STYLE_CLASSIC) return in_mode(i, false, in_quest, 0);
    return in_mode(i, false, in_quest, ranged_layout_profile(profile));
}
const ImVec2 PILL_U(.766f, -.643f);  // the pill's axis on the screen (y down): up and to the right
const float PILL_HALF = 1.9f;        // its half length, in its radii
const float PILL_SEAM = .17f;        // the seam's half width (both buttons), in half lengths
const float TAB_W = 1.75f, TAB_H = .85f;  // the menu's L and R tabs: half their width and height, in their radius
const uint64_t PILL_BUTTONS[4] = {B(BTN_A), B(BTN_X), B(BTN_X) | B(BTN_A), B(BTN_R)};  // the upper half (heavy), the
                                                                 // lower (light), the seam (both); the corner's guard
// The corner band, from its left end along the bottom, round the bend, up the right edge; in its bend's radius r:
const float BAND_T = .365f;     // its half thickness
const float BAND_LEFT = 1.15f;  // the straight part along the bottom
const float BAND_UP = .96f;     // the straight part up the side
const float BAND_LEN = BAND_LEFT + PI * .5f + BAND_UP;
// where its buttons end, in parts of its length: the guard, the light attack, the seam (both attacks), the heavy attack
const float BAND_GUARD = .30f, BAND_SEAM0 = .63f, BAND_SEAM1 = .69f;
const float KNOB = .45f;             // the stick's knob, in its base's radius
const float CAMERA_COUNTS = 1150.0f; // mouse counts for a drag the screen's height (hle/mousecam.c: 0.08 degrees each)
const uint64_t MS = 1000000ull;
// What a control of the ranged layout presses. Out, a bowgun: A fires, X reloads, R aims (a tap the scope, held the quick
// aim), X + A crouching fire; a bow: the game's Bow Controls say which of X and R draws (held, let go it shoots).
// The separate R control stays the native R in every state; A is bow melee, X + A its coating. Sheathed the large button brings the weapon out (X: R
// would run) and the smaller one does what A does then: gather, carve, talk
uint64_t ranged_buttons(int c, int drawn, int ranged) {
    bool bow = ranged == WEAPON_BOW, type2 = g_bow_type.load() != 0, out = drawn == 1;
    switch (c) {
    case C_RFIRE: return !out ? B(BTN_X) : !bow ? B(BTN_A) : type2 ? B(BTN_R) : B(BTN_X);
    case C_RSECOND: return !out || bow ? B(BTN_A) : B(BTN_X);
    case C_RAIM: return B(BTN_R);
    case C_RSPECIAL: return B(BTN_X) | B(BTN_A);
    default: return DEFS[c].buttons;
    }
}

const int ICON_CONTROLS[TOUCH_ICON_BUTTON_COUNT] = {
    C_HEAVY, C_LIGHT, C_DODGE, C_SHEATHE, C_R, C_L, C_ZL, C_ZR, C_MENU, C_HMINUS, C_MAP, C_R3,
    C_HDPAD, C_DPAD_TOGGLE, C_STICK, C_SETTINGS, C_COMBO, C_COMBO+1, C_COMBO+2, C_COMBO+3, C_COMBO+4, C_COMBO+5,
    C_AMMO_UP, C_AMMO_DOWN, C_LOCK
};
const struct { Icon icon; const char *name; } BUILTIN_ICONS[] = {
    {I_ATTACK, "Sword"}, {I_DODGE, "Dodge"}, {I_SHIELD, "Shield"}, {I_BURST, "Burst"},
    {I_TARGET_SELECT, "Target"}, {I_CAMERA, "Camera"}, {I_MENU, "Menu"}, {I_MAP, "Map"},
    {I_GEAR, "Settings"}, {I_SHEATHE, "Sheathe"}, {I_RUN, "Run"}, {I_SCOPE, "Crosshair"},
    {I_SHOT, "Shot"}, {I_BOW, "Bow"}, {I_LOCK, "Lock"}
};
const int BUILTIN_ICON_COUNT = sizeof BUILTIN_ICONS / sizeof BUILTIN_ICONS[0];
struct IconChoice { int choice; char hash[TOUCH_ICON_HASH_SIZE]; };
bool icon_hash_valid(const char *hash) {
    if (!hash || strlen(hash) != 64) return false;
    for (int i = 0; i < 64; ++i)
        if (!((hash[i] >= '0' && hash[i] <= '9') || (hash[i] >= 'a' && hash[i] <= 'f'))) return false;
    return true;
}
// Only this bounded, decoded format crosses into native rendering. Paths never come from a template.
bool load_icon_pixels(const char *hash, std::vector<unsigned char> &pixels, int *width, int *height) {
    if (!icon_hash_valid(hash)) return false;
    char path[96];
    snprintf(path, sizeof path, "touch_icons/%s.rgba", hash);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char header[8];
    bool ok = fread(header, 1, sizeof header, f) == sizeof header && !memcmp(header, "TICO", 4);
    int w = ok ? header[4] | header[5] << 8 : 0, h = ok ? header[6] | header[7] << 8 : 0;
    ok = ok && w >= 1 && w <= 128 && h >= 1 && h <= 128;
    if (ok) {
        pixels.resize((size_t)w * h * 4);
        ok = fread(pixels.data(), 1, pixels.size(), f) == pixels.size() && fgetc(f) == EOF && !ferror(f);
    }
    fclose(f);
    if (ok) {
        Sha256 sha;
        char digest[65];
        sha256_init(&sha);
        sha256_update(&sha, header, sizeof header);
        sha256_update(&sha, pixels.data(), pixels.size());
        sha256_hex(&sha, digest);
        ok = !strcmp(hash, digest);
    }
    if (ok) *width = w, *height = h;
    else pixels.clear();
    return ok;
}

struct Layout {
    float x[C_COUNT], y[C_COUNT], scale[C_COUNT];
    float zx[TZ_COUNT], zy[TZ_COUNT];  // the moved HUD parts' offsets (canvas units: g_touch_zone_dx / dy)
    float editor_x, editor_y;         // toolbar position within the available screen travel (0..1)
    int style;                         // STYLE_*
    int weapon_profile;                // reserved slots bind to one of the original 15 weapons
    IconChoice icons[C_LAID];           // zero-initialized legacy layouts keep their original faces
};
bool from_right(const Layout &l, int i) {
    return DEFS[i].right && !(l.style == STYLE_CLASSIC && (i == C_L || i == C_ZL));
}
void migrate_ranged_guard(Layout &l, int profile) {
    if (l.style == STYLE_CLASSIC || (!ranged_profile(l.weapon_profile) && profile != TOUCH_WEAPON_LAYOUTS + 3)) return;
    // R was hidden in ranged layouts; its old default overlaps the lower ammo arrow.
    if (l.x[C_R] == DEFS[C_R].x && l.y[C_R] == DEFS[C_R].y && l.scale[C_R] == 1.0f)
        l.x[C_R] = .58f, l.y[C_R] = .78f;
}
const char *const ZONE_KEY[TZ_COUNT] = {"hud_items", "hud_arts", "hud_target", "hud_map"};
void migrate_common_ammo(Layout &l) {
    // Previously hidden common arrows used positions occupied by the combo grid and R.
    // Move only the untouched old defaults; saved custom placements remain independent.
    for (int c : {C_AMMO_UP, C_AMMO_DOWN})
        if (l.x[c] == .56f && l.y[c] == (c == C_AMMO_UP ? .30f : .13f) && l.scale[c] == 1.0f)
            l.x[c] = DEFS[c].x, l.y[c] = DEFS[c].y;
}
Layout defaults(int profile) {
    Layout l = {};
    l.editor_x = .5f;
    l.weapon_profile = profile < TOUCH_WEAPON_LAYOUTS ? profile : -1;
    for (int i = 0; i < C_COUNT; i++) l.x[i] = DEFS[i].x, l.y[i] = DEFS[i].y, l.scale[i] = 1.0f;  // (the menu layout's: unused)
    if (fixed_quest_attack_style(profile)) l.style = STYLE_SEPARATE;
    if (profile >= TOUCH_WEAPON_LAYOUTS && profile < TOUCH_WEAPON_LAYOUTS + STYLE_COUNT)
        l.style = profile - TOUCH_WEAPON_LAYOUTS;
    if (profile == UNIVERSAL_LAYOUT) {
        l.style = STYLE_CLASSIC;
        static const struct { int ctl; float x, y; } positions[] = {
            {C_HEAVY, .13f, .54f}, {C_LIGHT, .27f, .69f}, {C_DODGE, .27f, .40f}, {C_SHEATHE, .41f, .54f},
            {C_L, .12f, .84f}, {C_ZL, .30f, .84f}, {C_R, .12f, .84f}, {C_ZR, .30f, .84f},
            {C_HMINUS, .58f, .89f}, {C_MENU, .74f, .89f}, {C_MAP, .12f, .42f}, {C_R3, .56f, .22f},
            {C_HDPAD, .43f, .60f}, {C_DPAD_TOGGLE, .18f, .70f}, {C_STICK, .29f, .22f}, {C_RSTICK, .29f, .22f}
        };
        for (const auto &p : positions) l.x[p.ctl] = p.x, l.y[p.ctl] = p.y;
        l.scale[C_HEAVY] = l.scale[C_LIGHT] = .78f;
    }
    migrate_ranged_guard(l, profile);
    return l;
}
const Layout MENU_LAYOUT = defaults(0);
void publish_zones(const Layout &l) {  // (to the render thread)
    for (int k = 0; k < TZ_COUNT; k++) g_touch_zone_dx[k] = l.zx[k], g_touch_zone_dy[k] = l.zy[k];
}
void layout_path(int profile, char *path, size_t size) {
    if (profile == UNIVERSAL_LAYOUT) snprintf(path, size, "touch_layout_universal.txt");
    else if (profile == 0) snprintf(path, size, "touch_layout.txt");
    else snprintf(path, size, "touch_layout_%02d.txt", profile);
}

bool load_layout(Layout *l, int profile) {
    *l = defaults(profile);
    char path[40];
    layout_path(profile, path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[160], key[32];
    float x, y, s;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%31s %f %f %f", key, &x, &y, &s) == 4)
        {
            for (int i = 0; i < C_LAID; i++)
                if (!strcmp(key, DEFS[i].key) && x > 0 && x < 4 && y > 0 && y < 1 && s >= .4f && s <= 2.5f)
                    l->x[i] = x, l->y[i] = y, l->scale[i] = s;
            for (int k = 0; k < TZ_COUNT; k++)
                if (!strcmp(key, ZONE_KEY[k]) && fabsf(x) <= 1400 && fabsf(y) <= 800) l->zx[k] = x, l->zy[k] = y;
            if (!strcmp(key, "attack_style") && x >= 0 && x <= STYLE_CLASSIC && x == (int)x) l->style = (int)x;
            if (reserved_layout(profile) && !strcmp(key, "weapon_profile") && x >= 0 && x < TOUCH_WEAPON_LAYOUTS && x == (int)x)
                l->weapon_profile = (int)x;
        }
    fclose(f);
    if (profile == UNIVERSAL_LAYOUT) l->style = STYLE_CLASSIC;
    else if (fixed_quest_attack_style(l->weapon_profile) && (!reserved_layout(profile) || l->style != STYLE_CLASSIC))
        l->style = STYLE_SEPARATE;
    migrate_ranged_guard(*l, profile);
    if (l->style == STYLE_CLASSIC && l->x[C_DPAD_TOGGLE] == DEFS[C_DPAD_TOGGLE].x &&
        l->y[C_DPAD_TOGGLE] == DEFS[C_DPAD_TOGGLE].y && l->scale[C_DPAD_TOGGLE] == 1.0f)
        l->y[C_DPAD_TOGGLE] = .70f;
    return true;
}

bool commit_layout_file(const char *temp, const char *path) {
#ifdef _WIN32
    return SDL_RenamePath(temp, path);
#else
    // Android SDL prefixes relative paths with internal storage; fopen uses the game's working directory.
    return rename(temp, path) == 0;
#endif
}

bool save_layout_file(const Layout &l, const char *path, const char *name = nullptr, const Config *combos = nullptr) {
    char temp[64];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    if (!f) { fprintf(stderr, "[touch] could not save %s\n", path); return false; }
    fprintf(f, "layout_version 7\n");
    if (name) fprintf(f, "template_name %s\n", name);
    fprintf(f, "# touch controls: name, centre (screen heights from its edge and the bottom), size\n");
    for (int i = 0; i < C_LAID; i++) fprintf(f, "%s %.4f %.4f %.3f\n", DEFS[i].key, l.x[i], l.y[i], l.scale[i]);
    for (int i : ICON_CONTROLS)
        fprintf(f, "icon %s %d %s\n", DEFS[i].key, l.icons[i].choice,
                l.icons[i].choice == -1 ? l.icons[i].hash : "-");
    fprintf(f, "# the game's HUD parts moved for touch: name, offset from their place (the game's 1280x720 units), 1\n");
    for (int k = 0; k < TZ_COUNT; k++) fprintf(f, "%s %.1f %.1f 1\n", ZONE_KEY[k], l.zx[k], l.zy[k]);
    fprintf(f, "editor_panel %.4f %.4f 1\n", l.editor_x, l.editor_y);
    fprintf(f, "attack_style %d 0 1\n", l.style);
    if (combos) for (int i = 0; i < TOUCH_COMBOS; ++i) {
        fprintf(f, "combo_mask %d %u\n", i + 1, config_combo_mask(combos->touch_weapon_combo[UNIVERSAL_LAYOUT][i]));
        fprintf(f, "combo_pad %d %d\n", i + 1, combos->touch_weapon_combo_pad[UNIVERSAL_LAYOUT][i]);
        fprintf(f, "combo_name %d %s\n", i + 1, combos->touch_combo_name[i]);
    }
    bool ok = fflush(f) == 0 && !ferror(f);
    if (fclose(f)) ok = false;
    if (ok) ok = commit_layout_file(temp, path);
    if (!ok) { remove(temp); fprintf(stderr, "[touch] could not save %s; previous file kept\n", path); return false; }
    fprintf(stderr, "[touch] layout saved (%s)\n", path);
    return true;
}

const int COMMON_BASE = TOUCH_WEAPON_LAYOUTS + 1;
const char *const COMMON_PATH = "touch_layout_common.txt";

bool template_name_valid(const char *name) {
    if (!name || !*name || strlen(name) >= TOUCH_TEMPLATE_NAME_MAX) return false;
    bool visible = false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (*p < 32 || *p == 127) return false;
        if (*p != ' ') visible = true;
    }
    return visible;
}

bool load_layout_file(Layout *out, const char *path, char *name = nullptr, Config *combos = nullptr) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    Layout layout = defaults(COMMON_BASE);
    bool controls[C_LAID] = {}, zones[TZ_COUNT] = {}, icons[C_LAID] = {}, named = false, invalid_icon = false;
    bool editor_present = false, invalid_editor = false;
    int version = 0;
    bool masks[TOUCH_COMBOS] = {}, pads[TOUCH_COMBOS] = {}, names[TOUCH_COMBOS] = {};
    char line[160], key[32], stored_name[TOUCH_TEMPLATE_NAME_MAX] = {};
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "layout_version 1")) { version = 1; continue; }
        if (!strcmp(line, "layout_version 2")) { version = 2; continue; }
        if (!strcmp(line, "layout_version 3")) { version = 3; continue; }
        if (!strcmp(line, "layout_version 4")) { version = 4; continue; }
        if (!strcmp(line, "layout_version 5")) { version = 5; continue; }
        if (!strcmp(line, "layout_version 6")) { version = 6; continue; }
        if (!strcmp(line, "layout_version 7")) { version = 7; continue; }
        if (!strncmp(line, "icon ", 5)) {
            int choice;
            char hash[65], extra;
            bool matched = false;
            if (sscanf(line, "icon %31s %d %64s %c", key, &choice, hash, &extra) == 3 &&
                ((choice == -1 && icon_hash_valid(hash)) || (choice >= 0 && choice <= BUILTIN_ICON_COUNT && !strcmp(hash, "-")))) {
                for (int i : ICON_CONTROLS) if (!strcmp(key, DEFS[i].key) && !icons[i]) {
                    layout.icons[i].choice = choice;
                    if (choice == -1) SDL_strlcpy(layout.icons[i].hash, hash, sizeof layout.icons[i].hash);
                    icons[i] = matched = true;
                }
            }
            if (!matched) invalid_icon = true;
            continue;
        }
        if (!strncmp(line, "template_name ", 14)) {
            named = template_name_valid(line + 14);
            if (named) SDL_utf8strlcpy(stored_name, line + 14, sizeof stored_name);
            continue;
        }
        int index, at = 0, pad;
        unsigned mask;
        char extra;
        if (combos && sscanf(line, "combo_mask %d %u %c", &index, &mask, &extra) == 2 &&
                index >= 1 && index <= TOUCH_COMBOS && mask <= 0xffff) {
            char binding[128];
            config_combo_text(mask, binding, sizeof binding);
            if (strlen(binding) < sizeof combos->touch_weapon_combo[0][0]) {
                SDL_strlcpy(combos->touch_weapon_combo[UNIVERSAL_LAYOUT][index - 1], binding,
                            sizeof combos->touch_weapon_combo[0][0]);
                masks[index - 1] = true;
            }
            continue;
        }
        if (combos && sscanf(line, "combo_pad %d %d %c", &index, &pad, &extra) == 2 &&
                index >= 1 && index <= TOUCH_COMBOS) {
            combos->touch_weapon_combo_pad[UNIVERSAL_LAYOUT][index - 1] = pad;
            pads[index - 1] = true;
            continue;
        }
        // Consume the writer's one separator; all remaining spaces belong to the name.
        if (combos && sscanf(line, "combo_name %d%n", &index, &at) == 1 && at > 0 && line[at] == ' ' &&
                index >= 1 && index <= TOUCH_COMBOS && strlen(line + at + 1) < TOUCH_COMBO_NAME_MAX) {
            SDL_utf8strlcpy(combos->touch_combo_name[index - 1], line + at + 1, TOUCH_COMBO_NAME_MAX);
            names[index - 1] = true;
            continue;
        }
        float x, y, scale;
        if (sscanf(line, "%31s", key) != 1) continue;
        if (!strcmp(key, "hud_map") || !strcmp(key, "editor_panel")) {
            bool panel = !strcmp(key, "editor_panel");
            bool valid = sscanf(line, "%31s %f %f %f %c", key, &x, &y, &scale, &extra) == 4 &&
                         std::isfinite(x) && std::isfinite(y) && scale == 1.0f;
            if (panel) {
                valid = valid && !editor_present && x >= 0 && x <= 1 && y >= 0 && y <= 1;
                if (valid) layout.editor_x = x, layout.editor_y = y, editor_present = true;
            } else {
                valid = valid && !zones[TZ_MAP] && fabsf(x) <= 1400 && fabsf(y) <= 800;
                if (valid) layout.zx[TZ_MAP] = x, layout.zy[TZ_MAP] = y, zones[TZ_MAP] = true;
            }
            invalid_editor |= !valid;
            continue;
        }
        if (sscanf(line, "%31s %f %f %f", key, &x, &y, &scale) != 4) continue;
        for (int i = 0; i < C_LAID; ++i)
            if (!strcmp(key, DEFS[i].key) && x > 0 && x < 4 && y > 0 && y < 1 && scale >= .4f && scale <= 2.5f) {
                layout.x[i] = x, layout.y[i] = y, layout.scale[i] = scale;
                controls[i] = true;
            }
        for (int i = 0; i < TZ_COUNT; ++i)
            if (!strcmp(key, ZONE_KEY[i]) && fabsf(x) <= 1400 && fabsf(y) <= 800) {
                layout.zx[i] = x, layout.zy[i] = y;
                zones[i] = true;
            }
    }
    bool ok = !ferror(f) && version && !invalid_icon && !invalid_editor && (!name || named);
    fclose(f);
    for (int i = 0; i < C_LAID; ++i)
        if (version >= 5 || i < C_RSTICK_TOGGLE) ok = ok && controls[i];
    for (int k = 0; k < TZ_MAP; ++k) ok = ok && zones[k];
    if (version >= 4) ok = ok && zones[TZ_MAP] && editor_present;
    if (version >= 2) for (int i : ICON_CONTROLS) {
        if (i == C_LOCK && version < 5) continue;
        if (version >= 3 || !is_ammo(i)) ok = ok && icons[i];
    }
    if (combos) {
        for (int i = 0; i < TOUCH_COMBOS; ++i) ok = ok && masks[i] && pads[i] && names[i];
        char error[192];
        ok = ok && config_validate(combos, error, sizeof error);
    }
    if (!ok) return false; // A truncated or corrupt snapshot must not silently overwrite a valid layout.
    if (version < 3) migrate_common_ammo(layout);
    *out = layout;
    if (name) SDL_utf8strlcpy(name, stored_name, TOUCH_TEMPLATE_NAME_MAX);
    return true;
}

void load_common_layout(Layout *layout) {
    *layout = defaults(COMMON_BASE);
    FILE *f = fopen(COMMON_PATH, "r");
    if (f) {
        fclose(f);
        load_layout_file(layout, COMMON_PATH);
    } else {
        load_layout(layout, COMMON_BASE); // Import the former town melee geometry without overwriting old files.
        migrate_common_ammo(*layout);
    }
    layout->style = STYLE_SEPARATE;
    layout->weapon_profile = -1;
}

void template_path(int slot, char *path, size_t size) {
    snprintf(path, size, "touch_template_%02d.txt", slot + 1);
}

struct Geo {
    ImVec2 c;
    float r;
};
Geo place(const Layout &l, int i, float w, float h) {
    const Def &d = DEFS[i];
    if (i == C_DPAD) return place(l, C_HDPAD, w, h);
    if (i == C_MINUS) return {place(MENU_LAYOUT, C_MAP, w, h).c, d.r * MENU_LAYOUT.scale[C_MAP] * h};
    if (i == C_CORNER) {  // (c: the centre of its bend; a larger band stays against the edges)
        float r = d.r * l.scale[i] * h, in = r * (1 + BAND_T);
        return {ImVec2(w - l.x[i] * h - in, h - l.y[i] * h - in), r};
    }
    if (i == C_MPILL) return place(MENU_LAYOUT, C_ATTACK, w, h);
    if (i == C_FX || i == C_FY || i == C_ML || i == C_MR || i == C_MZL || i == C_MZR) {  // round the pill, where dodge and
        Geo g = place(MENU_LAYOUT, C_ATTACK, w, h);  // guard are in a hunt, and tabs above it, below the game's windows at the top right
        float k = MENU_LAYOUT.scale[C_ATTACK], r = d.r * MENU_LAYOUT.scale[i] * h;
        int n = i == C_FX ? 0 : i == C_FY ? 1 : i == C_ML ? 2 : i == C_MR ? 3 : i == C_MZL ? 4 : 5;
        // (ZL a tab's width left of L; ZR right above R, as on the controller: ZL / ZR beyond L / R)
        static const float ox[6] = {.155f, -.25f, -.215f, .16f, -.37f, .16f}, oy[6] = {.15f, .175f, -.13f, -.25f, -.13f, -.355f};
        float mx = n >= 2 ? r * 1.8f : r * 1.1f, my = r * 1.1f;  // (a pill moved to an edge: they stay on the screen)
        return {ImVec2(std::clamp(g.c.x + ox[n] * k * h, mx, w - mx), std::clamp(g.c.y + oy[n] * k * h, my, h - my)), r};
    }
    return {ImVec2(from_right(l, i) ? w - l.x[i] * h : l.x[i] * h, h - l.y[i] * h), d.r * l.scale[i] * h};
}

// the d-pad's direction under a finger, from its centre: one at a time (a menu's cursor goes one way: a thumb between
// two arms pressing both makes it jump), and the one held stays until the thumb is clearly nearer another
const uint64_t DPAD_UP = B(BTN_UP), DPAD_DOWN = B(BTN_DOWN), DPAD_LEFT = B(BTN_LEFT), DPAD_RIGHT = B(BTN_RIGHT);
int dpad_part(Geo g, float x, float y, int held = 0) {
    float dx = x - g.c.x, dy = y - g.c.y, ax = fabsf(dx), ay = fabsf(dy);
    if (hypotf(dx, dy) < g.r * (held ? .12f : .17f)) return 0;  // (the middle: none)
    const float STICKY = 1.35f;
    bool across = held & 3 ? ax * STICKY >= ay : held & 12 ? ax >= ay * STICKY : ax >= ay;
    return across ? (dx > 0 ? 1 : 2) : (dy < 0 ? 4 : 8);  // (right, left; up, down)
}
uint64_t dpad_buttons(int part) {
    return (part & 1 ? DPAD_RIGHT : 0) | (part & 2 ? DPAD_LEFT : 0) | (part & 4 ? DPAD_UP : 0) | (part & 8 ? DPAD_DOWN : 0);
}

// The band's middle line: the point s along it (0 its left end, BAND_LEN * r its top), off it by e (> 0 toward the outside)
ImVec2 band_point(Geo g, float s, float e) {
    float r = g.r, left = BAND_LEFT * r, bend = PI * .5f * r;
    if (s <= left) return ImVec2(g.c.x - left + s, g.c.y + r + e);
    if (s >= left + bend) return ImVec2(g.c.x + r + e, g.c.y - (s - left - bend));
    float an = PI * .5f - (s - left) / r;
    return ImVec2(g.c.x + cosf(an) * (r + e), g.c.y + sinf(an) * (r + e));
}
// How far a point is from the middle line, and how far along it (ends included: their round caps)
float band_distance(Geo g, float x, float y, float *along) {
    float r = g.r, left = BAND_LEFT * r, bend = PI * .5f * r, up = BAND_UP * r, px = x - g.c.x, py = y - g.c.y, s, d;
    if (px <= 0 && py >= 0) {  // (the straight part along the bottom)
        float t = std::clamp(px + left, 0.0f, left);
        s = t, d = hypotf(px + left - t, py - r);
    } else if (px >= 0 && py <= 0) {  // (the one up the side)
        float t = std::clamp(-py, 0.0f, up);
        s = left + bend + t, d = hypotf(px - r, -py - t);
    } else if (px > 0 && py > 0) {  // (the bend)
        float an = atan2f(py, px);
        s = left + (PI * .5f - an) * r, d = fabsf(hypotf(px, py) - r);
    } else {  // (inside the band's open side: the nearer end of the two straight parts)
        float a = hypotf(px + std::min(left, -px), py - r), b = hypotf(px - r, py + std::min(up, -py));
        s = a < b ? left + std::max(px, -left) : left + bend + std::min(up, -py), d = std::min(a, b);
    }
    if (along) *along = s;
    return d;
}
int band_part(Geo g, float x, float y) {  // PILL_BUTTONS' index
    float s = 0;
    band_distance(g, x, y, &s);
    s /= g.r * BAND_LEN;
    return s < BAND_GUARD ? 3 : s < BAND_SEAM0 ? 1 : s < BAND_SEAM1 ? 2 : 0;
}

float pill_distance(Geo g, float x, float y) {  // from the pill's axis
    float half = g.r * PILL_HALF, px = x - g.c.x, py = y - g.c.y;
    float t = std::clamp(px * PILL_U.x + py * PILL_U.y, -half, half);
    float qx = px - PILL_U.x * t, qy = py - PILL_U.y * t;
    return sqrtf(qx * qx + qy * qy);
}
int pill_part(Geo g, float x, float y) {  // 0 the upper half (A, heavy), 1 the lower (X, light), 2 the seam (both)
    float t = ((x - g.c.x) * PILL_U.x + (y - g.c.y) * PILL_U.y) / (g.r * PILL_HALF);
    return t > PILL_SEAM ? 0 : t < -PILL_SEAM ? 1 : 2;
}

// the point between the separate attack buttons that presses both (not when they are moved far apart)
bool separate_seam(const Layout &l, float w, float h, ImVec2 *at, float *size) {
    Geo a = place(l, C_HEAVY, w, h), b = place(l, C_LIGHT, w, h);
    float gap = hypotf(a.c.x - b.c.x, a.c.y - b.c.y) - a.r - b.r;
    if (gap > a.r * 2) return false;
    *at = ImVec2((a.c.x + b.c.x) * .5f, (a.c.y + b.c.y) * .5f);
    *size = a.r * .3f;
    return true;
}

// the control under a finger (a little larger than its art: a thumb is wider), and the attack pill's part
int hit(const Layout &l, float x, float y, float w, float h, int *part, float slop, bool stick, bool menu,
        bool in_quest, bool editing, int profile = -1, bool core = false) {
    int best = -1;
    float bd = 1e30f;
    float round_slop = core ? slop : slop - .07f;
    int ranged = profile >= 0 ? ranged_layout_profile(profile) : -1;
    for (int i = 0; i < C_COUNT; i++) {
        if (!(editing ? in_editor(i, in_quest, profile) : in_mode(i, menu, in_quest, ranged)) ||
            (i == C_STICK && !stick)) continue;
        Geo g = place(l, i, w, h);
        float d = i == C_ATTACK || i == C_MPILL ? pill_distance(g, x, y) / (g.r * round_slop)
                : i == C_CORNER ? band_distance(g, x, y, nullptr) / (g.r * BAND_T * round_slop)
                : is_tab(i) ? std::max(fabsf(x - g.c.x) / (g.r * TAB_W * slop), fabsf(y - g.c.y) / (g.r * TAB_H * slop))
                                : hypotf(x - g.c.x, y - g.c.y) / (g.r * slop);
        if (d < 1 && d < bd) bd = d, best = i;
    }
    if (best == C_ATTACK && part) *part = pill_part(place(l, C_ATTACK, w, h), x, y);
    if (best == C_MPILL && part) {  // (no seam: nothing presses both in a menu)
        Geo g = place(l, C_MPILL, w, h);
        *part = (x - g.c.x) * PILL_U.x + (y - g.c.y) * PILL_U.y > 0 ? 0 : 1;
    }
    if (best == C_CORNER && part) *part = band_part(place(l, C_CORNER, w, h), x, y);
    if (part && !(menu && in_quest) && g_style.load() == STYLE_SEPARATE &&
        (editing ? in_editor(C_LIGHT, in_quest, profile) : in_mode(C_LIGHT, menu, in_quest, ranged))) {  // (the separate attacks' seam)
        ImVec2 at;
        float size;
        if (separate_seam(l, w, h, &at, &size) && hypotf(x - at.x, y - at.y) < size * 1.5f) best = C_LIGHT, *part = 1;
    }
    if (best >= 0 && is_dpad(best) && part) *part = dpad_part(place(l, best, w, h), x, y);
    return best;
}

// ------------------------------------------------------------------ the moved HUD parts (render thread -> others)
struct ArtRow {
    float game_y0, game_y1, canvas_y0, canvas_y1;
};
struct Zones {
    int n[TZ_COUNT];
    float cx[TZ_COUNT][32], cy[TZ_COUNT][32];  // where on the canvas
    uint64_t ns[TZ_COUNT];
    int art_count;
    ArtRow art_rows[3];
    unsigned art_slot_mask;
    float art_slot_y[3];  // native direction or X / A / B icons identify slots even when empty rows are absent
    uint64_t art_slot_ns;
};
std::mutex g_zone_lock;
Zones g_zones, g_build;  // (g_build: the render thread's alone)
struct ArtPiece { float game_y, x, y; };
std::vector<ArtPiece> g_build_arts;
bool g_build_menu;       // (render thread) a menu window of the game's in this frame
std::atomic<uint64_t> g_menu_ns;  // when one was last drawn
// how far each part's art reaches past its pieces' positions, in the game's units (left, top, right, bottom)
const float MARGIN[TZ_COUNT][4] = {{61, 17, 85, 23}, {17, 13, 115, 11}, {30, 26, 30, 13}, {0, 0, 0, 0}};
const float ZONE_SLOP = 10.0f;
constexpr float ART_ROW_GAP = 22.0f;

// The parts are gone (a menu over the hunt, a cutscene) once no frame has drawn them for three frames' time (at
// least 250 ms, at most 1.5 s: a slow frame now and then must not take them away under a finger)
std::atomic<uint64_t> g_frame_ns{16 * 1000000ull};  // the time between presented frames, smoothed
uint64_t stale_limit(void) { return std::clamp<uint64_t>(3 * g_frame_ns.load(), 250 * 1000000ull, 1500 * 1000000ull); }
bool stale(const Zones &z, int k) { return SDL_GetTicksNS() - z.ns[k] > stale_limit(); }
// The menu layout: while a menu window of the game's is open (drawn just now), and while the hunter is not being
// played (the title, the main menu, the character creation, a cutscene: no hunt camera and no town walked for a few
// seconds - a few, so carving or a short animation in a hunt, when the camera handler does not run, keeps the layout)
// A window on that layer that comes up by itself while the hunter is being played, a chat bubble, is no menu: the game's
// menus open at a press. Nothing shows which of the two it is: not the hunter, not the game's globals, and the hunt camera
// runs under a menu too. A real one taken for a bubble can still be answered: the hunt's layout has A and B
std::atomic<uint64_t> g_play_ns;  // (plat_now_ns) when the hunter was last played
std::atomic<uint64_t> g_press_ns;  // (SDL_GetTicksNS) when a button that can open a menu was last pressed
bool g_window_open, g_window_asked;
std::atomic<bool> g_resume_menu;
const uint64_t PLAY_HOLD = 4000 * 1000000ull, WINDOW_PRESS = 1500 * 1000000ull, PLAY_NOW = 400 * 1000000ull;
bool game_menu(void) {
    uint64_t m = g_menu_ns.load(), p = g_play_ns.load(), now = plat_now_ns(), ticks = SDL_GetTicksNS();
    if (m && ticks - m < stale_limit() && g_resume_menu.exchange(false)) {
        g_window_open = g_window_asked = true;
        return true;  // the native menu survived app suspension; its old timing cannot classify the first resumed frame
    }
    if (m && ticks - m < stale_limit()) {
        if (!g_window_open) g_window_asked = !p || now - p > PLAY_NOW || ticks - g_press_ns.load() < WINDOW_PRESS;
        g_window_open = true;
        if (g_window_asked) return true;
    } else {
        g_window_open = false;
    }
    return !p || now - p > PLAY_HOLD;
}
// (a bow drawn or a gun aimed has a camera of its own: the hunt camera's handler doesn't run then)
void play_seen(uint32_t hunter) {  // (the SDL main thread, each input update)
    uint64_t now = plat_now_ns(), town = g_town_ns;
    // The arts can be ready before the hunt camera has run. A fresh native HUD is also gameplay evidence,
    // but a cached art panel underneath a menu must not make that menu disappear from the touch controls.
    uint64_t ticks = SDL_GetTicksNS(), menu = g_menu_ns.load();
    bool arts = false;
    if (hunter && presence_in_quest() && (!menu || ticks - menu >= stale_limit())) {
        std::lock_guard<std::mutex> l(g_zone_lock);
        arts = g_zones.n[TZ_ARTS] && !stale(g_zones, TZ_ARTS);
    }
    if (mousecam_active() || (town && now - town < 400 * 1000000ull) || weapon_moving(hunter) || weapon_aiming(hunter) || arts) g_play_ns = now;
}

// The game's picture in the window: as wide as it fits in its own shape (g_render_aspect), centred (device.c
// backend_present), with bars when the shapes differ; the HUD's 1280x720 canvas covers the picture
struct Pic {
    float x0, y0, w, h;
};
Pic picture(float w, float h) {
    float a = g_render_aspect > 0 ? g_render_aspect : w / h, pw = w, ph = w / a;
    if (ph > h) ph = h, pw = h * a;
    return {(w - pw) * .5f, (h - ph) * .5f, pw, ph};
}
float squeeze(void) {  // (exec.c: the HUD keeps its 16:9 shape on a wider picture)
    float a = g_render_aspect;
    return a > 16.0f / 9.0f ? (16.0f / 9.0f) / a : 1.0f;
}
float squeeze_y(void) {
    float a = g_render_aspect;
    return a > 0 && a < 16.0f / 9.0f ? a / (16.0f / 9.0f) : 1.0f;
}

struct Rect {
    float x0, y0, x1, y1;
    bool ok;
    bool in(float x, float y) const { return ok && x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};
Pic mix_picture(float w, float h) {
    const float aspect = g_render_aspect > 0 ? g_render_aspect : 16.0f / 9.0f;
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0 || h <= 0 || !std::isfinite(aspect)) return {};
    const float pw = std::min(w, h * aspect), ph = pw / aspect;
    return {(w - pw) * .5f, (h - ph) * .5f, pw, ph};
}
bool mix_pause_point(float u, float v, float w, float h, float *x, float *y) {
    if (!std::isfinite(u) || !std::isfinite(v) || u < 0 || u >= 1 || v < 0 || v >= 1) return false;
    const Pic p = mix_picture(w, h);
    const float mx = u * w, my = v * h;
    if (p.w <= 0 || p.h <= 0 || mx < p.x0 || mx >= p.x0 + p.w || my < p.y0 || my >= p.y0 + p.h) return false;
    *x = (mx - p.x0) * 1280 / p.w, *y = (my - p.y0) * 720 / p.h;
    return std::isfinite(*x) && std::isfinite(*y);
}
Rect mix_pause_rect(const MenuGeom &g, float w, float h) {
    const Pic p = mix_picture(w, h);
    if (p.w <= 0 || p.h <= 0) return {};
    // The native session froze this picture-space row when Combine was first touched; later menus cannot move it.
    Rect r{p.x0 + g.x * p.w / 1280, p.y0 + g.y * p.h / 720,
           p.x0 + (g.x + g.w) * p.w / 1280, p.y0 + (g.y + g.h) * p.h / 720, false};
    r.ok = std::isfinite(r.x0) && std::isfinite(r.y0) && std::isfinite(r.x1) && std::isfinite(r.y1) && r.x1 > r.x0 && r.y1 > r.y0;
    return r;
}
struct EditorZone {
    Rect bounds{};  // canvas bounds before the saved manual offset
    float aspect{}, anchor{};
    bool moved{};
};
EditorZone g_editor_zones[TZ_COUNT], g_build_editor[TZ_COUNT];

Rect editor_zone_rect(const Layout &layout, int k, float w, float h, bool in_quest) {
    (void)in_quest;  // the minimap handle is also editable in town now
    if (k < 0 || k >= TZ_COUNT) return {};
    EditorZone z;
    {
        std::lock_guard<std::mutex> l(g_zone_lock);
        z = g_editor_zones[k];
    }
    const float sx = squeeze(), sy = squeeze_y();
    const bool moved = config_live_touch_hud() != 0;
    Rect r = z.bounds;
    if (!r.ok || z.aspect != g_render_aspect || z.anchor != g_ui_anchor_aspect || z.moved != moved) {
        // Keep an editable handle even before this HUD part has appeared in the current scene.
        const float aspect = g_render_aspect > 0 ? g_render_aspect : w / h;
        const float right = 640.0f * (1.0f + std::min(g_ui_anchor_aspect, aspect) / aspect);
        if (k == TZ_ITEM) {
            float x = moved ? 640.0f - 25.0f * sx : right - 190.0f * sx;
            r = {x, 720.0f - 80.0f * sy, x, 720.0f - 80.0f * sy, true};
        } else if (k == TZ_ARTS) {
            r = moved ? Rect{1280.0f - 243.0f * sx, 41.0f * sy, 1280.0f - 127.0f * sx, 107.0f * sy, true}
                      : Rect{right - 554.0f * sx, 720.0f - 89.0f * sy, right - 438.0f * sx, 720.0f - 23.0f * sy, true};
        } else if (k == TZ_TARGET) {
            float x = moved ? 1280.0f - 330.0f * sx : right - 80.0f * sx;
            r = {x, 55.0f * sy, x, 82.0f * sy, true};
        } else {  // the minimap: a compact handle, not the whole touch zone around it
            r = {right - 260.0f * sx, 0.0f, right, 260.0f * sy, true};
        }
    }
    Pic p = picture(w, h);
    r.x0 = p.x0 + (r.x0 + (layout.zx[k] - MARGIN[k][0] - ZONE_SLOP) * sx) * p.w / 1280.0f;
    r.x1 = p.x0 + (r.x1 + (layout.zx[k] + MARGIN[k][2] + ZONE_SLOP) * sx) * p.w / 1280.0f;
    r.y0 = p.y0 + (r.y0 + (layout.zy[k] - MARGIN[k][1] - ZONE_SLOP) * sy) * p.h / 720.0f;
    r.y1 = p.y0 + (r.y1 + (layout.zy[k] + MARGIN[k][3] + ZONE_SLOP) * sy) * p.h / 720.0f;
    return r;
}

Rect zone_rect(const Zones &z, int k, float w, float h) {
    Rect r = {1e30f, 1e30f, -1e30f, -1e30f, false};
    if (!z.n[k] || stale(z, k)) return r;
    for (int i = 0; i < z.n[k]; i++) {
        r.x0 = std::min(r.x0, z.cx[k][i]), r.x1 = std::max(r.x1, z.cx[k][i]);
        r.y0 = std::min(r.y0, z.cy[k][i]), r.y1 = std::max(r.y1, z.cy[k][i]);
    }
    float s = squeeze();
    Pic p = picture(w, h);
    r.x0 = p.x0 + (r.x0 - (MARGIN[k][0] + ZONE_SLOP) * s) * p.w / 1280.0f, r.x1 = p.x0 + (r.x1 + (MARGIN[k][2] + ZONE_SLOP) * s) * p.w / 1280.0f;
    r.y0 = p.y0 + (r.y0 - MARGIN[k][1] - ZONE_SLOP) * p.h / 720.0f, r.y1 = p.y0 + (r.y1 + MARGIN[k][3] + ZONE_SLOP) * p.h / 720.0f;
    r.ok = true;
    return r;
}
// the Hunter Arts' rows (their pieces grouped by the game's y), top to bottom: screen y ranges
int arts_rows(const Zones &z, float w, float h, float rows[3][2], int slots[3] = nullptr) {
    int k = TZ_ARTS, nr = z.art_count;
    if (!nr || stale(z, k)) return 0;
    if (slots) {
        std::fill(slots, slots + 3, -1);
        if (SDL_GetTicksNS() - z.art_slot_ns <= stale_limit()) {
            for (int slot = 0; slot < 3; slot++) {
                if (!(z.art_slot_mask & (1u << slot))) continue;
                int row = -1;
                float best = 1e30f;
                for (int i = 0; i < nr; i++) {
                    float y = z.art_slot_y[slot];
                    const ArtRow &r = z.art_rows[i];
                    float d = y < r.game_y0 ? r.game_y0 - y : y > r.game_y1 ? y - r.game_y1 : 0;
                    if (d <= ART_ROW_GAP && d < best) best = d, row = i;
                }
                if (row >= 0) slots[row] = slots[row] == -1 ? slot : -2;
            }
        }
        unsigned identified = 0;
        bool complete = true;
        for (int i = 0; i < nr; i++) {
            if (slots[i] < 0 || (identified & (1u << slots[i]))) complete = false;
            else identified |= 1u << slots[i];
        }
        // v0.1.6 taps the visible row directly; partial icon metadata must not disable or alias those inputs.
        if (!complete) for (int i = 0; i < nr; i++) slots[i] = i;
    }
    Pic p = picture(w, h);
    for (int i = 0; i < nr; i++) {
        const ArtRow &r = z.art_rows[i];
        rows[i][0] = p.y0 + (r.canvas_y0 - MARGIN[k][1] - 4) * p.h / 720.0f;
        rows[i][1] = p.y0 + (r.canvas_y1 + MARGIN[k][3] + 4) * p.h / 720.0f;
    }
    return nr;
}
Zones zones(void) {
    std::lock_guard<std::mutex> l(g_zone_lock);
    return g_zones;
}

// ------------------------------------------------------------------ fingers (host main thread)
enum Kind { F_NONE, F_BUTTON, F_STICK, F_RSTICK, F_CAMERA, F_MENU, F_ITEM, F_ARTS, F_TARGET, F_EDIT, F_GAME_MENU, F_EDIT_PANEL };
struct Finger {
    SDL_FingerID id;
    Kind kind;
    int ctl, part;       // the control / pill part; item gestures: 0 undecided, 1 horizontal items, 2 vertical ammo
    float x, y, x0, y0;  // pixels: now, where it landed
    uint64_t t0, step_at;
    float swipe, swipe_y;  // the item bar, a menu's cursor: pixels swiped since the last step
    bool moved, done, bar_open, bow_drag_blocked, camera_drag_blocked, item_arrow;
    uint64_t btn;          // ranged buttons at landing; F_GAME_MENU: the menu's identity at landing
    uint64_t extra;        // slide-chord: buttons of other controls the thumb swiped across, held with the first
    bool chord;            // a slide-chord engaged: this finger holds a chord until it lifts
    uint64_t combo_mask;   // Xth 0.2.5: the combo this finger holds (simultaneous / ordered prefix)
    bool combo_simul;      // true: whole combo at once; false: advance one button every 30 ms
    uint64_t combo_t0;     // landing time for the ordered-combo step clock
};
struct Pulse {
    uint64_t buttons, from, until;  // (held from .. until: a sequence starts some later)
    bool dpad, art;  // native HUD taps remain available when virtual controls are hidden
};
enum { E_SMALLER, E_BIGGER, E_RESET, E_CANCEL, E_SAVE, E_COUNT };
struct State {
    Finger f[10];
    bool stick_on;
    float bx, by, kx, ky;    // the stick's base and knob, pixels
    float cam_dx, cam_dy;    // pixels dragged since the last touch_input
    int bow_drag_finger = -1;
    uint32_t bow_drag_hunter;
    int bow_drag_type;
    float bow_drag_x, bow_drag_y;
    bool bow_drag_moved;
    uint64_t held;           // buttons held by fingers
    uint64_t last_ns;        // the last touch
    uint64_t cam_ns;         // the last camera drag
    int art_rx, art_ry;      // axes the Hunter Art pulses added this call (not manual camera input)

    uint64_t tap_ns;         // the last short tap on the camera's part (a second one soon after centres it)
    uint64_t step_ns;        // when a drag may move a menu's cursor again
    float tap_x, tap_y;
    Pulse pulse[6];
    Pulse ammo_pulse;        // one touch-owned ammo press; sliding never fills the generic pulse queue
    bool ammo_arrow_source, item_arrow_source;  // retain pending ownership after the finger lifts
    bool run;                // the thumb is past the stick's rim: request running
    uint64_t run_idle;
    float fx, fy;            // the stick's thumb where it is (the knob stops at the rim)
    bool lock;               // the hunt camera follows the selected monster
    uint64_t hunt_ns;
    uint64_t item_flash, art_flash;
    int item_dir, art_row;
    int drawn;               // weapon_drawn, at the last touch_input
    uint64_t ammo_ready, ammo_hold;  // the next press of the ammo may start then; L held for it until then
    uint64_t bar_since;      // when touch began holding L, including a long item-bar press
    float w, h;              // the screen, pixels
    Layout layout, saved;
    int layout_profile;
    int detected_weapon;
    bool save_failed;
    bool loaded, touched, auto_wait, typing;
    bool menu;  // the menu layout is shown (game_menu, at the last touch_input)  // (auto_wait: a desktop's Auto, waiting for the first finger)
    bool in_quest;
    bool edit, edit_request;  // the layout editor
    int sel;
    bool pinch;
    float pinch_d0, pinch_s0;
};
int control_profile(const State &) { return UNIVERSAL_LAYOUT; }
int display_ranged(const State &) { return 0; }
std::mutex g_lock;
State g_s;
uint64_t g_layout_generation;
// The touch panel's art tap, handed to input_view as a request-bit raise (+0x143c bit n; the upstream HunterArtKeys
// design): no synthetic ControlType button combos are injected, so hardware-gamepad art triggers and these taps run
// on separate channels and the art's direction is the hunter's movement stick at the start.
bool art_touch_enabled(const State &s, const Zones &z) {
    return s.in_quest && presence_in_quest() && !s.menu && !s.typing && !s.edit && !overlay_menu_open() &&
           z.n[TZ_ARTS] && !stale(z, TZ_ARTS);
}
void cancel_art_input(State &s) {
    for (Finger &f : s.f) if (f.kind == F_ARTS) f.kind = F_MENU, f.part = 0;
    for (Pulse &p : s.pulse) if (p.art) p = {};
    s.art_flash = 0;
}
extern "C" bool touch_art_taps_enabled(void) { return true; }  // (exec.c keeps collecting the arts panel pieces for this)
#ifdef __OHOS__
// An art started from the d-pad needs its button HELD, not pulsed: the game re-decides the hunter's action every frame
// from the buttons, so a one-shot button ends the evade after a single frame (measured: PC starts 4000:0001 only with
// a ~480 ms press). The game treats a real controller's d-pad properly, so an art tap presses the SDL virtual gamepad's
// d-pad button instead of ORing an N-pad bit: same input path as a hardware controller on PC.
extern "C" int core_gamepad(int action, int idx, int val);
static int g_art_vpad_btn = -1;      // the SDL d-pad button currently held for an art (-1: none)
static uint64_t g_art_vpad_until;    // when to let it go
static void art_vpad_hold(int sdl_btn) {
    if (sdl_btn == g_art_vpad_btn) return;
    if (g_art_vpad_btn >= 0) core_gamepad(1, g_art_vpad_btn, 0);
    g_art_vpad_btn = sdl_btn;
    if (sdl_btn >= 0) core_gamepad(1, sdl_btn, 1);
}
static void art_vpad_tick(uint64_t now) {
    if (g_art_vpad_btn >= 0 && now >= g_art_vpad_until) art_vpad_hold(-1);
}
#endif
static float rr0(float rows[3][2], int i) { return rows[i][0]; }
static float rr1(float rows[3][2], int i) { return rows[i][1]; }
bool art_touch_begin(State &s, Finger &f, const Zones &z, float x, float y) {
    if (!art_touch_enabled(s, z)) return false;
    Rect r = zone_rect(z, TZ_ARTS, s.w, s.h);
    if (!r.in(x, y)) return false;
    float rows[3][2], best = 1e30f;
    int slots[3], nr = arts_rows(z, s.w, s.h, rows, slots), row = -1;
    for (int i = 0; i < nr; i++) {
        float d = y < rows[i][0] ? rows[i][0] - y : y > rows[i][1] ? y - rows[i][1] : 0;
        if (d < best) best = d, row = i;
    }
    if (row < 0) return false;
    f.kind = F_ARTS, f.ctl = row, f.part = slots[row];
    static uint64_t last;
    if (SDL_GetTicksNS() - last > 1000000000ull) { last = SDL_GetTicksNS();
        fprintf(stderr, "[ART-DIAG] tap hit: rect %.2f,%.2f..%.2f,%.2f rows %.2f-%.2f %.2f-%.2f %.2f-%.2f slots %d,%d,%d\n",
                r.x0 / s.w, r.y0 / s.h, r.x1 / s.w, r.y1 / s.h,
                rr0(rows,0), rr1(rows,0), rr0(rows,1), rr1(rows,1), rr0(rows,2), rr1(rows,2), slots[0], slots[1], slots[2]); }
    return true;
}
std::atomic<bool> g_lock_follow;  // (touch_lock_buttons -> the hunt camera: follow the monster now)
std::atomic<bool> g_lock_shots;   // (the lock-on is on, in a hunt: hle/mousecam.c turns a bow's or a gun's shots)
// a click on the phone's vibrator, asked for under g_lock and made once it is released (a JNI / binder call: the
// game thread's touch_draw waits on that lock); the SDL main thread's alone
bool g_tap_due;
void tap_due(void) { g_tap_due = true; }
struct TapAfterUnlock {
    ~TapAfterUnlock() {
        if (g_tap_due) g_tap_due = false, haptics_tap();
    }
};
std::atomic<bool> g_visible;
std::atomic<bool> g_gear_only;  // (the controls hidden: only the settings button shows, and answers)
const uint64_t LOCK_AFTER_DRAG = 400 * MS, MIN_PRESS = 70 * MS;
void recompute_held(State &s);
void reset_bow_drag(State &s, bool resume = false);
bool item_gesture(const Finger &f) {
    return f.kind == F_ITEM || (f.kind == F_BUTTON && is_ammo(f.ctl));
}
bool bar_held(const State &s) {
    for (const Finger &f : s.f) if (item_gesture(f) && !f.done && f.bar_open) return true;
    return false;
}
void open_bar(State &s, Finger &f, uint64_t now) {
    if (!bar_held(s) && now >= s.ammo_hold) s.bar_since = now;
    f.bar_open = true;
}
void cancel_item_gestures(State &s) {
    itembar_touch_cancel();
    for (Finger &f : s.f) if (item_gesture(f)) f = {};
    s.ammo_pulse = {};
    s.bar_since = s.ammo_ready = s.ammo_hold = 0;
    s.ammo_arrow_source = s.item_arrow_source = false;
    recompute_held(s);
}

void clear_layout_input(State &s) {
    menuptr_mix_cancel();
    reset_bow_drag(s);
    itembar_touch_cancel();
    s.held = 0, s.stick_on = false, s.run = false;
    s.cam_dx = s.cam_dy = 0;
    s.tap_ns = s.step_ns = 0;
    s.ammo_ready = s.ammo_hold = s.bar_since = 0;
    s.ammo_pulse = {};
    s.ammo_arrow_source = s.item_arrow_source = false;
    for (Finger &f : s.f) f = {};
    for (Pulse &p : s.pulse) p = {};
}

void install_common_layout(State &s, const Layout &layout) {
    ++g_layout_generation;
    clear_layout_input(s);
    s.layout = layout;
    s.layout.style = STYLE_SEPARATE;
    s.layout.weapon_profile = -1;
    s.layout_profile = UNIVERSAL_LAYOUT;
    s.saved = s.layout;
    s.save_failed = false;
    config_set_touch_profile(UNIVERSAL_LAYOUT);
    publish_zones(s.layout);
    g_style = STYLE_SEPARATE;
    g_ranged = 0;
}

void ensure_loaded(State &s) {
    if (s.loaded) return;
    s.loaded = true, s.sel = -1;
    s.in_quest = presence_in_quest();
    s.detected_weapon = -1;
    Layout layout;
    load_common_layout(&layout);
    install_common_layout(s, layout);
    fprintf(stderr, "[touch] common layout loaded\n");
}

void pulse(State &s, uint64_t buttons, uint64_t ns, uint64_t after = 0, bool dpad = false, bool art = false) {
    uint64_t now = SDL_GetTicksNS();
    for (Pulse &p : s.pulse)
        if (p.until <= now) { p = {buttons, now + after, now + after + ns, dpad, art}; return; }
}
// A step of the ammo or the coating: L held, X the next one, B the one before, and L let go confirms it (the game's own).
// The game takes L only after a while: X 220 ms after it reloaded or did nothing, 310 ms after it changed the ammo (a
// Motorola g06). More steps while L is held need no wait
bool ammo_step(State &s, int dir, bool from_arrow = false) {
    uint64_t now = SDL_GetTicksNS();
    uint64_t buttons = dir > 0 ? B(BTN_X) : B(BTN_B);
    if (s.ammo_pulse.until > now) {
        if (now >= s.ammo_pulse.from) return false;
        s.ammo_pulse.buttons = buttons;  // a reversal replaces an unsent step, never queues behind it
        s.ammo_arrow_source = from_arrow;
        return true;
    }
    if (now < s.ammo_ready) return false;
    uint64_t at = std::max(now + 20 * MS, s.bar_since + 380 * MS);
    s.ammo_pulse = {buttons, at, at + 80 * MS, false, false};
    s.ammo_arrow_source = from_arrow;
    s.ammo_ready = at + 170 * MS;
    s.ammo_hold = at + 320 * MS;
    return true;
}
// The item bar's arrows ([Touch] ShowItemArrows): beside the bar, wherever it has been moved to
Geo item_arrow(const Rect &item, int d, float h) {
    float r = .052f * h;
    return {ImVec2(d < 0 ? item.x0 - r * 1.15f : item.x1 + r * 1.15f, (item.y0 + item.y1) * .5f), r};
}

bool floating_stick_enabled(const State &s) {
    return config_live_touch_floating() && (s.layout.style != STYLE_CLASSIC || s.layout_profile == UNIVERSAL_LAYOUT);
}
bool in_stick_zone(const State &s, float x, float y, const Rect &item) {
    Geo g = place(s.layout, C_STICK, s.w, s.h);
    // A second touch on the active stick stays movement-owned, including its protruding knob.
    if (s.stick_on && (hypotf(x - s.bx, y - s.by) < g.r * 1.22f ||
                       hypotf(x - s.kx, y - s.ky) < g.r * KNOB * 1.25f)) return true;
    if (s.layout.style == STYLE_CLASSIC && !floating_stick_enabled(s)) {
        return hypotf(x - g.c.x, y - g.c.y) < g.r * 1.22f;
    }
    if (!s.menu && item.in(x, y)) return false;
    if (floating_stick_enabled(s)) return x < s.w * .45f && y > s.h * .35f;
    return hypotf(x - g.c.x, y - g.c.y) < std::max(1.45f * g.r, .17f * s.h);
}

void stick_to(State &s, float x, float y) {  // (the knob under the thumb, kept inside the rim)
    s.fx = x, s.fy = y;
    float dx = x - s.bx, dy = y - s.by, d = sqrtf(dx * dx + dy * dy);
    float r = DEFS[C_STICK].r * s.layout.scale[C_STICK] * s.h;
    if (d > r) x = s.bx + dx / d * r, y = s.by + dy / d * r;
    s.kx = x, s.ky = y;
}

Finger *finger(State &s, SDL_FingerID id) {
    for (Finger &f : s.f)
        if (f.kind != F_NONE && f.id == id) return &f;
    return nullptr;
}

// What a fresh finger landing on this control would hold (slide-chord targets use it).
uint64_t control_buttons_mask(int ctl, int part) {
    return ctl == C_ATTACK || ctl == C_CORNER ? PILL_BUTTONS[part]
         : ctl == C_MPILL ? (part ? B(BTN_B) : B(BTN_A))
         : ctl == C_LIGHT && part ? PILL_BUTTONS[2]
         : is_combo(ctl) ? (uint64_t)live_combo_or_default(config_live_touch_profile(), ctl - C_COMBO)
         : DEFS[ctl].buttons;
}

// Xth 0.2.5 ordered combo: a held combo button presses its tokens one at a time (every 30 ms)
// when ComboSimultaneous is off; simultaneous mode holds the whole mask from the first frame.
static uint64_t combo_prefix(uint64_t mask, int n) {
    uint64_t out = 0;
    for (int b = 0; b < 16 && n > 0; b++)
        if (mask >> b & 1) { out |= 1ull << b; n--; }
    return out;
}
static uint64_t combo_held(const Finger &f, uint64_t now) {
    if (!is_combo(f.ctl) || !f.combo_mask) return 0;
    if (f.combo_simul) return f.combo_mask;                 // all buttons at once
    unsigned step = now >= f.combo_t0 ? (unsigned)((now - f.combo_t0) / (30 * 1000000ull)) : 0;
    return combo_prefix(f.combo_mask, (int)step + 1);      // one more token every 30 ms
}

uint64_t finger_buttons(const Finger &f) {
    return (f.ctl == C_ATTACK || f.ctl == C_CORNER ? PILL_BUTTONS[f.part]
         : f.ctl == C_MPILL ? (f.part ? B(BTN_B) : B(BTN_A))
         : is_dpad(f.ctl) ? dpad_buttons(f.part)
         : is_combo(f.ctl) ? (f.combo_mask ? f.combo_mask : (uint64_t)live_combo_or_default(config_live_touch_profile(), f.ctl - C_COMBO))
         : f.ctl == C_LIGHT && f.part ? PILL_BUTTONS[2]
         : f.btn ? f.btn
                 : DEFS[f.ctl].buttons) | f.extra;
}

/* A thumb swiped quickly from its button onto another one holds BOTH (a slide-chord): the Charge
   Blade needs R+A / X+A style inputs, and reaching for the settings mid-hunt is not an option.
   Only a fast swipe chords — a slow drag keeps steering the camera as before. Once engaged, the
   chord holds until the finger lifts, and further buttons on the path are added. */
enum { COMBO_SLIDE_MS = 350 };
bool slide_chord(State &s, Finger &f, float x, float y, uint64_t now) {
    if (f.kind != F_BUTTON || f.done || is_dpad(f.ctl) || item_gesture(f) || f.btn ||
        s.edit || s.menu || overlay_menu_open() || f.camera_drag_blocked) return f.chord;
    // Xth 0.2.5 scoped_r_control: a ranged weapon's held R is the aiming/scoped button, never a
    // slide-chord source — swiping off it must not fire an accidental combo.
    if (finger_buttons(f) == B(BTN_R) && weapon_ranged(weapon_hunter())) return f.chord;
    if (!f.chord && now - f.t0 > COMBO_SLIDE_MS) return false;  // too slow: keep the camera behaviour
    int part = 0;
    int c = hit(s.layout, x, y, s.w, s.h, &part, 1.22f, false, false, s.in_quest, false, control_profile(s));
    if (c < 0 || c == f.ctl) return f.chord;                    // not on another button (yet)
    const uint64_t add = control_buttons_mask(c, part) & ~finger_buttons(f) & ~f.extra;
    if (add) {
        f.extra |= add;
        f.chord = true;
        recompute_held(s);
        tap_due();
    }
    return true;                                                // a chord, once engaged, owns the finger
}

void cancel_button_camera(State &s) {
    for (Finger &f : s.f)
        if (f.kind == F_BUTTON) f.camera_drag_blocked = true;
    s.cam_dx = s.cam_dy = 0;
}

bool move_button_camera(State &s, const Finger &f, float x, float y, bool was_moved, uint64_t now) {
    if (f.kind != F_BUTTON || f.done || is_dpad(f.ctl) || item_gesture(f) || !finger_buttons(f) ||
        s.edit || s.menu || overlay_menu_open() || config_live_touch_controls() == TOUCH_OFF ||
        !(g_visible || s.auto_wait) || !in_mode(f.ctl, s.menu, s.in_quest, ranged_layout_profile(control_profile(s)))) return false;
    // Own even subthreshold motion so sliding cannot change the originally pressed attack or combo.
    if (f.moved && !f.camera_drag_blocked) {
        s.cam_dx += x - (was_moved ? f.x : f.x0);
        s.cam_dy += y - (was_moved ? f.y : f.y0);
        s.cam_ns = now;
    }
    return true;
}

void reset_bow_drag(State &s, bool resume) {
    mousecam_bow_drag_reset();
    if (s.bow_drag_finger >= 0 && !resume) s.f[s.bow_drag_finger].bow_drag_blocked = true;
    s.bow_drag_finger = -1;
    s.bow_drag_hunter = 0;
    s.bow_drag_moved = false;
}

bool bow_drag_control(const State &s, const Finger &f, int type) {
    if (f.kind != F_BUTTON || f.done || f.bow_drag_blocked) return false;
    if (f.ctl != (type ? C_R : C_LIGHT)) return false;
    return finger_buttons(f) == B(type ? BTN_R : BTN_X) &&
           in_mode(f.ctl, s.menu, s.in_quest, ranged_layout_profile(control_profile(s)));
}

bool bow_drag_context(const State &s, uint32_t hunter, bool allow_aim = false) {
    return hunter && s.in_quest && !s.edit && !s.menu && !overlay_menu_open() &&
           config_live_touch_controls() != TOUCH_OFF && (g_visible || s.auto_wait) && weapon_ranged(hunter) == WEAPON_BOW &&
           weapon_drawn() == 1 && (allow_aim || !weapon_aiming(hunter));
}

void validate_bow_drag(State &s) {
    if (!s.bow_drag_hunter) return;
    uint32_t hunter = weapon_hunter();
    int type = weapon_bow_type();
    if (!bow_drag_context(s, hunter, true) || hunter != s.bow_drag_hunter || type != s.bow_drag_type ||
        (s.bow_drag_finger >= 0 && !bow_drag_control(s, s.f[s.bow_drag_finger], type))) reset_bow_drag(s);
    else if (weapon_aiming(hunter)) reset_bow_drag(s, true);
}

bool begin_bow_drag(State &s, Finger &f, float x, float y) {
    uint32_t hunter = weapon_hunter();
    int type = weapon_bow_type();
    if (!bow_drag_context(s, hunter) || !bow_drag_control(s, f, type)) return false;
    if (s.bow_drag_finger < 0) {
        s.bow_drag_finger = (int)(&f - s.f);
        s.bow_drag_hunter = hunter, s.bow_drag_type = type;
        s.bow_drag_x = x, s.bow_drag_y = y, s.bow_drag_moved = false;
        mousecam_bow_drag_begin(hunter, type);
    }
    return true;
}

bool move_bow_drag(State &s, Finger &f, float x, float y, uint64_t now) {
    if (!begin_bow_drag(s, f, f.x, f.y)) return false;
    if (s.bow_drag_finger != &f - s.f) return true;  // only the owning finger steers this charge
    float dx = x - (s.bow_drag_moved ? f.x : s.bow_drag_x);
    float dy = y - (s.bow_drag_moved ? f.y : s.bow_drag_y);
    if (!s.bow_drag_moved && hypotf(dx, dy) <= .025f * s.h) return true;
    s.bow_drag_moved = true;
    if (s.h > 0 && (dx != 0 || dy != 0)) {
        float k = CAMERA_COUNTS * config_live_touch_camera() / s.h;
        mousecam_bow_drag_add(dx * k, dy * k);
        s.cam_ns = now;
    }
    return true;
}

void recompute_held(State &s) {
    // Xth 0.2.5 ordered combo: advance one token every 30 ms for non-simultaneous combo fingers.
    for (Finger &f : s.f)
        if (!f.done && f.kind == F_BUTTON && is_combo(f.ctl) && f.combo_mask && !f.combo_simul)
            f.combo_mask = combo_prefix(live_combo_or_default(control_profile(s), f.ctl - C_COMBO),
                                        1 + (int)((SDL_GetTicksNS() - f.combo_t0) / (30 * 1000000ull)));
    s.held = 0;
    for (Finger &f : s.f)
        if (!f.done) {
            if (f.kind == F_BUTTON) s.held |= finger_buttons(f);
            if (item_gesture(f) && f.bar_open) s.held |= B(BTN_L);
        }
}

void release_dpad(State &s) {
    for (Finger &f : s.f)
        if (f.kind == F_BUTTON && is_dpad(f.ctl)) f.done = true;
    for (Pulse &p : s.pulse)
        if (p.dpad) p = {};
    recompute_held(s);
}

void item_swipe(State &s, Finger &f, uint64_t now) {
    if (f.done) return;
    float step = .055f * s.h, ax = fabsf(f.swipe), ay = fabsf(f.swipe_y);
    if (!f.part) {
        if (s.in_quest && weapon_ranged(weapon_hunter()) && ay >= step * 1.3f && ay > ax) f.part = 2;
        else if (ax >= step && ax >= ay) f.part = 1;
        else return;
    }
    float &distance = f.part == 2 ? f.swipe_y : f.swipe;
    step *= f.part == 2 ? 1.3f : 1;
    distance = std::clamp(distance, -2 * step, 2 * step);  // at most one further step while the finger stays down
    if (fabsf(distance) < step) return;
    open_bar(s, f, now);
    if (f.part == 2) {
        if (!ammo_step(s, distance < 0 ? 1 : -1, f.kind == F_BUTTON && is_ammo(f.ctl))) return;
    } else {
        if (now < f.step_at) return;
        s.item_dir = f.swipe > 0 ? 1 : -1;
        itembar_touch_scroll(s.item_dir);
        s.item_arrow_source = f.item_arrow;
        s.item_flash = now + 200 * MS;
        f.step_at = now + 70 * MS;
    }
    distance = fmodf(distance, step);  // discard a large flick's excess instead of leaving delayed actions
    if (f.part == 2) f.swipe = 0; else f.swipe_y = 0;
    tap_due();
}

void item_motion(State &s, Finger &f, float dx, float dy, uint64_t now) {
    // A reversal follows the new movement immediately, including when a step was waiting for its cooldown.
    if (dx * f.swipe < 0) f.swipe = 0;
    if (dy * f.swipe_y < 0) f.swipe_y = 0;
    f.swipe += dx, f.swipe_y += dy;
    item_swipe(s, f, now);
}

enum { MENU_TOUCH_SLIDER = -4, MENU_TOUCH_PANEL = -5 };
int menu_touch_hit(const SDL_Event *e, float *x, float *y) {
    if (!host_input_menu_point(e->tfinger.x, e->tfinger.y, x, y)) return MENUPTR_NONE;
    if (menuptr_slider_open())
        return menuptr_slider_hit(*x, *y) ? MENU_TOUCH_SLIDER : menuptr_slider_panel(*x, *y) ? MENU_TOUCH_PANEL : MENUPTR_NONE;
    return menuptr_hit(*x, *y);
}
bool menu_touch_begin(State &s, Finger &f, const SDL_Event *e) {
    if (s.typing || !menuptr_open()) return false;
    float x, y;
    int target = menu_touch_hit(e, &x, &y);
    if (target == MENUPTR_NONE) return false;
    f.kind = F_GAME_MENU, f.ctl = target, f.btn = menuptr_menu_id();
    // One menu gesture at a time; a second finger must not confirm or inherit the first one's press.
    for (const Finger &other : s.f)
        if (&other != &f && other.kind == F_GAME_MENU) f.done = true;
    if (!f.done) {
        if (target >= 0) menuptr_touch_select_at(target, false, x, y);
        else if (target == MENU_TOUCH_SLIDER) menuptr_slider_set(x, false);
        tap_due();
    }
    return true;
}
void menu_touch_event(State &s, Finger &f, const SDL_Event *e, float x, float y) {
    if (overlay_menu_open() || s.edit || s.typing || !menuptr_open() || f.btn != menuptr_menu_id() ||
        ((f.ctl == MENU_TOUCH_SLIDER || f.ctl == MENU_TOUCH_PANEL) != menuptr_slider_open()))
        f.done = true;
    if (hypotf(x-f.x0, y-f.y0) > .025f*s.h) f.moved = true;
    if (!f.done && e->type != SDL_EVENT_FINGER_CANCELED) {
        float gx, gy;
        int target = menu_touch_hit(e, &gx, &gy);
        if (f.ctl == MENU_TOUCH_SLIDER) {
            if (host_input_menu_point(e->tfinger.x, e->tfinger.y, &gx, &gy)) menuptr_slider_set(gx, false);
        } else if (e->type == SDL_EVENT_FINGER_UP && !f.moved && target == f.ctl) {
            if (target >= 0) menuptr_touch_select_at(target, true, gx, gy);
            else if (target == MENUPTR_PAGE_LEFT || target == MENUPTR_PAGE_RIGHT)
                menuptr_page_turn(target == MENUPTR_PAGE_LEFT ? -1 : 1);
            else if (target == MENU_TOUCH_PANEL) host_input_press("A", 12);
        } else if (e->type == SDL_EVENT_FINGER_MOTION && target >= 0) {
            menuptr_touch_select_at(target, false, gx, gy);
        }
    }
    f.x = x, f.y = y;
    if (e->type != SDL_EVENT_FINGER_MOTION) f.kind = F_NONE;
}

// the port's settings menu takes the fingers as its mouse (overlay.cpp)
void to_menu(const SDL_Event *e) {
    SDL_Window *win = ui_window();
    int pw = 0, ph = 0;
    if (win) SDL_GetWindowSize(win, &pw, &ph);
    SDL_Event m;
    SDL_zero(m);
    float x = e->tfinger.x * pw, y = e->tfinger.y * ph;
    m.motion.type = SDL_EVENT_MOUSE_MOTION, m.motion.x = x, m.motion.y = y;
    overlay_event(&m);
    if (e->type == SDL_EVENT_FINGER_CANCELED) {  // (taken by the system: released away from everything, no click)
        m.motion.x = m.motion.y = -10000.0f;
        overlay_event(&m);
        x = y = -10000.0f;
    }
    if (e->type != SDL_EVENT_FINGER_MOTION) {
        SDL_zero(m);
        bool down = e->type == SDL_EVENT_FINGER_DOWN;
        m.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        m.button.button = SDL_BUTTON_LEFT, m.button.down = down, m.button.clicks = 1;
        m.button.x = x, m.button.y = y;
        overlay_event(&m);
    }
}

// ---- the layout editor: a movable panel (smaller, bigger, defaults, cancel, save); drag a control to move it,
// pinch (a second finger anywhere) or the panel's - / + to size it
void editor_panel(const Layout &layout, float w, float h, Rect *panel, Rect btn[E_COUNT]) {
    float pw = std::min(w * .94f, 1.5f * h), gap = .01f * h;
    float header = std::max(.06f * h, 28.0f), bh = std::max(.10f * h, 48.0f), ph = header + bh + gap * 2;
    float x0 = std::max(0.0f, w - pw) * layout.editor_x, y0 = std::max(0.0f, h - ph) * layout.editor_y;
    *panel = {x0, y0, x0 + pw, y0 + ph, true};
    float bw = (pw - gap * (E_COUNT + 1)) / E_COUNT, by0 = y0 + header + gap;
    for (int i = 0; i < E_COUNT; i++)
        btn[i] = {x0 + gap + i * (bw + gap), by0, x0 + gap + i * (bw + gap) + bw, by0 + bh, true};
}

void edit_begin(State &s) {
    if (s.edit) { s.edit_request = false; return; }
    ++g_layout_generation;
    menuptr_mix_cancel();
    reset_bow_drag(s);
    cancel_item_gestures(s);
    s.edit = true, s.edit_request = false, s.sel = -1, s.pinch = false;
    s.save_failed = false;
    s.saved = s.layout;
    for (Finger &f : s.f) f.kind = F_NONE;
    s.stick_on = false, s.run = false, s.held = 0;
    fprintf(stderr, "[touch] layout editor\n");
}
void edit_end(State &s, bool keep, bool = true) {
    if (keep && !save_layout_file(s.layout, COMMON_PATH)) {
        s.save_failed = true;
        return;
    }
    Layout layout = keep ? s.layout : s.saved;
    s.edit = false, s.sel = -1, s.pinch = false;
    install_common_layout(s, layout);
}
const int ZONE_SEL = 100;  // (s.sel / a finger's ctl: a HUD part, ZONE_SEL + its TZ_*)
const int STATS_SEL = ZONE_SEL + TZ_COUNT;  // ([Performance] ShowStats: the frame rate and temperature plate)
float stats_grab[2];  // (where on the plate the finger took it)

void clamp_place(State &s, int i) {
    float wmax = s.w / s.h;
    s.layout.x[i] = std::clamp(s.layout.x[i], .03f, wmax - .03f);
    s.layout.y[i] = std::clamp(s.layout.y[i], .03f, .97f);
    s.layout.scale[i] = std::clamp(s.layout.scale[i], i == C_CORNER ? .7f : .5f, i == C_CORNER ? 1.3f : 2.2f);
}

void edit_event(State &s, const SDL_Event *e, float x, float y) {
    if (e->type == SDL_EVENT_FINGER_DOWN) {
        Finger *f = nullptr;
        for (Finger &g : s.f)
            if (g.kind == F_NONE) { f = &g; break; }
        if (!f) return;
        *f = {};
        f->id = e->tfinger.fingerID, f->x = f->x0 = x, f->y = f->y0 = y, f->ctl = -1;
        for (const Finger &g : s.f)
            if (&g != f && g.kind == F_EDIT_PANEL) { f->kind = F_MENU; return; }
        Rect panel, btn[E_COUNT];
        editor_panel(s.layout, s.w, s.h, &panel, btn);
        for (int i = 0; i < E_COUNT; i++)
            if (btn[i].in(x, y)) {
                f->kind = F_MENU;  // (held until it lifts: nothing under it moves)
                if (i == E_SMALLER || i == E_BIGGER) {
                    if (s.sel >= 0 && s.sel < C_COUNT) s.layout.scale[s.sel] += i == E_BIGGER ? .1f : -.1f, clamp_place(s, s.sel);
                } else if (i == E_RESET) {
                    s.layout = defaults(COMMON_BASE);
                    publish_zones(s.layout);
                    g_style = s.layout.style;
                } else {
                    edit_end(s, i == E_SAVE);
                    f->kind = F_NONE;
                }
                return;
            }
        if (panel.in(x, y)) { f->kind = F_EDIT_PANEL; return; }
        Finger *drag = nullptr;
        for (Finger &g : s.f)
            if (&g != f && g.kind == F_EDIT && g.ctl >= 0) drag = &g;
        if (s.pinch || (drag && drag->ctl >= C_COUNT)) { f->kind = F_MENU; return; }  // HUD parts cannot be pinched
        if (drag) {  // a second finger: pinch the control being dragged
            s.pinch = true, s.pinch_d0 = std::max(1.0f, hypotf(x - drag->x, y - drag->y)), s.pinch_s0 = s.layout.scale[drag->ctl];
            f->kind = F_EDIT;
            return;
        }
        if (perfstats_visible()) {  // the frame rate plate: dragged like the HUD's parts, its place saved on the lift
            float x0, y0, x1, y1;
            if (perfstats_panel_rect(&x0, &y0, &x1, &y1) && x >= x0 && x <= x1 && y >= y0 && y <= y1) {
                stats_grab[0] = x - x0, stats_grab[1] = y - y0;
                f->kind = F_EDIT, f->ctl = STATS_SEL, s.sel = STATS_SEL;
                return;
            }
        }
        int c = hit(s.layout, x, y, s.w, s.h, nullptr, 1.0f, true, false, s.in_quest, true, control_profile(s));
        if (c < 0 && control_profile(s) >= 0) {  // Visible buttons stay editable; HUD handles beat only their enlarged touch areas.
            for (int k = 0; k < TZ_COUNT && c < 0; k++)
                if (editor_zone_rect(s.layout, k, s.w, s.h, s.in_quest).in(x, y)) c = ZONE_SEL + k;
        }
        if (c < 0) c = hit(s.layout, x, y, s.w, s.h, nullptr, 1.5f, true, false, s.in_quest, true, control_profile(s));
        f->kind = F_EDIT, f->ctl = c;
        s.sel = c;
        return;
    }
    Finger *f = finger(s, e->tfinger.fingerID);
    if (!f) return;
    if (e->type == SDL_EVENT_FINGER_MOTION) {
        float dx = x - f->x, dy = y - f->y;
        f->x = x, f->y = y;
        if (f->kind == F_EDIT_PANEL) {
            Rect panel, btn[E_COUNT];
            editor_panel(s.layout, s.w, s.h, &panel, btn);
            float tx = s.w - (panel.x1 - panel.x0), ty = s.h - (panel.y1 - panel.y0);
            s.layout.editor_x = tx > 0 ? std::clamp(s.layout.editor_x + dx / tx, 0.0f, 1.0f) : 0;
            s.layout.editor_y = ty > 0 ? std::clamp(s.layout.editor_y + dy / ty, 0.0f, 1.0f) : 0;
            return;
        }
        if (f->kind != F_EDIT) return;
        if (f->ctl == STATS_SEL) {
            float x0, y0, x1, y1;
            if (perfstats_panel_rect(&x0, &y0, &x1, &y1))
                perfstats_set_pos(x - stats_grab[0] + (x1 - x0) * .5f, y - stats_grab[1] + (y1 - y0) * .5f, s.w, s.h);
            return;
        }
        if (s.pinch) {
            Finger *a = nullptr, *b = nullptr;
            for (Finger &g : s.f)
                if (g.kind == F_EDIT) (a ? b : a) = &g;
            int c = a && a->ctl >= 0 ? a->ctl : b && b->ctl >= 0 ? b->ctl : -1;
            if (a && b && c >= 0 && c < C_COUNT) s.layout.scale[c] = s.pinch_s0 * hypotf(a->x - b->x, a->y - b->y) / s.pinch_d0, clamp_place(s, c);
        } else if (f->ctl >= ZONE_SEL) {  // a HUD part: in the canvas' units (the HUD keeps its 16:9 shape: squeeze)
            int k = f->ctl - ZONE_SEL;
            if (k < 0 || k >= TZ_COUNT) return;
            Pic pic = picture(s.w, s.h);
            s.layout.zx[k] = std::clamp(s.layout.zx[k] + dx * 1280.0f / pic.w / squeeze(), -1400.0f, 1400.0f);
            s.layout.zy[k] = std::clamp(s.layout.zy[k] + dy * 720.0f / pic.h / squeeze_y(), -800.0f, 800.0f);
            publish_zones(s.layout);
        } else if (f->ctl >= 0) {
            s.layout.x[f->ctl] += (from_right(s.layout, f->ctl) ? -dx : dx) / s.h;
            s.layout.y[f->ctl] -= dy / s.h;
            clamp_place(s, f->ctl);
        }
        return;
    }
    if (f->kind == F_EDIT) {
        s.pinch = false;
        if (f->ctl == STATS_SEL) perfstats_save_pos();
    }
    f->kind = F_NONE;
}

}  // namespace

extern "C" bool touch_event(const SDL_Event *e) {
    if (e->type != SDL_EVENT_FINGER_DOWN && e->type != SDL_EVENT_FINGER_MOTION && e->type != SDL_EVENT_FINGER_UP &&
        e->type != SDL_EVENT_FINGER_CANCELED)
        return false;
    TapAfterUnlock tap_after;  // (declared first: it runs after the lock is released)
    std::lock_guard<std::mutex> l(g_lock);
    State &s = g_s;
    ensure_loaded(s);
    bool classic = s.layout.style == STYLE_CLASSIC;
    uint64_t now = SDL_GetTicksNS();
    s.last_ns = now, s.touched = true;
    SDL_Window *win = ui_window();
    int pw = 0, ph = 0;
    if (win) SDL_GetWindowSizeInPixels(win, &pw, &ph);
    if (pw <= 0 || ph <= 0) return true;
    s.w = (float)pw, s.h = (float)ph;
    float x = e->tfinger.x * s.w, y = e->tfinger.y * s.h;
    validate_bow_drag(s);
    Zones z = zones();
    if (!art_touch_enabled(s, z)) cancel_art_input(s);
    if (e->type == SDL_EVENT_FINGER_DOWN) {  // [ART-DIAG] where the arts panel thinks it is vs where the finger landed
        static uint64_t diag_ns;
        if (now - diag_ns > 500000000ull) {
            diag_ns = now;
            Rect r = zone_rect(z, TZ_ARTS, s.w, s.h);
            fprintf(stderr, "[ART-DIAG] down x=%.2f y=%.2f | arts rect %.2f,%.2f..%.2f,%.2f in=%d (aspect %.3f)\n",
                    e->tfinger.x, e->tfinger.y, r.x0/s.w, r.y0/s.h, r.x1/s.w, r.y1/s.h, (int)r.in(x,y), g_render_aspect);
        }
    }
    if (s.edit && !overlay_menu_open()) { edit_event(s, e, x, y); return true; }
    if (overlay_menu_open()) release_dpad(s), cancel_button_camera(s);
    if (overlay_menu_open() || s.menu || (!g_visible && !s.auto_wait)) cancel_item_gestures(s);
    if (e->type == SDL_EVENT_FINGER_DOWN) {
        Finger *f = nullptr;
        for (Finger &g : s.f)
            if (g.kind == F_NONE) { f = &g; break; }
        if (!f) return true;
        *f = {};
        f->id = e->tfinger.fingerID, f->x = f->x0 = x, f->y = f->y0 = y, f->t0 = now;
        if (overlay_menu_open()) {
            f->kind = F_MENU;
            bool other = false;
            for (Finger &g : s.f)
                if (&g != f && g.kind == F_MENU && g.part) other = true;
            f->part = !other;  // (the menu's mouse: the first finger only)
            if (f->part) to_menu(e);
            return true;
        }
        float gx, gy;
        if (!s.typing && mix_pause_point(e->tfinger.x, e->tfinger.y, s.w, s.h, &gx, &gy) && menuptr_mix_pause_at(gx, gy)) {
            f->kind = F_MENU, f->part = 0;  // Stop on DOWN; consume this whole finger without native A/B or a release tap.
            return true;
        }
        if (!g_visible && !s.auto_wait) {
            int part = 0;
            if (g_gear_only && hit(s.layout, x, y, s.w, s.h, &part, 1.22f, false, s.menu, s.in_quest, false) == C_SETTINGS) {
                f->kind = F_BUTTON, f->ctl = C_SETTINGS, f->part = part;  // (a tap opens the menu, as when they show)
                tap_due();
                return true;
            }
            if (menu_touch_begin(s, *f, e)) return true;
            if (art_touch_begin(s, *f, z, x, y)) return true;
            f->kind = F_CAMERA;  // (hidden: a drag still turns the camera)
            return true;
        }
        Rect item = zone_rect(z, TZ_ITEM, s.w, s.h),
             arts = zone_rect(z, TZ_ARTS, s.w, s.h), target = zone_rect(z, TZ_TARGET, s.w, s.h);
        int part = 0, c = hit(s.layout, x, y, s.w, s.h, &part, 1.22f, classic && !floating_stick_enabled(s), s.menu, s.in_quest, false, control_profile(s));
        if (!classic && (c == C_R || c == C_DODGE || c == C_CORNER || c == C_RSECOND || c == C_AMMO_UP || c == C_AMMO_DOWN) && item.in(x, y))
            c = -1;  // (narrow screens: their default places, and B's in layouts saved before, reach the item bar)
        int arrow = 0;
        // These arrows are drawn above normal controls: give their entire gesture the same ownership.
        if (item.ok && !s.menu && config_live_touch_show(TB_ITEM_ARROWS))
            for (int d = -1; d <= 1; d += 2) {
                Geo g = item_arrow(item, d, s.h);
                if (hypotf(x - g.c.x, y - g.c.y) < g.r * 1.2f) arrow = d;
            }
        if (arrow) c = -1;
        else for (int ammo : {C_AMMO_DOWN, C_AMMO_UP}) {
            if (!in_mode(ammo, s.menu, s.in_quest, 0)) continue;
            Geo g = place(s.layout, ammo, s.w, s.h);
            if (hypotf(x - g.c.x, y - g.c.y) < g.r * 1.2f) { c = ammo; part = 0; break; }
        }
        Geo stick = place(s.layout, C_STICK, s.w, s.h);
        // Only the visible stick owns a menu overlap, not the floating stick's whole activation area.
        bool on_stick = in_mode(C_STICK, s.menu, s.in_quest, ranged_layout_profile(control_profile(s))) &&
                        ((!floating_stick_enabled(s) && hypotf(x-stick.c.x, y-stick.c.y) < stick.r*1.22f) ||
                         (s.stick_on && (hypotf(x-s.bx, y-s.by) < stick.r*1.22f ||
                                        hypotf(x-s.kx, y-s.ky) < stick.r*KNOB*1.25f)));
        int core_part = 0;
        if (c >= 0 && !s.menu && item.in(x, y) &&
            (DEFS[c].buttons || c == C_ATTACK || c == C_CORNER || is_combo(c)) &&
            hit(s.layout, x, y, s.w, s.h, &core_part, 1.0f, classic && !floating_stick_enabled(s),
                s.menu, s.in_quest, false, control_profile(s), true) < 0)
            c = -1;  // Let item swipes start through invisible game-button padding.
        if (classic && c == C_STICK) {
            f->kind = s.stick_on ? F_MENU : F_STICK;
            f->ctl = c;
            if (!s.stick_on) {
                Geo g = place(s.layout, C_STICK, s.w, s.h);
                s.stick_on = true, s.bx = g.c.x, s.by = g.c.y;
                stick_to(s, x, y);
            }
        } else if (c == C_RSTICK) {
            bool held = false;
            for (const Finger &g : s.f) if (g.kind == F_RSTICK) held = true;
            f->kind = held ? F_MENU : F_RSTICK, f->ctl = c;
        } else if (c >= 0 && !is_ammo(c) && !arrow && !on_stick && !item.in(x, y) && !target.in(x, y) && arts.in(x, y) &&
                   hit(s.layout, x, y, s.w, s.h, &core_part, 1.0f, classic && !floating_stick_enabled(s),
                       s.menu, s.in_quest, false, control_profile(s), true) < 0 && art_touch_begin(s, *f, z, x, y)) {
            return true; // A live Art panel owns invisible button padding; visible controls keep priority.
        } else if (c >= 0) {
            f->kind = F_BUTTON, f->ctl = c, f->part = part;
            // Xth 0.2.5: a combo button either holds the whole chord (ComboSimultaneous) or
            // reveals its tokens one at a time every 30 ms (ordered combo).
            if (is_combo(c)) {
                f->combo_mask = live_combo_or_default(control_profile(s), c - C_COMBO);
                f->combo_simul = config_live_touch_combo_simultaneous() != 0;
                f->combo_t0 = now;
            } else f->combo_mask = 0;
            if (c == C_DPAD_TOGGLE) {
                config_toggle_touch_dpad();
                if (!config_live_touch_show(TB_DPAD)) release_dpad(s);
                f->done = true;
            }
            if (c == C_RSTICK_TOGGLE) {
                if (g_right_stick_visible.fetch_xor(1))
                    for (Finger &g : s.f) if (&g != f && g.kind == F_RSTICK) g.kind = F_NONE;
                f->done = true;
            }
            f->btn = is_ranged(c) ? ranged_buttons(c, s.drawn, ranged_layout_profile(control_profile(s))) : 0;
            if (is_ammo(c)) {
                itembar_touch_cancel();
                s.item_arrow_source = false;
                f->part = 2;
                if (s.menu) f->done = true;
                else { open_bar(s, *f, now); ammo_step(s, c == C_AMMO_UP ? 1 : -1, true); }
            }
            tap_due();
        } else if (arrow) {
            itembar_touch_cancel();
            f->kind = F_ITEM, f->part = 1;
            f->item_arrow = true;
            open_bar(s, *f, now);
            itembar_touch_scroll(arrow), s.item_dir = arrow, s.item_flash = now + 200 * MS, tap_due();
            s.item_arrow_source = true;
            f->step_at = now + 70 * MS;
        } else if (!s.menu && item.in(x, y)) {
            itembar_touch_cancel();
            s.item_arrow_source = false;
            f->kind = F_ITEM;
        } else if (!s.menu && target.in(x, y)) {
            f->kind = F_TARGET;
        } else if (art_touch_begin(s, *f, z, x, y)) {
            return true;
        } else if (!on_stick && menu_touch_begin(s, *f, e)) {
            return true;
        } else if (in_mode(C_STICK, s.menu, s.in_quest, ranged_layout_profile(control_profile(s))) && in_stick_zone(s, x, y, item)) {
            f->kind = s.stick_on ? F_MENU : F_STICK;
            f->ctl = C_STICK;
            if (!s.stick_on) {
                s.stick_on = true;
                Geo g = place(s.layout, C_STICK, s.w, s.h);
                s.bx = floating_stick_enabled(s) ? x : g.c.x;
                s.by = floating_stick_enabled(s) ? y : g.c.y;
                stick_to(s, x, y);
            }
        } else {
            f->kind = F_CAMERA;
        }
        begin_bow_drag(s, *f, x, y);
        recompute_held(s);
        static int dbg = -1;  // (MHGU_TOUCH_LOG=1: what each finger landed on)
        if (dbg < 0) dbg = getenv("MHGU_TOUCH_LOG") != nullptr;
        if (dbg)
            fprintf(stderr, "[touch] finger %.0f,%.0f of %.0fx%.0f: kind %d control %d part %d, buttons %llx; zones %d%d%d\n",
                    x, y, s.w, s.h, f->kind, f->ctl, f->part, (unsigned long long)s.held, item.ok, arts.ok, target.ok);
        return true;
    }
    Finger *f = finger(s, e->tfinger.fingerID);
    if (!f) return true;
    if (f->kind == F_GAME_MENU) {
        menu_touch_event(s, *f, e, x, y);
        return true;
    }
    if (f->kind == F_MENU) {
        if (overlay_menu_open() && f->part) to_menu(e);
        if (e->type != SDL_EVENT_FINGER_MOTION) f->kind = F_NONE;
        return true;
    }
    if (e->type == SDL_EVENT_FINGER_MOTION) {
        float dx = x - f->x, dy = y - f->y;
        bool was_moved = f->moved;
        if (hypotf(x - f->x0, y - f->y0) > .025f * s.h) f->moved = true;
        if (f->kind == F_ARTS && f->moved) f->kind = F_CAMERA, dx = x - f->x0, dy = y - f->y0;  // (a drag: the camera)
        if (f->kind == F_CAMERA && s.menu) {  // a drag moves the cursor, following the finger, a step every so far
            f->swipe += dx, f->swipe_y += dy;
            float ax = fabsf(f->swipe), ay = fabsf(f->swipe_y), step = .075f * s.h;
            if (now >= s.step_ns && std::max(ax, ay) >= step) {
                bool across = ax > ay;
                pulse(s, across ? (f->swipe > 0 ? DPAD_RIGHT : DPAD_LEFT) : (f->swipe_y > 0 ? DPAD_DOWN : DPAD_UP), 70 * MS);
                s.step_ns = now + 130 * MS;  // (time to let go between steps: the game reads a press, not a hold)
                f->swipe = across ? f->swipe - copysignf(step, f->swipe) : 0;
                f->swipe_y = across ? 0 : f->swipe_y - copysignf(step, f->swipe_y);
                tap_due();
            }
        } else if (move_bow_drag(s, *f, x, y, now)) {
            // Charge direction has its own channel; ordinary camera/aim drags stay below.
        } else if (slide_chord(s, *f, x, y, now)) {
            // A fast swipe across a second button holds both (the chord); no camera from this finger.
        } else if (move_button_camera(s, *f, x, y, was_moved, now)) {
            // Keep the held button while its finger steers the camera.
        } else if (f->kind == F_CAMERA) {
            s.cam_dx += dx, s.cam_dy += dy, s.cam_ns = now;
        } else if (f->kind == F_STICK) stick_to(s, x, y);
        else if (item_gesture(*f)) {  // Keep the same finger for continuous selection and reversals.
            item_motion(s, *f, dx, dy, now);
        } else if (f->kind == F_BUTTON && is_dpad(f->ctl)) {  // the d-pad: the direction the thumb is in now
            int part = dpad_part(place(s.layout, f->ctl, s.w, s.h), x, y, f->part);
            if (part != f->part) f->part = part, recompute_held(s), tap_due();
        } else if (!classic && f->kind == F_BUTTON && (f->ctl == C_ATTACK || f->ctl == C_CORNER)) {  // sliding along it: another part
            int part = 0, c = hit(s.layout, x, y, s.w, s.h, &part, 1.22f, false, false, s.in_quest, false, control_profile(s));
            if (c == f->ctl && part != f->part) f->part = part, recompute_held(s), tap_due();
        } else if (!classic && f->kind == F_BUTTON && (f->ctl == C_HEAVY || f->ctl == C_LIGHT)) {  // from one attack to the other
            int part = 0, c = hit(s.layout, x, y, s.w, s.h, &part, 1.22f, false, false, s.in_quest, false, control_profile(s));
            if ((c == C_HEAVY || c == C_LIGHT) && (c != f->ctl || part != f->part)) f->ctl = c, f->part = part, recompute_held(s), tap_due();
        } else if (!classic && f->kind == F_BUTTON && (f->ctl == C_DODGE || f->ctl == C_R)) {  // a thumb sliding onto the attacks
            int part = 0, c = hit(s.layout, x, y, s.w, s.h, &part, 1.22f, false, false, s.in_quest, false, control_profile(s));
            if (c == C_ATTACK || c == C_CORNER || c == C_HEAVY || c == C_LIGHT) f->ctl = c, f->part = part, recompute_held(s);
        }
        f->x = x, f->y = y;
        return true;
    }
    // up / cancelled. (Where the finger lifted counts too: a quick flick can come with no motion between its down and
    // its up, and on the item bar that was a tap: the item used instead of the bar turned)
    bool was_moved = f->moved;
    if (hypotf(x - f->x0, y - f->y0) > .025f * s.h) f->moved = true;
    if (e->type == SDL_EVENT_FINGER_UP && !move_bow_drag(s, *f, x, y, now) && !slide_chord(s, *f, x, y, now))
        move_button_camera(s, *f, x, y, was_moved, now);  // (a very fast flick can have no motion events
                                                          //  between its down and its up: the chord is
                                                          //  still tried at the lift point)
    if (s.bow_drag_finger == f - s.f) {
        bool cancel = e->type == SDL_EVENT_FINGER_CANCELED;
        mousecam_bow_drag_end(cancel);
        s.bow_drag_finger = -1;
        if (cancel) s.bow_drag_hunter = 0;
    }
    if (item_gesture(*f) && e->type == SDL_EVENT_FINGER_UP && !f->done)
        item_motion(s, *f, x - f->x, y - f->y, now);
    bool tap = !f->moved && now - f->t0 < 300 * MS && e->type == SDL_EVENT_FINGER_UP;
    bool cancel = e->type == SDL_EVENT_FINGER_CANCELED;
    if (f->kind == F_BUTTON && !f->done && !cancel && now - f->t0 < MIN_PRESS) {  // (a quick tap is held long enough for the game,
        uint64_t b = finger_buttons(*f);                                                 // which reads the buttons at
        if (b) pulse(s, b, MIN_PRESS - (now - f->t0), 0, is_dpad(f->ctl));              // its own update rate)
    }
    if (f->kind == F_STICK) s.stick_on = false, s.run = false;
    if (f->kind == F_EDIT) s.pinch = false;
    if (item_gesture(*f) && cancel) cancel_item_gestures(s);
    if (f->kind == F_ITEM && tap && !f->done && !f->bar_open && !f->part && now - f->t0 < 220 * MS &&
        fabsf(f->swipe) < .02f * s.h && fabsf(f->swipe_y) < .02f * s.h) {
        pulse(s, B(BTN_Y), 80 * MS);
        tap_due();  // a tap: that bar slot's item, or Y on the native bar
    }
    if (f->kind == F_ARTS && tap && !f->done && f->part >= 0 && f->part < 3) {
        uint64_t buttons = weapon_art_buttons(f->part);
        if (buttons) {
#ifdef __OHOS__
            // Hold the virtual gamepad's d-pad button for 500 ms (see art_vpad_hold): the game keeps deciding the
            // hunter's action from the buttons every frame, so the button has to stay down for the evade to run.
            {
                int sdl = -1;
                if (buttons & (1ull << BTN_UP)) sdl = 11;          // SDL_GAMEPAD_BUTTON_DPAD_UP
                else if (buttons & (1ull << BTN_RIGHT)) sdl = 14;  // ... DPAD_RIGHT
                else if (buttons & (1ull << BTN_DOWN)) sdl = 12;   // ... DPAD_DOWN
                else if (buttons & (1ull << BTN_LEFT)) sdl = 13;   // ... DPAD_LEFT
                if (sdl >= 0) art_vpad_hold(sdl), g_art_vpad_until = now + 500 * MS;
                else pulse(s, buttons, 500 * MS, 0, false, true);
            }
#else
            pulse(s, buttons, 500 * MS, 0, false, true),
#endif
                s.art_row = f->ctl, s.art_flash = now + 250 * MS, tap_due();
        }
    }
    if (f->kind == F_BUTTON && f->ctl == C_LOCK && tap && !cancel && s.in_quest && !s.menu && !overlay_menu_open() &&
        config_live_lock_on()) {
        s.lock = !s.lock, s.hunt_ns = now;
        fprintf(stderr, "[touch] lock-on %s (virtual button)\n", s.lock ? "on" : "off");
    }
    bool target_hold = f->kind == F_TARGET && !f->moved && !cancel && now - f->t0 >= 500 * MS;
    if (f->kind == F_TARGET && (tap || target_hold)) {
        tap_due();
        if (!config_live_lock_on()) {  // (the original game's: L turns the camera to the target, once)
            if (tap) pulse(s, B(BTN_L), 60 * MS);
        } else if (target_hold) {
            s.lock = !s.lock, s.hunt_ns = now;
            fprintf(stderr, "[touch] lock-on %s (target held)\n", s.lock ? "on" : "off");
        } else if (s.lock) {  // (already on: the next large monster, around, as the newer games)
            mousecam_target_cycle();
            fprintf(stderr, "[touch] lock-on: next target\n");
        } else {
            s.lock = true, s.hunt_ns = now;
            fprintf(stderr, "[touch] lock-on on\n");
        }
    }
    // the settings button: a tap opens the port's menu (a long press opened the editor: touch_input)
    if (f->kind == F_BUTTON && f->ctl == C_SETTINGS && !f->done && e->type == SDL_EVENT_FINGER_UP) overlay_toggle_settings();
    if (s.menu) s.tap_ns = 0;  // (in the game's menus L turns pages: no double tap there)
    else if (f->kind == F_CAMERA && tap) {  // a double tap on the camera's part centres it (L)
        if (now - s.tap_ns < 350 * MS && hypotf(x - s.tap_x, y - s.tap_y) < .08f * s.h) pulse(s, B(BTN_L), 60 * MS), s.tap_ns = 0;
        else s.tap_ns = now, s.tap_x = x, s.tap_y = y;
    }
    f->kind = F_NONE;
    recompute_held(s);
    return true;
}

extern "C" uint64_t touch_input(bool pad_connected, bool typing, uint64_t *buttons, int *lx, int *ly, int *rx, int *ry,
                                float *cam_dx, float *cam_dy) {
    TapAfterUnlock tap_after;  // (declared first: it runs after the lock is released)
    g_virtual_right_stick_active.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> l(g_lock);
    State &s = g_s;
    ensure_loaded(s);
    s.art_rx = s.art_ry = 0;
    s.typing = typing;
    uint64_t now = SDL_GetTicksNS();
    bool menu = overlay_menu_open();
    if (menu || typing || s.edit) menuptr_mix_cancel();
    uint32_t hunter = weapon_hunter();
    play_seen(hunter);
    bool quest = presence_in_quest();
    int weapon = quest ? weapon_type() : -1;
    if (quest != s.in_quest) {
        clear_layout_input(s);
        s.sel = -1, s.pinch = false;
    }
    s.detected_weapon = weapon;
    s.in_quest = quest;
    config_set_touch_profile(UNIVERSAL_LAYOUT);
    validate_bow_drag(s);
    // (a bow or a gun being aimed draws on the layer of the game's menus, and it is the hunt's controls that it needs)
    bool game = game_menu() && !weapon_aiming(hunter);
    int ranged = display_ranged(s);
    bool classic = s.layout.style == STYLE_CLASSIC;
    s.drawn = weapon_drawn();
    g_bow_type = weapon_bow_type();
    if (ranged != g_ranged.load()) {  // (a weapon in hand or gone: the other layout, under the same fingers)
        g_ranged = ranged;
    }
    if (game != s.menu) {  // Menu input changes, but the quest's controls remain in place under held fingers.
        s.menu = game;
        if (!game) for (Finger &f : s.f) if (f.kind == F_GAME_MENU) f.done = true;
        cancel_button_camera(s);
        release_dpad(s);  // Do not turn a camera press into menu navigation, or the reverse.
        if (game) cancel_item_gestures(s);
        static int dbg = -1;
        if (dbg < 0) dbg = getenv("MHGU_TOUCH_LOG") != nullptr;
        if (dbg) fprintf(stderr, "[touch] game menu %s (last seen %.0f ms ago, limit %.0f)\n", game ? "open" : "closed",
                         (now - g_menu_ns.load()) / 1e6, stale_limit() / 1e6);
    }
    for (Finger &f : s.f)
        if (f.kind == F_BUTTON && !f.done && !in_mode(f.ctl, game, s.in_quest, ranged)) {
            f.done = true;
            cancel_button_camera(s);
        }
    recompute_held(s);
    // the editor, asked for from the settings menu (which closes itself: settings_panel.cpp): once it has closed
    if (s.edit_request && !menu) edit_begin(s);
    // a long press on the settings button opens the editor; on L, it turns the lock-on on or off
    for (Finger &f : s.f) {
        if (f.kind != F_BUTTON || f.done) continue;
        if (f.ctl == C_SETTINGS && now - f.t0 > 700 * MS && !menu) {
            f.done = true;
            edit_begin(s);
            break;
        }
        // (no long press on L any more: the lock-on is the target icon's alone)
    }
    int mode = config_live_touch_controls();
#ifdef __ANDROID__
    bool screen = true;
#else
    bool screen = s.touched;  // (a desktop: Auto shows them once a finger has touched the screen)
#endif
    bool visible = s.edit || (!typing && (mode == TOUCH_ON || (mode == TOUCH_AUTO && !pad_connected && screen)));
    s.auto_wait = !s.edit && !typing && mode == TOUCH_AUTO && !pad_connected && !screen;
    bool was_visible = g_visible.exchange(visible);
    if (!visible || menu || s.menu || s.edit) cancel_item_gestures(s);
    if (!visible || menu || s.menu || s.edit) reset_bow_drag(s);
    if (menu || s.menu || s.edit) cancel_button_camera(s);
    if (!art_touch_enabled(s, zones())) cancel_art_input(s);
    for (Finger &f : s.f)
        if (f.kind == F_GAME_MENU && (menu || typing || s.edit || !menuptr_open() || f.btn != menuptr_menu_id()))
            f.done = true;
    if (was_visible && !visible) {
        cancel_button_camera(s);
        for (Finger &f : s.f)
            if (f.kind == F_BUTTON || f.kind == F_STICK || f.kind == F_RSTICK) f.kind = F_NONE;
        s.stick_on = false;
        s.held = 0;
        for (Pulse &p : s.pulse) if (!p.art) p.until = 0;
    }
    // (hidden, by a controller or by Off: the settings button alone stays, or a phone without a controller had no way
    // back to the menu but clearing the app's data)
    g_gear_only = !visible && !typing && screen;
    {
        static int was = -1;
        if (was != (int)visible) {
            fprintf(stderr, "[touch] controls %s (setting %d, controller %d, typing %d, editor %d)\n",
                    visible ? "shown" : "hidden", mode, (int)pad_connected, (int)typing, (int)s.edit);
            was = visible;
        }
    }
    // The moved HUD follows the touch controls only: with a controller and the controls hidden the game's HUD stays
    // where it is (as before 0.3.5, when the six-slot bar gave a reason to move it for a pad too).
    g_touch_hud = visible && !typing && config_live_touch_hud() != HUD_OFF;
    bool ammo_hidden = !in_mode(C_AMMO_UP, s.menu, s.in_quest, ranged);
    bool item_hidden = !config_live_touch_show(TB_ITEM_ARROWS);
    if (ammo_hidden && s.ammo_arrow_source) {
        s.ammo_pulse = {};
        s.ammo_ready = s.ammo_hold = 0;
        s.ammo_arrow_source = false;
    }
    if (item_hidden && s.item_arrow_source) {
        itembar_touch_cancel();
        s.item_arrow_source = false;
    }
    for (Finger &f : s.f) {
        if ((ammo_hidden && f.kind == F_BUTTON && is_ammo(f.ctl)) ||
            (item_hidden && f.kind == F_ITEM && f.item_arrow)) f = {};
        if (f.kind == F_RSTICK && !in_mode(C_RSTICK, s.menu, s.in_quest, ranged)) f.kind = F_NONE;
        if (f.kind == F_BUTTON && ((!visible && f.ctl != C_SETTINGS) ||
                                 !in_mode(f.ctl, s.menu, s.in_quest, ranged_layout_profile(control_profile(s))))) {
            f.done = true;
        }
        // The press which draws a sheathed bowgun must end before X can become its reload action.
        if (f.kind == F_BUTTON && f.ctl == C_RFIRE && ranged == WEAPON_BOWGUN && s.drawn == 1 && f.btn == B(BTN_X))
            f.done = true;
    }
    validate_bow_drag(s);
    if (visible && !menu && !s.menu && !s.edit) {
        for (Finger &f : s.f) {
            if (!item_gesture(f) || f.done) continue;
            if (f.kind == F_ITEM && f.part != 3 && !f.bar_open && now - f.t0 >= 220 * MS) open_bar(s, f, now);
            item_swipe(s, f, now);
            if (f.kind == F_BUTTON && !f.moved && now >= s.ammo_ready)
                ammo_step(s, f.ctl == C_AMMO_UP ? 1 : -1, true);
        }
    }
    if (!bar_held(s) && now >= s.ammo_hold) s.bar_since = s.ammo_ready = s.ammo_hold = 0;
    if (!config_live_touch_show(TB_DPAD) || menu || s.edit) release_dpad(s);
    if (!visible || !in_mode(C_STICK, s.menu, s.in_quest, ranged_layout_profile(control_profile(s)))) s.stick_on = false;
    recompute_held(s);
    if (!visible) {
        for (Pulse &p : s.pulse) if (!p.art) p = {};
        for (Finger &f : s.f) if (f.kind == F_STICK || f.kind == F_RSTICK) f.kind = F_NONE;
        s.ammo_hold = s.ammo_ready = s.bar_since = 0;
        s.ammo_pulse = {};
        s.run = false;
    }
    // (while a menu is open the fingers are its mouse: nothing of theirs reaches the game or the menu's controller)
    if (menu) {
        for (Finger &f : s.f) if (f.kind == F_STICK || f.kind == F_RSTICK) f.kind = F_NONE;
        s.stick_on = false, s.run = false;
        s.cam_dx = s.cam_dy = 0;
        return 0;
    }
    uint64_t touch_b = 0;
#ifdef __OHOS__
    art_vpad_tick(now);   // (let an art's virtual d-pad button go after its hold)
#endif
    for (Pulse &p : s.pulse)
        if (p.until > now && now >= p.from) {
            touch_b |= p.buttons, *buttons |= p.buttons;
            if (p.art) {
                // Control Type 0 carries the art's direction in the trigger bit itself (the game starts 4000:0001 with
                // param 64 for the d-pad Down slot, exactly as on PC), so nothing is injected onto the sticks here.
                // (A Control Type whose slots ARE stick directions still needs the axes; that case is below.)
                if (p.buttons & ((1ull << 21) | (1ull << 22) | (1ull << 23))) {
                    int ax = (p.buttons & (1ull << 22)) ? 32767 : 0;
                    int ay = (p.buttons & (1ull << 21)) ? 32767 : (p.buttons & (1ull << 23)) ? -32767 : 0;
                    *rx += ax, *ry += ay;
                    s.art_rx += ax, s.art_ry += ay;
                }
            }
        }
    if (s.ammo_pulse.until > now && now >= s.ammo_pulse.from)
        touch_b |= s.ammo_pulse.buttons, *buttons |= s.ammo_pulse.buttons;
    if (now < s.ammo_hold) touch_b |= B(BTN_L), *buttons |= B(BTN_L);
    if (s.h > 0 && !s.edit) {
        float k = CAMERA_COUNTS * config_live_touch_camera() / s.h;
        *cam_dx += s.cam_dx * k, *cam_dy += s.cam_dy * k;
    }
    s.cam_dx = s.cam_dy = 0;
    if (!visible || s.edit) return touch_b;
    touch_b |= s.held;
    *buttons |= s.held;
    bool virtual_right_stick = false;
    if (s.h > 0) {
        Geo g = place(s.layout, C_RSTICK, s.w, s.h);
        for (const Finger &f : s.f) if (f.kind == F_RSTICK && !f.done && g.r > 0) {
            float dx = (f.x - g.c.x) / g.r, dy = (g.c.y - f.y) / g.r;
            float scale = 32767 / std::max(1.0f, hypotf(dx, dy));
            *rx += (int)(dx * scale), *ry += (int)(dy * scale);
            virtual_right_stick = true;
        }
    }
    g_virtual_right_stick_active.store(virtual_right_stick, std::memory_order_release);
    {
        static uint64_t was;
        // (with a gun out A fires, and the scope's window comes back after each shot)
        const uint64_t OPENS = ((g_ranged.load() || (quest && weapon_ranged(hunter))) && s.drawn == 1 ? 0 : B(BTN_A) | B(BTN_Y)) |
                               B(BTN_PLUS) | B(BTN_MINUS) | B(BTN_ZL) | B(BTN_ZR);
        if (*buttons & ~was & OPENS) g_press_ns = now;
        was = *buttons;
    }
    bool was_run = s.run;
    s.run = false;
    // The game clears its drawn bit when a sheathe starts (Valor's special sheathe included), so wait for the full
    // state: Y by itself is not enough, as holding it while sheathed is just the item key.
    if (config_live_touch_auto_r() && s.stick_on && !s.menu && s.h > 0 && weapon_sheathed()) {
        float r = DEFS[C_STICK].r * s.layout.scale[C_STICK] * s.h;
        float m = r > 0 ? hypotf((s.kx - s.bx) / r, (s.by - s.ky) / r) : 0;
        // The thumb past the rim holds native R, as on the Android mainline. Hysteresis keeps the edge quiet.
        s.run = r > 0 && m > .3f && hypotf(s.fx - s.bx, s.fy - s.by) > r * (was_run ? 1.45f : 1.60f);
        if (s.run) touch_b |= B(BTN_R), *buttons |= B(BTN_R);  // keep synthetic R through action rebinding
    }
    if (classic || s.layout_profile == UNIVERSAL_LAYOUT) {
        if (s.stick_on && s.h > 0) {
            float r = DEFS[C_STICK].r * s.layout.scale[C_STICK] * s.h;
            if (r > 0) {
                *lx += (int)((s.kx - s.bx) / r * 32767);
                *ly += (int)((s.by - s.ky) / r * 32767);
            }
        }
        return touch_b;
    }
    if (s.menu) {  // the left stick only moves the hunter; only screen swipes press the d-pad to select menu entries
        float r = DEFS[C_STICK].r * s.layout.scale[C_STICK] * s.h;
        if (s.stick_on && r > 0) {
            float dx = (s.kx - s.bx) / r, dy = -(s.ky - s.by) / r;
            float m = sqrtf(dx * dx + dy * dy);
            if (m > .04f) {
                float o = .28f + .72f * std::min(1.0f, (m - .04f) / .86f), t = o / m;
                *lx += (int)(dx * t * 32767), *ly += (int)(dy * t * 32767);
            }
        }
        return touch_b;
    }
    if (s.stick_on && s.h > 0) {
        float r = DEFS[C_STICK].r * s.layout.scale[C_STICK] * s.h;
        float dx = (s.kx - s.bx) / r, dy = -(s.ky - s.by) / r;  // (screen y is down, the stick's up)
        float m = sqrtf(dx * dx + dy * dy);
        // a tiny dead zone (4%), and the first bit of tilt already past the game's own dead zone (about a quarter):
        // the hunter moves from the first millimetre, faster the farther; full at 90% of the rim
        if (m > .04f) {
            float o = .28f + .72f * std::min(1.0f, (m - .04f) / .86f), t = o / m;
            *lx += (int)(dx * t * 32767), *ly += (int)(dy * t * 32767);
        }
    }
    return touch_b;
}

extern "C" bool touch_visible(void) { return g_visible; }
extern "C" void touch_art_axes(int *rx, int *ry) {
    std::lock_guard<std::mutex> l(g_lock);
    if (rx) *rx = g_s.art_rx;
    if (ry) *ry = g_s.art_ry;
}
extern "C" bool touch_drawn(void) {
    MenuGeom pause;
    return g_visible || g_gear_only || menuptr_mix_pause_region(&pause);
}

extern "C" void touch_edit_begin(void) {
    std::lock_guard<std::mutex> l(g_lock);
    g_s.edit_request = true;
}

extern "C" void touch_edit_cancel(void) {  // (the settings menu stayed open: "Cancel" in its unsaved-changes dialog)
    std::lock_guard<std::mutex> l(g_lock);
    g_s.edit_request = false;
}

extern "C" bool touch_virtual_right_stick_active(void) {
    return g_virtual_right_stick_active.load(std::memory_order_acquire);
}

extern "C" const char *touch_icon_button_name(int button) {
    if (button < 0 || button >= TOUCH_ICON_BUTTON_COUNT) return "";
    static const char *const combo_names[] = {"Combined button 1", "Combined button 2", "Combined button 3",
        "Combined button 4", "Combined button 5", "Combined button 6"};
    return button >= 16 && button < 16 + TOUCH_COMBOS ? combo_names[button - 16] : DEFS[ICON_CONTROLS[button]].name;
}
extern "C" int touch_icon_builtin_count(void) { return BUILTIN_ICON_COUNT; }
extern "C" const char *touch_icon_builtin_name(int choice) {
    return choice >= 1 && choice <= BUILTIN_ICON_COUNT ? BUILTIN_ICONS[choice - 1].name : "";
}
extern "C" uint64_t touch_layout_generation(void) {
    std::lock_guard<std::mutex> l(g_lock);
    ensure_loaded(g_s);
    return g_layout_generation;
}
extern "C" bool touch_icon_get(int button, int *choice, char hash[TOUCH_ICON_HASH_SIZE]) {
    if (button < 0 || button >= TOUCH_ICON_BUTTON_COUNT) return false;
    std::lock_guard<std::mutex> l(g_lock);
    ensure_loaded(g_s);
    const IconChoice &ic = g_s.layout.icons[ICON_CONTROLS[button]];
    if (choice) *choice = ic.choice;
    if (hash) SDL_strlcpy(hash, ic.hash, TOUCH_ICON_HASH_SIZE);
    return true;
}
extern "C" bool touch_icon_set(int button, int choice, const char *hash, uint64_t expected_generation) {
    if (button < 0 || button >= TOUCH_ICON_BUTTON_COUNT || choice < -1 || choice > BUILTIN_ICON_COUNT) return false;
    std::lock_guard<std::mutex> l(g_lock);
    ensure_loaded(g_s);
    if (g_s.edit || expected_generation != g_layout_generation) return false;
    if (choice == -1) {
        std::vector<unsigned char> pixels;
        int w, h;
        if (!load_icon_pixels(hash, pixels, &w, &h)) return false;
    }
    Layout layout = g_s.layout;
    IconChoice &ic = layout.icons[ICON_CONTROLS[button]];
    ic = {};
    ic.choice = choice;
    if (choice == -1) SDL_strlcpy(ic.hash, hash, sizeof ic.hash);
    if (!save_layout_file(layout, COMMON_PATH)) return false;
    install_common_layout(g_s, layout);
    return true;
}

extern "C" bool touch_template_info(int slot, char *name, int name_size) {
    if (name && name_size > 0) name[0] = 0;
    if (slot < 0 || slot >= TOUCH_TEMPLATE_COUNT) return false;
    std::lock_guard<std::mutex> l(g_lock);
    char path[40], stored_name[TOUCH_TEMPLATE_NAME_MAX];
    template_path(slot, path, sizeof path);
    Layout layout;
    Config combos = config_editable();
    if (!load_layout_file(&layout, path, stored_name, &combos)) return false;
    if (name && name_size > 0) SDL_utf8strlcpy(name, stored_name, name_size);
    return true;
}

extern "C" bool touch_template_save(int slot, const char *name) {
    if (slot < 0 || slot >= TOUCH_TEMPLATE_COUNT || !template_name_valid(name)) return false;
    std::lock_guard<std::mutex> l(g_lock);
    ensure_loaded(g_s);
    char path[40];
    template_path(slot, path, sizeof path);
    Config combos = config_editable();
    char error[192];
    return config_validate(&combos, error, sizeof error) && save_layout_file(g_s.layout, path, name, &combos);
}

extern "C" bool touch_template_use(int slot) {
    if (slot < 0 || slot >= TOUCH_TEMPLATE_COUNT) return false;
    std::lock_guard<std::mutex> l(g_lock);
    State &s = g_s;
    ensure_loaded(s);
    if (s.edit) return false;
    char path[40], name[TOUCH_TEMPLATE_NAME_MAX];
    template_path(slot, path, sizeof path);
    Layout layout;
    Config combos = config_editable();
    const char *staged = "touch_layout_common.txt.apply";
    if (!load_layout_file(&layout, path, name, &combos) || !save_layout_file(layout, staged)) return false;
    char error[192];
    if (!config_save_with_companion(&combos, staged, COMMON_PATH, error, sizeof error)) {
        remove(staged);
        fprintf(stderr, "[touch] template not applied: %s\n", error);
        return false;
    }
    install_common_layout(s, layout);
    return true;
}

extern "C" void touch_lock_toggle(void) {
    std::lock_guard<std::mutex> l(g_lock);
    g_s.lock = !g_s.lock, g_s.hunt_ns = SDL_GetTicksNS();
    fprintf(stderr, "[touch] lock-on %s (controller)\n", g_s.lock ? "on" : "off");
}

// The lock-on: the camera turned to the target again and again (L tapped: the game's target camera; with no target,
// behind the hunter), while the hunt camera turns and the player is neither turning it (a finger, the right stick, the
// mouse: cam_input) nor pressing another button (L held with A / Y turns the item bar). Off by itself once the hunt
// camera has not run for 10 s, unless persistent lock-on keeps the player's choice until manually turned off.
extern "C" uint64_t touch_lock_buttons(uint64_t buttons, bool cam_input) {
    std::lock_guard<std::mutex> l(g_lock);
    State &s = g_s;
    uint64_t now = SDL_GetTicksNS();
    uint32_t hunter = weapon_hunter();
    bool hunt = mousecam_active() || g_ranged.load() || weapon_ranged(hunter) || weapon_aiming(hunter);
    if (hunt) s.hunt_ns = now;
    if (s.lock && !config_live_persistent_lock_on() && now - s.hunt_ns > 10000 * MS) {
        s.lock = false;
        fprintf(stderr, "[touch] lock-on off (no hunt camera)\n");
    }
    if (cam_input) s.cam_ns = now;
    const uint64_t others = B(BTN_A) | B(BTN_B) | B(BTN_X) | B(BTN_Y) | B(BTN_R) | B(BTN_ZR) | B(BTN_ZL) | B(BTN_L);
    (void)buttons, (void)others;
    if (s.lock && !config_live_lock_on()) s.lock = false;  // (turned off in the settings)
    bool on = s.lock && !s.edit && hunt && !overlay_menu_open() && !s.menu;
    g_lock_shots = on;
    g_lock_follow = on && now - s.cam_ns > LOCK_AFTER_DRAG;
    return 0;  // (no L presses: the hunt camera follows the monster itself, hle/mousecam.c)
}

// (the hunt camera's thread, hle/mousecam.c) the lock-on is on and the player is not turning the camera
extern "C" bool touch_lock_active(void) { return g_lock_follow.load(); }
extern "C" bool touch_lock_on(void) { return g_lock_shots.load(); }

// The app goes to the background (Android): every finger is gone (their ups will not come)
static void reset_touch_input(State &s) {
    menuptr_mix_cancel();
    reset_bow_drag(s);
    itembar_touch_cancel();
    for (Finger &f : s.f) f.kind = F_NONE;
    for (Pulse &p : s.pulse) p.until = 0;
    s.stick_on = false, s.run = false, s.held = 0, s.cam_dx = s.cam_dy = 0, s.pinch = false;
    s.art_rx = s.art_ry = 0;
    s.ammo_hold = s.ammo_ready = s.bar_since = 0;
    s.ammo_pulse = {};
    s.ammo_arrow_source = s.item_arrow_source = false;
}

extern "C" void touch_reset(void) {
    std::lock_guard<std::mutex> l(g_lock);
    reset_touch_input(g_s);
}

extern "C" void touch_background(void) {
    std::lock_guard<std::mutex> l(g_lock);
    g_resume_menu = g_resume_menu.load() || g_s.menu;
    reset_touch_input(g_s);
}

extern "C" void touch_hud_piece(int zone, float game_x, float game_y, float canvas_x, float canvas_y,
                                 float offset_x, float offset_y) {
    (void)game_x;
    if (zone < 0 || zone >= TZ_COUNT) return;
    if (zone == TZ_ARTS && !(std::isfinite(game_y) && std::isfinite(canvas_x) && std::isfinite(canvas_y))) return;
    EditorZone &z = g_build_editor[zone];
    float x = canvas_x - offset_x, y = canvas_y - offset_y;
    if (!z.bounds.ok || z.aspect != g_render_aspect || z.anchor != g_ui_anchor_aspect || z.moved != (g_touch_hud != 0)) {
        z = {{x, y, x, y, true}, g_render_aspect, g_ui_anchor_aspect, g_touch_hud != 0};
    } else {
        z.bounds.x0 = std::min(z.bounds.x0, x), z.bounds.x1 = std::max(z.bounds.x1, x);
        z.bounds.y0 = std::min(z.bounds.y0, y), z.bounds.y1 = std::max(z.bounds.y1, y);
    }
    if (zone == TZ_ARTS) {
        g_build_arts.push_back({game_y, canvas_x, canvas_y});
        return;
    }
    if (g_build.n[zone] >= 32) return;
    int i = g_build.n[zone]++;
    g_build.cx[zone][i] = canvas_x, g_build.cy[zone][i] = canvas_y;
}

extern "C" void touch_hud_menu(void) { g_build_menu = true; }

extern "C" void touch_hud_art_slot(float game_y, int slot) {
    if (slot < 0 || slot >= 3 || !std::isfinite(game_y)) return;
    g_build.art_slot_mask |= 1u << slot;
    g_build.art_slot_y[slot] = game_y;
}

static void finish_art_frame(void) {
    if (g_build_arts.empty()) return;
    // Compact the whole frame so the number of pieces in the first rows cannot hide the last row.
    std::sort(g_build_arts.begin(), g_build_arts.end(), [](const ArtPiece &a, const ArtPiece &b) { return a.game_y < b.game_y; });
    float *x = g_build.cx[TZ_ARTS], *y = g_build.cy[TZ_ARTS];
    x[0] = x[1] = g_build_arts.front().x, y[0] = y[1] = g_build_arts.front().y;
    g_build.n[TZ_ARTS] = 2;  // the two corners of the whole panel, for zone_rect
    int &n = g_build.art_count;
    n = 0;
    for (const ArtPiece &p : g_build_arts) {
        x[0] = std::min(x[0], p.x), x[1] = std::max(x[1], p.x);
        y[0] = std::min(y[0], p.y), y[1] = std::max(y[1], p.y);
        if (!n || p.game_y - g_build.art_rows[n - 1].game_y1 > ART_ROW_GAP) {
            if (n < 3) g_build.art_rows[n++] = {p.game_y, p.game_y, p.y, p.y};
        } else {
            ArtRow &r = g_build.art_rows[n - 1];
            r.game_y1 = p.game_y;
            r.canvas_y0 = std::min(r.canvas_y0, p.y), r.canvas_y1 = std::max(r.canvas_y1, p.y);
        }
    }
}

extern "C" void touch_hud_frame(void) {
    if (g_build_menu) g_menu_ns = SDL_GetTicksNS();
    g_build_menu = false;
    finish_art_frame();
    // Each part keeps its last observed frame until it ages out. An item-only frame must not erase a ready art
    // or refresh an absent target; a frame now and then without a part must not turn its tap into a camera drag.
    bool any = false;
    for (int k = 0; k < TZ_COUNT; k++) any |= g_build.n[k] != 0;
    static uint64_t last;
    uint64_t t = SDL_GetTicksNS();
    if (last && t - last < 2000 * MS) g_frame_ns = (g_frame_ns * 7 + (t - last)) / 8;
    last = t;
    static int dbg = -1, frames, with;  // (MHGU_TOUCH_LOG: how many presented frames had them, every 2 s)
    static uint64_t since;
    if (dbg < 0) dbg = getenv("MHGU_TOUCH_LOG") != nullptr;
    if (dbg) {
        uint64_t now = SDL_GetTicksNS();
        frames++, with += any;
        if (now - since > 2000 * MS) {
            fprintf(stderr, "[touch] hud parts in %d of %d frames (item %d arts %zu target %d)\n", with, frames, g_build.n[TZ_ITEM],
                    g_build_arts.size(), g_build.n[TZ_TARGET]);
            since = now, frames = with = 0;
        }
    }
    if (any || g_build.art_slot_mask) {
        std::lock_guard<std::mutex> l(g_zone_lock);
        if (g_build.art_slot_mask) {
            g_zones.art_slot_mask = g_build.art_slot_mask;
            memcpy(g_zones.art_slot_y, g_build.art_slot_y, sizeof g_zones.art_slot_y);
            g_zones.art_slot_ns = t;
        }
        if (g_build.n[TZ_ARTS]) {
            g_zones.art_count = g_build.art_count;
            std::copy_n(g_build.art_rows, g_build.art_count, g_zones.art_rows);
        }
        for (int k = 0; k < TZ_COUNT; k++) {
            int n = g_build.n[k];
            if (!n) continue;
            g_zones.n[k] = n;
            memcpy(g_zones.cx[k], g_build.cx[k], n * sizeof(float));
            memcpy(g_zones.cy[k], g_build.cy[k], n * sizeof(float));
            g_zones.ns[k] = t;
            // Editing keeps each part independently; gameplay still expires its live hit regions.
            if (g_build_editor[k].bounds.ok) g_editor_zones[k] = g_build_editor[k];
        }
    }
    g_build_arts.clear();
    memset(g_build.n, 0, sizeof g_build.n);
    g_build.art_slot_mask = 0;
    for (EditorZone &z : g_build_editor) z = {};
}

// ------------------------------------------------------------------ drawing (game thread)
namespace {

const ImU32 INK = IM_COL32(244, 232, 200, 255), GOLD = IM_COL32(222, 186, 96, 255), BRONZE = IM_COL32(112, 76, 34, 255),
            DEEP = IM_COL32(28, 20, 15, 255), GLOW = IM_COL32(255, 214, 92, 255), RED = IM_COL32(176, 34, 30, 255),
            MOSS = IM_COL32(80, 142, 54, 255), WINE = IM_COL32(50, 25, 24, 255);

ImU32 fade(ImU32 c, float a) {
    return (c & 0x00ffffffu) | ((ImU32)std::clamp(((c >> 24) & 0xff) * a, 0.0f, 255.0f) << 24);
}
ImVec2 P(ImVec2 c, float s, float x, float y) { return ImVec2(c.x + x * s, c.y + y * s); }
ImVec2 add(ImVec2 a, ImVec2 b, float k) { return ImVec2(a.x + b.x * k, a.y + b.y * k); }

void sword(ImDrawList *dl, ImVec2 c, float s, float dx, float dy, ImU32 col) {
    float n = sqrtf(dx * dx + dy * dy);
    dx /= n, dy /= n;
    float px = -dy, py = dx;
    ImVec2 b0(c.x - dx * .25f * s, c.y - dy * .25f * s), tip(c.x + dx * .9f * s, c.y + dy * .9f * s);
    ImVec2 sh(tip.x - dx * .22f * s, tip.y - dy * .22f * s);
    float w = .12f * s;
    ImVec2 blade[5] = {ImVec2(b0.x + px * w, b0.y + py * w), ImVec2(sh.x + px * w, sh.y + py * w), tip,
                       ImVec2(sh.x - px * w, sh.y - py * w), ImVec2(b0.x - px * w, b0.y - py * w)};
    dl->AddConvexPolyFilled(blade, 5, col);
    dl->AddLine(ImVec2(b0.x + px * .4f * s, b0.y + py * .4f * s), ImVec2(b0.x - px * .4f * s, b0.y - py * .4f * s), col,
                .14f * s);
    ImVec2 hilt(b0.x - dx * .42f * s, b0.y - dy * .42f * s);
    dl->AddLine(b0, hilt, col, .12f * s);
    dl->AddCircleFilled(ImVec2(hilt.x - dx * .06f * s, hilt.y - dy * .06f * s), .11f * s, col);
}

// the heavy attack: a great sword, point up (a broad blade with its fuller, a wide guard, the grip and pommel)
// a sword along u, its point toward +u, centred on c: the blade (and its fuller), the guard across, the grip, the pommel
void sword_along(ImDrawList *dl, ImVec2 c, ImVec2 u, float len, float bw, float guard, ImU32 col, ImU32 deep, bool fuller) {
    ImVec2 n(-u.y, u.x), base = add(c, u, -.18f * len), tip = add(c, u, .62f * len), sh = add(tip, u, -bw * 1.1f);
    ImVec2 blade[5] = {add(base, n, bw * .5f), add(sh, n, bw * .5f), tip, add(sh, n, -bw * .5f), add(base, n, -bw * .5f)};
    dl->AddConvexPolyFilled(blade, 5, col);
    if (fuller) dl->AddLine(add(base, u, bw * .3f), add(sh, u, -bw * .2f), deep, bw * .22f);
    dl->AddLine(add(base, n, guard * .5f), add(base, n, -guard * .5f), col, bw * .55f);
    ImVec2 grip = add(base, u, -.2f * len);
    dl->AddLine(base, grip, col, bw * .42f);
    dl->AddCircleFilled(add(grip, u, -bw * .2f), bw * .38f, col, 16);
}

void heavy_blade(ImDrawList *dl, ImVec2 c, float s, ImU32 col, ImU32 deep) {
    ImVec2 b[5] = {P(c, s, -.25f, .28f), P(c, s, -.25f, -.5f), P(c, s, 0, -.9f), P(c, s, .25f, -.5f), P(c, s, .25f, .28f)};
    dl->AddConvexPolyFilled(b, 5, col);
    dl->AddLine(P(c, s, 0, .18f), P(c, s, 0, -.55f), deep, .075f * s);         // (the fuller)
    dl->AddRectFilled(P(c, s, -.5f, .28f), P(c, s, .5f, .42f), col, .04f * s);  // (the guard)
    dl->AddRectFilled(P(c, s, -.075f, .42f), P(c, s, .075f, .76f), col);       // (the grip)
    dl->AddCircleFilled(P(c, s, 0, .83f), .105f * s, col, 16);                 // (the pommel)
}

// a crescent: the trail of a slash (thickest in its middle, tapering to points), from angle a0 to a1 round c
void crescent(ImDrawList *dl, ImVec2 c, float r, float width, float a0, float a1, ImU32 col) {
    const int N = 18;
    ImVec2 pts[2 * (N + 1)];
    for (int i = 0; i <= N; i++) {
        float t = (float)i / N, a = a0 + (a1 - a0) * t, ri = r - width * sinf(PI * t);
        pts[i] = ImVec2(c.x + cosf(a) * r, c.y + sinf(a) * r);
        pts[2 * N + 1 - i] = ImVec2(c.x + cosf(a) * ri, c.y + sinf(a) * ri);
    }
    dl->AddConcavePolyFilled(pts, 2 * (N + 1), col);
}

// the light attack: a slim blade pointing up and right, quick: three speed streaks along it on the side it comes from
void light_blade(ImDrawList *dl, ImVec2 c, float s, ImU32 col) {
    const float dx = .7071f, dy = -.7071f, nx = -.7071f, ny = -.7071f;  // (the blade's way; the side behind it)
    ImVec2 m = P(c, s, -nx * .16f, -ny * .16f);
    static const float off[3] = {.36f, .56f, .76f}, len[3] = {.62f, .46f, .3f}, alpha[3] = {.85f, .6f, .38f};
    for (int i = 0; i < 3; i++) {
        ImVec2 o(m.x + nx * off[i] * s + dx * .06f * s, m.y + ny * off[i] * s + dy * .06f * s);
        dl->AddLine(ImVec2(o.x - dx * len[i] * s, o.y - dy * len[i] * s), ImVec2(o.x + dx * len[i] * s * .7f, o.y + dy * len[i] * s * .7f),
                    fade(col, alpha[i]), .085f * s);
    }
    sword(dl, m, s * .9f, 1, -1, col);
}

void padlock(ImDrawList *dl, ImVec2 c, float s, bool closed, ImU32 col, ImU32 deep) {
    float sx = closed ? 0 : .28f;  // (open: the shackle swung up and to the right)
    dl->PathArcTo(P(c, s, sx, -.18f), .34f * s, PI, 2 * PI, 16);
    dl->PathStroke(col, 0, .13f * s);
    dl->AddLine(P(c, s, sx + .34f, -.18f), P(c, s, sx + .34f, closed ? .02f : -.1f), col, .13f * s);
    dl->AddLine(P(c, s, sx - .34f, -.18f), P(c, s, sx - .34f, .02f), col, .13f * s);
    dl->AddRectFilled(P(c, s, -.5f, -.02f), P(c, s, .5f, .72f), col, .1f * s);
    dl->AddCircleFilled(P(c, s, 0, .3f), .11f * s, deep, 12);
    dl->AddLine(P(c, s, 0, .3f), P(c, s, 0, .52f), deep, .08f * s);
}

void icon(ImDrawList *dl, Icon ic, ImVec2 c, float r, ImU32 col, ImU32 deep) {
    float s = r * .62f;
    switch (ic) {
    case I_ATTACK:
        sword_along(dl, c, PILL_U, r * 1.45f, r * .3f, r * .6f, col, deep, true);
        break;
    case I_DODGE: {  // a roll: a curled arrow with motion lines
        float ar = .5f * s;
        dl->PathArcTo(ImVec2(c.x + .08f * s, c.y), ar, PI * .85f, PI * 2.35f, 24);
        dl->PathStroke(col, 0, .16f * s);
        float a = PI * 2.35f;
        ImVec2 e(c.x + .08f * s + cosf(a) * ar, c.y + sinf(a) * ar);
        dl->AddTriangleFilled(ImVec2(e.x - .26f * s, e.y - .16f * s), ImVec2(e.x + .12f * s, e.y - .3f * s),
                              ImVec2(e.x + .08f * s, e.y + .12f * s), col);
        for (int i = 0; i < 3; i++)
            dl->AddLine(P(c, s, -.95f, -.25f + .25f * i), P(c, s, -.62f, -.25f + .25f * i), col, .09f * s);
        break;
    }
    case I_SHIELD: {
        ImVec2 sh[5] = {P(c, s, -.55f, -.62f), P(c, s, .55f, -.62f), P(c, s, .55f, .05f), P(c, s, 0, .7f), P(c, s, -.55f, .05f)};
        dl->AddConvexPolyFilled(sh, 5, col);
        dl->AddLine(P(c, s, 0, -.45f), P(c, s, 0, .45f), deep, .1f * s);
        dl->AddLine(P(c, s, -.36f, -.12f), P(c, s, .36f, -.12f), deep, .1f * s);
        break;
    }
    case I_BURST: {  // a special move: an eight-point burst
        ImVec2 pts[16];
        for (int i = 0; i < 16; i++) {
            float a = i * PI / 8 - PI / 2, rr = (i % 2 ? .34f : .82f) * s;
            pts[i] = ImVec2(c.x + cosf(a) * rr, c.y + sinf(a) * rr);
        }
        for (int i = 0; i < 16; i += 2) {
            dl->AddTriangleFilled(c, pts[(i + 15) % 16], pts[i], col);
            dl->AddTriangleFilled(c, pts[i], pts[i + 1], col);
        }
        dl->AddCircleFilled(c, .2f * s, deep, 12);
        break;
    }
    case I_TARGET_SELECT: {  // the next target: a reticle between two arrows
        dl->AddCircle(c, .38f * s, col, 20, .11f * s);
        dl->AddCircleFilled(c, .1f * s, col);
        for (int i = 0; i < 4; i++) {
            float a = i * PI * .5f;
            dl->AddLine(ImVec2(c.x + cosf(a) * .26f * s, c.y + sinf(a) * .26f * s),
                        ImVec2(c.x + cosf(a) * .52f * s, c.y + sinf(a) * .52f * s), col, .1f * s);
        }
        for (int d = -1; d <= 1; d += 2)
            dl->AddTriangleFilled(P(c, s, .95f * d, 0), P(c, s, .68f * d, -.24f), P(c, s, .68f * d, .24f), col);
        break;
    }
    case I_LOCK:
        padlock(dl, c, s, true, col, deep);
        break;
    case I_CAMERA: {  // centre the camera: a camera
        dl->AddRectFilled(P(c, s, -.66f, -.36f), P(c, s, .66f, .44f), col, .12f * s);
        dl->AddRectFilled(P(c, s, -.24f, -.54f), P(c, s, .24f, -.3f), col, .06f * s);
        dl->AddCircleFilled(P(c, s, 0, .05f), .27f * s, deep, 18);
        dl->AddCircleFilled(P(c, s, 0, .05f), .15f * s, col, 14);
        break;
    }
    case I_MENU:
        for (int i = -1; i <= 1; i++) dl->AddRectFilled(P(c, s, -.55f, i * .38f - .08f), P(c, s, .55f, i * .38f + .08f), col, .05f * s);
        break;
    case I_MAP: {
        ImVec2 m[6] = {P(c, s, -.7f, -.45f), P(c, s, -.24f, -.6f), P(c, s, .24f, -.45f), P(c, s, .7f, -.6f),
                       P(c, s, .7f, .5f), P(c, s, -.7f, .62f)};
        dl->AddConvexPolyFilled(m, 6, col);
        dl->AddLine(P(c, s, -.24f, -.6f), P(c, s, -.24f, .52f), deep, .07f * s);
        dl->AddLine(P(c, s, .24f, -.45f), P(c, s, .24f, .62f), deep, .07f * s);
        dl->AddCircleFilled(P(c, s, .45f, -.05f), .1f * s, RED);
        break;
    }
    case I_MINUS:
        dl->AddRectFilled(P(c, s, -.58f, -.12f), P(c, s, .58f, .12f), col, .06f * s);
        break;
    case I_RUN: {  // a running boot with speed lines
        ImVec2 boot[6] = {P(c, s, -.12f, -.62f), P(c, s, .22f, -.62f), P(c, s, .22f, .2f), P(c, s, .62f, .32f),
                          P(c, s, .62f, .56f), P(c, s, -.18f, .56f)};
        dl->AddConvexPolyFilled(boot, 3, col);
        dl->AddRectFilled(P(c, s, -.18f, -.62f), P(c, s, .22f, .56f), col, .06f * s);
        dl->AddRectFilled(P(c, s, -.18f, .22f), P(c, s, .62f, .56f), col, .12f * s);
        for (int i = 0; i < 3; i++)
            dl->AddLine(P(c, s, -.88f, -.36f + .3f * i), P(c, s, -.36f, -.36f + .3f * i), col, .1f * s);
        break;
    }
    case I_SHEATHE: {  // a sword sliding down into its scabbard
        ImVec2 sc[4] = {P(c, s, -.22f, -.08f), P(c, s, .22f, -.08f), P(c, s, .16f, .82f), P(c, s, -.16f, .82f)};
        dl->AddConvexPolyFilled(sc, 4, col);  // (the scabbard)
        dl->AddLine(P(c, s, -.3f, .12f), P(c, s, .3f, .12f), deep, .07f * s);  // (its band)
        dl->AddRectFilled(P(c, s, -.42f, -.26f), P(c, s, .42f, -.14f), col, .04f * s);  // (the guard, at its mouth)
        dl->AddRectFilled(P(c, s, -.07f, -.62f), P(c, s, .07f, -.26f), col);  // (the grip)
        dl->AddCircleFilled(P(c, s, 0, -.68f), .1f * s, col, 14);  // (the pommel)
        for (int d = -1; d <= 1; d += 2)  // (down arrows beside it: in it goes)
            dl->AddTriangleFilled(P(c, s, .62f * d, .38f), P(c, s, .44f * d, .1f), P(c, s, .8f * d, .1f), col);
        break;
    }
    case I_SHOT: {  // a shell flying up and to the right, its trail behind it
        ImVec2 u(.7071f, -.7071f), n(.7071f, .7071f), b = add(c, u, -.12f * s), m = add(c, u, .3f * s), t = add(c, u, .78f * s);
        float w = .27f * s;
        ImVec2 body[5] = {add(b, n, w), add(m, n, w), t, add(m, n, -w), add(b, n, -w)};
        dl->AddConvexPolyFilled(body, 5, col);
        dl->AddLine(add(add(b, u, .17f * s), n, w), add(add(b, u, .17f * s), n, -w), deep, .07f * s);  // (its band)
        for (int k = -1; k <= 1; k++) {
            ImVec2 o = add(add(c, u, -.34f * s), n, k * .24f * s);
            dl->AddLine(o, add(o, u, -(k ? .34f : .54f) * s), fade(col, k ? .7f : 1.0f), .09f * s);
        }
        break;
    }
    case I_BOW: {  // a bow drawn, up and to the right, the arrow on its string
        const float at = -PI * .25f;
        ImVec2 u(.7071f, -.7071f), n(.7071f, .7071f), o = add(c, u, -.5f * s), nock = add(c, u, -.42f * s);
        float r0 = .95f * s, sweep = 1.0f;
        dl->PathArcTo(o, r0, at - sweep, at + sweep, 22);
        dl->PathStroke(col, 0, .13f * s);
        ImVec2 e0(o.x + cosf(at - sweep) * r0, o.y + sinf(at - sweep) * r0), e1(o.x + cosf(at + sweep) * r0, o.y + sinf(at + sweep) * r0);
        dl->AddLine(e0, nock, col, .05f * s);
        dl->AddLine(nock, e1, col, .05f * s);
        ImVec2 tip = add(c, u, .92f * s), sh = add(c, u, .56f * s);
        dl->AddLine(add(c, u, -.62f * s), sh, col, .08f * s);
        dl->AddTriangleFilled(tip, add(sh, n, .17f * s), add(sh, n, -.17f * s), col);
        dl->AddLine(add(add(c, u, -.62f * s), n, .13f * s), add(c, u, -.42f * s), col, .06f * s);  // (its fletching)
        dl->AddLine(add(add(c, u, -.62f * s), n, -.13f * s), add(c, u, -.42f * s), col, .06f * s);
        break;
    }
    case I_RELOAD: {  // a shell in a turning arrow
        float ar = .68f * s, a1 = PI * 1.55f;
        dl->PathArcTo(c, ar, -PI * .35f, a1, 28);
        dl->PathStroke(col, 0, .13f * s);
        ImVec2 e(c.x + cosf(a1) * ar, c.y + sinf(a1) * ar);
        dl->AddTriangleFilled(ImVec2(e.x + .34f * s, e.y + .02f * s), ImVec2(e.x - .1f * s, e.y - .3f * s), ImVec2(e.x - .1f * s, e.y + .3f * s), col);
        ImVec2 sh[5] = {P(c, s, -.17f, .34f), P(c, s, -.17f, -.1f), P(c, s, 0, -.38f), P(c, s, .17f, -.1f), P(c, s, .17f, .34f)};
        dl->AddConvexPolyFilled(sh, 5, col);
        break;
    }
    case I_SCOPE: {  // the view through a scope
        dl->AddCircle(c, .66f * s, col, 28, .13f * s);
        dl->AddCircleFilled(c, .09f * s, col, 12);
        for (int i = 0; i < 4; i++) {
            float a = i * PI * .5f;
            dl->AddLine(ImVec2(c.x + cosf(a) * .28f * s, c.y + sinf(a) * .28f * s), ImVec2(c.x + cosf(a) * .94f * s, c.y + sinf(a) * .94f * s), col, .1f * s);
        }
        break;
    }
    case I_CROUCH: {  // down on one knee: two chevrons over the ground
        for (int k = 0; k < 2; k++) {
            float y = -.5f + k * .42f;
            ImVec2 v[3] = {P(c, s, -.6f, y), P(c, s, 0, y + .42f), P(c, s, .6f, y)};
            dl->AddPolyline(v, 3, col, 0, .17f * s);
        }
        dl->AddRectFilled(P(c, s, -.7f, .5f), P(c, s, .7f, .63f), col, .05f * s);
        break;
    }
    case I_COATING: {  // a flask
        dl->AddRectFilled(P(c, s, -.17f, -.72f), P(c, s, .17f, -.2f), col, .03f * s);
        dl->AddRectFilled(P(c, s, -.27f, -.8f), P(c, s, .27f, -.66f), col, .04f * s);
        dl->AddCircleFilled(P(c, s, 0, .22f), .55f * s, col, 24);
        dl->AddCircleFilled(P(c, s, 0, .22f), .36f * s, deep, 20);
        dl->AddCircleFilled(P(c, s, 0, .3f), .24f * s, col, 16);
        break;
    }
    case I_MELEE:
        sword(dl, P(c, s, -.08f, .08f), s * 1.05f, 1, -1, col);
        break;
    case I_GATHER: {  // an open hand
        for (int i = 0; i < 4; i++) {
            float x = -.42f + i * .28f, top = i == 0 || i == 3 ? -.42f : -.66f;
            dl->AddLine(P(c, s, x, .1f), P(c, s, x, top), col, .2f * s);
            dl->AddCircleFilled(P(c, s, x, top), .1f * s, col, 10);
        }
        dl->AddLine(P(c, s, -.5f, .3f), P(c, s, -.84f, -.06f), col, .2f * s);
        dl->AddRectFilled(P(c, s, -.52f, 0), P(c, s, .52f, .66f), col, .18f * s);
        break;
    }
    case I_UP: case I_DOWN: {
        float d = ic == I_UP ? -1.0f : 1.0f;
        dl->AddTriangleFilled(P(c, s, 0, d * .78f), P(c, s, -.72f, -d * .3f), P(c, s, .72f, -d * .3f), col);
        dl->AddRectFilled(P(c, s, -.5f, d > 0 ? -.72f : .44f), P(c, s, .5f, d > 0 ? -.5f : .66f), fade(col, .7f), .04f * s);
        break;
    }
    case I_GEAR:
        dl->AddCircleFilled(c, .5f * s, col, 24);
        for (int i = 0; i < 8; i++) {
            float a = i * PI * .25f;
            dl->AddLine(ImVec2(c.x + cosf(a) * .4f * s, c.y + sinf(a) * .4f * s),
                        ImVec2(c.x + cosf(a) * .72f * s, c.y + sinf(a) * .72f * s), col, .24f * s);
        }
        dl->AddCircleFilled(c, .22f * s, deep, 16);
        break;
    default:
        break;
    }
}

struct IconTexture {
    char hash[65] = {};
    ImTextureData texture;
    int last_frame = 0, retry_frame = 0;
    bool registered = false;
};
std::vector<std::unique_ptr<IconTexture>> g_icon_textures;
ImGuiContext *g_icon_context;
void icon_texture_shutdown(ImGuiContext *, ImGuiContextHook *) {
    // The renderer has already released GPU resources before ImGui invokes its shutdown hooks.
    for (auto &entry : g_icon_textures)
        if (entry->registered) ImGui::UnregisterUserTexture(&entry->texture);
    g_icon_textures.clear();
    g_icon_context = nullptr;
}
void icon_textures_frame() {
    if (!g_icon_context) {
        g_icon_context = ImGui::GetCurrentContext();
        ImGuiContextHook hook = {};
        hook.Type = ImGuiContextHookType_Shutdown;
        hook.Callback = icon_texture_shutdown;
        ImGui::AddContextHook(g_icon_context, &hook);
    }
    int frame = ImGui::GetFrameCount();
    for (auto it = g_icon_textures.begin(); it != g_icon_textures.end();) {
        IconTexture &entry = **it;
        ImTextureData &tex = entry.texture;
        int age = frame - entry.last_frame;
        // Several complete snapshots must have passed before requesting destruction. Vulkan's backend
        // additionally waits ImageCount frames, so neither the previous g_snap nor in-flight draws use it.
        if (age > 8 && !tex.WantDestroyNextFrame) {
            tex.WantDestroyNextFrame = true;
            if (tex.TexID == ImTextureID_Invalid && !tex.BackendUserData) tex.SetStatus(ImTextureStatus_Destroyed);
            else tex.SetStatus(ImTextureStatus_WantDestroy);
        }
        if (tex.WantDestroyNextFrame) tex.UnusedFrames = age;
        if (tex.WantDestroyNextFrame && tex.Status == ImTextureStatus_Destroyed) {
            if (entry.registered) ImGui::UnregisterUserTexture(&tex);
            it = g_icon_textures.erase(it);
        } else ++it;
    }
}
ImTextureData *icon_texture(const char *hash) {
    int frame = ImGui::GetFrameCount();
    IconTexture *entry = nullptr;
    for (auto &candidate : g_icon_textures)
        if (!strcmp(candidate->hash, hash) && !candidate->texture.WantDestroyNextFrame) { entry = candidate.get(); break; }
    if (!entry) {
        // A rapid sequence of template changes cannot keep an unbounded number of GPU textures alive.
        if (g_icon_textures.size() >= 64) return nullptr;
        g_icon_textures.emplace_back(new IconTexture);
        entry = g_icon_textures.back().get();
        SDL_strlcpy(entry->hash, hash, sizeof entry->hash);
    }
    entry->last_frame = frame;
    if (!entry->registered && frame >= entry->retry_frame) {
        std::vector<unsigned char> pixels;
        int w, h;
        if (!load_icon_pixels(hash, pixels, &w, &h)) { entry->retry_frame = frame + 60; return nullptr; }
        entry->texture.Create(ImTextureFormat_RGBA32, w, h);
        memcpy(entry->texture.Pixels, pixels.data(), pixels.size());
        entry->texture.UseColors = true;
        ImGui::RegisterUserTexture(&entry->texture);
        entry->registered = true;
    }
    return entry->registered ? &entry->texture : nullptr;
}
bool custom_icon(ImDrawList *dl, const IconChoice &choice, ImVec2 c, float r, ImU32 col, float a) {
    if (choice.choice > 0 && choice.choice <= BUILTIN_ICON_COUNT) {
        icon(dl, BUILTIN_ICONS[choice.choice - 1].icon, c, r, col, fade(DEEP, a));
        return true;
    }
    if (choice.choice != -1) return false;
    ImTextureData *tex = icon_texture(choice.hash);
    if (!tex) return false; // Missing or corrupt resource: preserve the reference but show the default face.
    float scale = r * 2.0f / std::max(tex->Width, tex->Height);
    ImVec2 half(tex->Width * scale * .5f, tex->Height * scale * .5f);
    dl->AddImage(tex->GetTexRef(), ImVec2(c.x-half.x, c.y-half.y), ImVec2(c.x+half.x, c.y+half.y),
                 ImVec2(0, 0), ImVec2(1, 1), fade(IM_COL32_WHITE, a));
    return true;
}

// a disc: a soft shadow, the bronze ring with a gold rule and four studs, the dark face; pressed, it lights up
void disc(ImDrawList *dl, ImVec2 c, float r, bool pressed, float a) {
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * .07f), r * 1.05f, fade(IM_COL32(0, 0, 0, 120), a), 40);
    dl->AddCircleFilled(c, r, fade(BRONZE, a * .95f), 40);
    dl->AddCircle(c, r * .91f, fade(GOLD, a), 40, r * .06f);
    dl->AddCircleFilled(c, r * .84f, fade(pressed ? IM_COL32(92, 62, 22, 255) : DEEP, a * (pressed ? .92f : .72f)), 40);
    dl->AddCircleFilled(ImVec2(c.x, c.y - r * .2f), r * .6f, fade(IM_COL32(255, 240, 210, 255), a * .05f), 32);
    for (int i = 0; i < 4; i++) {  // (studs on the ring)
        float an = PI * .25f + i * PI * .5f, sr = r * .955f;
        ImVec2 p(c.x + cosf(an) * sr, c.y + sinf(an) * sr);
        float d = r * .07f;
        ImVec2 q[4] = {ImVec2(p.x, p.y - d), ImVec2(p.x + d, p.y), ImVec2(p.x, p.y + d), ImVec2(p.x - d, p.y)};
        dl->AddConvexPolyFilled(q, 4, fade(GOLD, a));
    }
    if (pressed) {
        dl->AddCircle(c, r * 1.1f, fade(GLOW, a * .7f), 40, r * .08f);
        dl->AddCircle(c, r * 1.2f, fade(GLOW, a * .25f), 40, r * .06f);
    }
}

void badge(ImDrawList *dl, ImFont *font, ImVec2 b, float br, const char *letter, float a) {
    if (!letter[0]) return;
    dl->AddCircleFilled(b, br, fade(IM_COL32(18, 12, 9, 255), a), 20);
    dl->AddCircle(b, br, fade(GOLD, a), 20, br * .14f);
    float fs = br * (strlen(letter) > 1 ? 1.0f : 1.3f);
    ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, letter);
    dl->AddText(font, fs, ImVec2(b.x - ts.x * .5f, b.y - ts.y * .52f), fade(INK, a), letter);
}

// the attack pill's outline (a capsule along PILL_U), as the current path
void capsule_path(ImDrawList *dl, ImVec2 c, float half, float r) {
    float an = atan2f(PILL_U.y, PILL_U.x);
    dl->PathArcTo(add(c, PILL_U, half), r, an - PI / 2, an + PI / 2, 20);
    dl->PathArcTo(add(c, PILL_U, -half), r, an + PI / 2, an + 3 * PI / 2, 20);
}
// one half (0 upper, 1 lower) of its face, from the seam out, as the current path
void half_path(ImDrawList *dl, ImVec2 c, float half, float r, int which, float seam) {
    float an = atan2f(PILL_U.y, PILL_U.x), d = which ? -1.0f : 1.0f;
    ImVec2 n(-PILL_U.y, PILL_U.x), s0 = add(c, PILL_U, d * seam);
    dl->PathLineTo(add(s0, n, which ? r : -r));
    dl->PathArcTo(add(c, PILL_U, d * half), r, an + (which ? PI / 2 : -PI / 2), an + (which ? 3 * PI / 2 : PI / 2), 20);
    dl->PathLineTo(add(s0, n, which ? -r : r));
}

void pill_body(ImDrawList *dl, Geo g, int pressed_mask, float a) {
    float r = g.r, half = r * PILL_HALF, seam = half * PILL_SEAM;
    ImVec2 c = g.c, n(-PILL_U.y, PILL_U.x);
    capsule_path(dl, ImVec2(c.x, c.y + r * .07f), half, r * 1.05f);
    dl->PathFillConvex(fade(IM_COL32(0, 0, 0, 120), a));
    capsule_path(dl, c, half, r);
    dl->PathFillConvex(fade(BRONZE, a * .95f));
    capsule_path(dl, c, half, r * .91f);
    dl->PathStroke(fade(GOLD, a), ImDrawFlags_Closed, r * .06f);
    for (int h = 0; h < 2; h++) {
        bool on = pressed_mask & (1 << h);
        half_path(dl, c, half, r * .84f, h, seam);
        dl->PathFillConvex(fade(on ? IM_COL32(92, 62, 22, 255) : DEEP, a * (on ? .92f : .72f)));
    }
    // the seam: both buttons; a gold rule each side and a stud in the middle
    bool both = (pressed_mask & 3) == 3;
    ImVec2 q[4] = {add(add(c, PILL_U, seam), n, r * .84f), add(add(c, PILL_U, seam), n, -r * .84f),
                   add(add(c, PILL_U, -seam), n, -r * .84f), add(add(c, PILL_U, -seam), n, r * .84f)};
    dl->AddConvexPolyFilled(q, 4, fade(both ? IM_COL32(120, 84, 28, 255) : IM_COL32(52, 36, 22, 255), a * .85f));
    dl->AddLine(add(add(c, PILL_U, seam), n, r * .86f), add(add(c, PILL_U, seam), n, -r * .86f), fade(GOLD, a), r * .045f);
    dl->AddLine(add(add(c, PILL_U, -seam), n, r * .86f), add(add(c, PILL_U, -seam), n, -r * .86f), fade(GOLD, a), r * .045f);
    float d = r * .13f;
    ImVec2 st[4] = {ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y)};
    dl->AddConvexPolyFilled(st, 4, fade(both ? GLOW : GOLD, a));
    if (pressed_mask & 3) {
        capsule_path(dl, c, half, r * 1.1f);
        dl->PathStroke(fade(GLOW, a * .6f), ImDrawFlags_Closed, r * .08f);
    }
}

void pill_letters(ImDrawList *dl, ImFont *font, Geo g, const char *upper, const char *lower, float a) {
    float r = g.r, fs = r * .38f;
    ImVec2 n(-PILL_U.y, PILL_U.x);
    for (int h = 0; h < 2; h++) {
        const char *t = h ? lower : upper;
        float sgn = h ? -1.0f : 1.0f;
        ImVec2 at = add(add(g.c, PILL_U, sgn * r * 2.3f), n, sgn * r * .5f), ts = font->CalcTextSizeA(fs, FLT_MAX, 0, t);
        dl->AddText(font, fs, ImVec2(at.x - ts.x * .5f + fs * .05f, at.y - ts.y * .5f + fs * .06f), fade(IM_COL32(0, 0, 0, 255), a * .8f), t);
        dl->AddText(font, fs, ImVec2(at.x - ts.x * .5f, at.y - ts.y * .5f), fade(GOLD, a), t);
    }
}

void pill(ImDrawList *dl, ImFont *font, Geo g, int pressed_mask, float a) {
    float r = g.r;
    ImVec2 c = g.c;
    pill_body(dl, g, pressed_mask, a);
    // the icons in the middle of each half (between the seam and the round end: 1.5 radii from the centre), along the
    // pill: a great sword for the heavy attack on the upper half, a small sword for the light one on the lower; the
    // game's letter engraved by the outer end of each half, on the side away from the guard
    ImU32 cu = fade(pressed_mask & 1 ? GLOW : INK, a), cl = fade(pressed_mask & 2 ? GLOW : INK, a);
    sword_along(dl, add(c, PILL_U, r * 1.5f), PILL_U, r * 2.05f, r * .46f, r * .95f, cu, fade(DEEP, a), true);
    sword_along(dl, add(c, PILL_U, -r * 1.5f), PILL_U, r * 1.25f, r * .24f, r * .6f, cl, fade(DEEP, a), false);
    pill_letters(dl, font, g, "A", "X", a);
}

// The menu layout's: the same pill, a tick to confirm on its upper half and an arrow turning back on the lower
void check_mark(ImDrawList *dl, ImVec2 c, float s, ImU32 col, ImU32 deep) {
    ImVec2 p[3] = {P(c, s, -.56f, .02f), P(c, s, -.14f, .44f), P(c, s, .62f, -.46f)};
    dl->AddPolyline(p, 3, deep, 0, s * .38f);
    dl->AddPolyline(p, 3, col, 0, s * .23f);
}

void back_arrow(ImDrawList *dl, ImVec2 c, float s, ImU32 col, ImU32 deep) {
    for (int pass = 0; pass < 2; pass++) {
        float t = pass ? s * .19f : s * .34f;
        ImU32 ink = pass ? col : deep;
        dl->PathLineTo(P(c, s, -.36f, -.3f));
        dl->PathArcTo(P(c, s, .16f, .05f), s * .35f, -PI * .5f, PI * .5f, 14);
        dl->PathLineTo(P(c, s, -.3f, .4f));
        dl->PathStroke(ink, 0, t);
        float e = pass ? 0 : s * .08f;
        dl->AddTriangleFilled(ImVec2(c.x - s * .74f - e, c.y - s * .3f), ImVec2(c.x - s * .3f + e * .4f, c.y - s * .62f - e),
                              ImVec2(c.x - s * .3f + e * .4f, c.y + s * .02f + e), ink);
    }
}

void menu_pill(ImDrawList *dl, ImFont *font, Geo g, int mask, float a) {
    float r = g.r;
    pill_body(dl, g, mask, a);
    check_mark(dl, add(g.c, PILL_U, r * 1.45f), r * .72f, fade(mask & 1 ? GLOW : INK, a), fade(DEEP, a));
    back_arrow(dl, add(g.c, PILL_U, -r * 1.45f), r * .66f, fade(mask & 2 ? GLOW : INK, a), fade(DEEP, a));
    pill_letters(dl, font, g, "A", "B", a);
}

// L and R: tabs, as the game's own pages, an arrow to their side
void tab(ImDrawList *dl, ImFont *font, Geo g, bool left, const char *t, bool pressed, float a) {
    float w = g.r * TAB_W, h = g.r * TAB_H, rd = h * .55f;
    ImVec2 p0(g.c.x - w, g.c.y - h), p1(g.c.x + w, g.c.y + h), in(g.r * .13f, g.r * .13f);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + g.r * .08f), ImVec2(p1.x, p1.y + g.r * .1f), fade(IM_COL32(0, 0, 0, 120), a), rd);
    dl->AddRectFilled(p0, p1, fade(BRONZE, a * .95f), rd);
    dl->AddRect(ImVec2(p0.x + in.x * .45f, p0.y + in.y * .45f), ImVec2(p1.x - in.x * .45f, p1.y - in.y * .45f), fade(pressed ? GLOW : GOLD, a), rd * .85f, 0, g.r * .06f);
    dl->AddRectFilled(ImVec2(p0.x + in.x, p0.y + in.y), ImVec2(p1.x - in.x, p1.y - in.y),
                      fade(pressed ? IM_COL32(92, 62, 22, 255) : DEEP, a * (pressed ? .92f : .72f)), rd * .7f);
    float d = left ? -1.0f : 1.0f, ax = g.c.x + d * w * .62f, ch = g.r * .34f;
    dl->AddTriangleFilled(ImVec2(ax + d * ch * .8f, g.c.y), ImVec2(ax - d * ch * .3f, g.c.y - ch), ImVec2(ax - d * ch * .3f, g.c.y + ch),
                          fade(pressed ? GLOW : GOLD, a));
    float fs = g.r * (t[1] ? .8f : .95f);  // (ZL / ZR: two letters in the same tab)
    ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, t), at(g.c.x - d * g.r * .28f - ts.x * .5f, g.c.y - ts.y * .52f);
    dl->AddText(font, fs, ImVec2(at.x + fs * .04f, at.y + fs * .05f), fade(IM_COL32(0, 0, 0, 255), a * .7f), t);
    dl->AddText(font, fs, at, fade(pressed ? GLOW : INK, a), t);
}

// The band's outline between two points along it, f off its middle line both ways, as the current path; a round end
// where it is one of the band's own
void band_path(ImDrawList *dl, Geo g, float s0, float s1, float f, bool cap0, bool cap1) {
    const int N = 44;
    for (int i = 0; i <= N; i++) { ImVec2 p = band_point(g, s0 + (s1 - s0) * i / N, f); dl->PathLineTo(p); }
    if (cap1) dl->PathArcTo(band_point(g, s1, 0), f, 0, -PI, 14);
    for (int i = N; i >= 0; i--) { ImVec2 p = band_point(g, s0 + (s1 - s0) * i / N, -f); dl->PathLineTo(p); }
    if (cap0) dl->PathArcTo(band_point(g, s0, 0), f, -PI * .5f, -PI * 1.5f, 14);
}
// Filled as a strip of quads (no triangulation of a shape so bent, which took in its inside; no edge smoothing between
// them, which would show as lines) with round ends
void band_fill(ImDrawList *dl, Geo g, float s0, float s1, float f, ImU32 col, bool cap0, bool cap1) {
    const int N = 44;
    ImDrawListFlags keep = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for (int i = 0; i < N; i++) {
        float a = s0 + (s1 - s0) * i / N, b = s0 + (s1 - s0) * (i + 1) / N;
        dl->AddQuadFilled(band_point(g, a, f), band_point(g, b, f), band_point(g, b, -f), band_point(g, a, -f), col);
    }
    if (cap1) { dl->PathArcTo(band_point(g, s1, 0), f, 0, -PI, 16); dl->PathFillConvex(col); }
    if (cap0) { dl->PathArcTo(band_point(g, s0, 0), f, -PI * .5f, -PI * 1.5f, 16); dl->PathFillConvex(col); }
    dl->Flags = keep;
}
ImVec2 band_along(Geo g, float s) {  // its direction at s
    ImVec2 a = band_point(g, s - g.r * .02f, 0), b = band_point(g, s + g.r * .02f, 0);
    float dx = b.x - a.x, dy = b.y - a.y, n = std::max(1e-3f, hypotf(dx, dy));
    return ImVec2(dx / n, dy / n);
}
// All three in one band round the corner: the guard along the bottom, the light attack at the bend, the heavy one up the
// side, the seam between the attacks pressing both; bits of mask: 1 heavy, 2 light, 4 guard
void corner_band(ImDrawList *dl, ImFont *font, Geo g, int mask, float a) {
    float t = g.r * BAND_T, len = g.r * BAND_LEN, s0 = len * BAND_GUARD, s1 = len * BAND_SEAM0, s2 = len * BAND_SEAM1, e = .84f * t;
    ImU32 lit = IM_COL32(92, 62, 22, 255);
    band_fill(dl, {ImVec2(g.c.x, g.c.y + t * .08f), g.r}, 0, len, t * 1.04f, fade(IM_COL32(0, 0, 0, 120), a), true, true);
    band_fill(dl, g, 0, len, t, fade(BRONZE, a * .95f), true, true);
    band_path(dl, g, 0, len, t, true, true);
    dl->PathStroke(fade(BRONZE, a * .95f), ImDrawFlags_Closed, 1.2f);  // (its outer edges smooth)
    band_path(dl, g, 0, len, t * .91f, true, true);
    dl->PathStroke(fade(GOLD, a), ImDrawFlags_Closed, t * .06f);
    auto face = [&](float from, float to, bool c0, bool c1, bool on) {
        band_fill(dl, g, from, to, e, fade(on ? lit : DEEP, a * (on ? .92f : .72f)), c0, c1);
    };
    face(0, s0, true, false, mask & 4);
    face(s0, s1, false, false, mask & 2);
    face(s2, len, false, true, mask & 1);
    bool both = (mask & 3) == 3;
    band_fill(dl, g, s1, s2, e, fade(both ? IM_COL32(120, 84, 28, 255) : IM_COL32(52, 36, 22, 255), a * .85f), false, false);
    for (float at : {s0, s1, s2}) dl->AddLine(band_point(g, at, t * .86f), band_point(g, at, -t * .86f), fade(GOLD, a), t * .045f);
    ImVec2 m = band_point(g, (s1 + s2) * .5f, 0);
    float d = t * .13f;
    ImVec2 st[4] = {ImVec2(m.x, m.y - d), ImVec2(m.x + d, m.y), ImVec2(m.x, m.y + d), ImVec2(m.x - d, m.y)};
    dl->AddConvexPolyFilled(st, 4, fade(both ? GLOW : GOLD, a));
    if (mask) {
        band_path(dl, g, 0, len, t * 1.1f, true, true);
        dl->PathStroke(fade(GLOW, a * .6f), ImDrawFlags_Closed, t * .08f);
    }
    ImU32 ch = fade(mask & 1 ? GLOW : INK, a), cl = fade(mask & 2 ? GLOW : INK, a), cg = fade(mask & 4 ? GLOW : INK, a);
    float sh = (s2 + len) * .5f, sl = (s0 + s1) * .5f, sg = s0 * .52f;
    sword_along(dl, band_point(g, sh, 0), band_along(g, sh), t * 2.05f, t * .46f, t * .95f, ch, fade(DEEP, a), true);
    sword_along(dl, band_point(g, sl, 0), band_along(g, sl), t * 1.25f, t * .24f, t * .6f, cl, fade(DEEP, a), false);
    icon(dl, I_SHIELD, band_point(g, sg, 0), t * .95f, cg, fade(DEEP, a));
    float fs = t * .38f;
    const struct { const char *t; ImVec2 at; } letters[3] = {
        {"A", band_point(g, sh + t * 1.0f, -t * .52f)}, {"X", band_point(g, sl - t * .95f, -t * .52f)}, {"R", band_point(g, sg - t * .95f, -t * .52f)}};
    for (const auto &l : letters) {
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, l.t);
        dl->AddText(font, fs, ImVec2(l.at.x - ts.x * .5f + fs * .05f, l.at.y - ts.y * .5f + fs * .06f), fade(IM_COL32(0, 0, 0, 255), a * .8f), l.t);
        dl->AddText(font, fs, ImVec2(l.at.x - ts.x * .5f, l.at.y - ts.y * .5f), fade(GOLD, a), l.t);
    }
}

// the d-pad: a round bronze well like the other buttons, a long cross on it with a cream arrow near each tip; the
// direction pressed lights its quarter of the well, and a gold arc outside the rim, which shows round the thumb
void dpad(ImDrawList *dl, Geo g, int part, float a) {
    ImVec2 c = g.c;
    float r = g.r, hw = r * .3f, len = r * .8f, edge = r * .045f;  // (an arm's half width and length, its bronze edge)
    static const float dir[4][2] = {{1, 0}, {-1, 0}, {0, -1}, {0, 1}};  // (right, left, up, down: the part's bits)
    disc(dl, c, r, false, a);
    auto lit = [&](int i) { return (part & (1 << i)) != 0; };
    for (int i = 0; i < 4; i++) {
        if (!lit(i)) continue;
        float an = atan2f(dir[i][1], dir[i][0]);
        dl->PathLineTo(c);
        dl->PathArcTo(c, r * .84f, an - PI * .25f, an + PI * .25f, 14);
        dl->PathFillConvex(fade(IM_COL32(92, 62, 22, 255), a * .9f));
        dl->PathArcTo(c, r * 1.1f, an - PI * .23f, an + PI * .23f, 14);
        dl->PathStroke(fade(GLOW, a * .85f), ImDrawFlags_None, r * .07f);
        dl->PathArcTo(c, r * 1.2f, an - PI * .18f, an + PI * .18f, 12);
        dl->PathStroke(fade(GLOW, a * .3f), ImDrawFlags_None, r * .05f);
    }
    // (the arms out from a square in the middle, one piece: drawn from the centre they would overlap there, and show)
    auto arm = [&](const float *d, float from, float to, float w, ImU32 col) {
        ImVec2 p0(c.x + d[0] * from - (d[1] != 0 ? w : 0), c.y + d[1] * from - (d[0] != 0 ? w : 0));
        ImVec2 p1(c.x + d[0] * to + (d[1] != 0 ? w : 0), c.y + d[1] * to + (d[0] != 0 ? w : 0));
        ImDrawFlags tip = d[0] > 0 ? ImDrawFlags_RoundCornersRight : d[0] < 0 ? ImDrawFlags_RoundCornersLeft
                        : d[1] < 0 ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersBottom;
        dl->AddRectFilled(ImVec2(std::min(p0.x, p1.x), std::min(p0.y, p1.y)), ImVec2(std::max(p0.x, p1.x), std::max(p0.y, p1.y)), col, w * .3f, tip);
    };
    const ImU32 face = fade(IM_COL32(60, 43, 28, 255), a * .95f), pressed = fade(IM_COL32(128, 88, 32, 255), a);
    float out = hw + edge;
    for (int i = 0; i < 4; i++) arm(dir[i], out, len + edge, out, fade(BRONZE, a));
    dl->AddRectFilled(ImVec2(c.x - out, c.y - out), ImVec2(c.x + out, c.y + out), fade(BRONZE, a));
    for (int i = 0; i < 4; i++) arm(dir[i], hw, len, hw, lit(i) ? pressed : face);
    dl->AddRectFilled(ImVec2(c.x - hw, c.y - hw), ImVec2(c.x + hw, c.y + hw), face);
    dl->AddCircleFilled(c, hw * .68f, fade(DEEP, a), 20);
    float d = hw * .36f;
    ImVec2 q[4] = {ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y)};
    dl->AddConvexPolyFilled(q, 4, fade(GOLD, a));
    for (int i = 0; i < 4; i++) {  // (the arrows; pressed, a little farther out)
        float dx = dir[i][0], dy = dir[i][1], px = -dy, py = dx, s = hw * .62f, at = r * (lit(i) ? .75f : .72f);
        ImVec2 tip(c.x + dx * at, c.y + dy * at), b0(tip.x - dx * s * 1.25f + px * s, tip.y - dy * s * 1.25f + py * s),
            b1(tip.x - dx * s * 1.25f - px * s, tip.y - dy * s * 1.25f - py * s);
        dl->AddTriangleFilled(tip, b0, b1, fade(lit(i) ? GLOW : INK, a));
    }
}

bool stick(ImDrawList *dl, ImVec2 base, ImVec2 knob, float r, float a, bool on, const IconChoice *choice = nullptr) {
    float kr = r * KNOB;
    // Imported artwork supplies the complete shape, including its transparent outline.
    if (choice && choice->choice == -1 && custom_icon(dl, *choice, knob, kr, IM_COL32_WHITE, a)) return true;
    dl->AddCircleFilled(base, r, fade(IM_COL32(10, 7, 5, 255), a * (on ? .42f : .26f)), 48);
    dl->AddCircle(base, r, fade(BRONZE, a), 48, r * .07f);
    dl->AddCircle(base, r * .955f, fade(GOLD, a * .85f), 48, r * .025f);
    for (int i = 0; i < 8; i++) {  // (eight notches: the directions)
        float an = i * PI * .25f;
        ImVec2 o(base.x + cosf(an) * r * .82f, base.y + sinf(an) * r * .82f);
        float d = r * (i % 2 ? .035f : .06f);
        ImVec2 q[4] = {ImVec2(o.x + cosf(an) * d * 1.6f, o.y + sinf(an) * d * 1.6f), ImVec2(o.x - sinf(an) * d, o.y + cosf(an) * d),
                       ImVec2(o.x - cosf(an) * d * 1.6f, o.y - sinf(an) * d * 1.6f), ImVec2(o.x + sinf(an) * d, o.y - cosf(an) * d)};
        dl->AddConvexPolyFilled(q, 4, fade(GOLD, a * .8f));
    }
    disc(dl, knob, kr, on, a);
    if (choice && custom_icon(dl, *choice, knob, kr, fade(GOLD, a), a)) return false;
    float d = kr * .32f;
    ImVec2 q[4] = {ImVec2(knob.x, knob.y - d), ImVec2(knob.x + d, knob.y), ImVec2(knob.x, knob.y + d), ImVec2(knob.x - d, knob.y)};
    dl->AddConvexPolyFilled(q, 4, fade(GOLD, a));
    return false;
}

void combo_label(int i, int profile, char *out, size_t size) {
    if (!size) return;
    config_live_touch_combo_name(i - C_COMBO, out, size);
    if (!out[0]) config_combo_text(live_combo_or_default(profile, i - C_COMBO), out, size);
}

// What a ranged control shows: the weapon profile in a hunt or the fixed bowgun-style preset outside it, and its drawn state
void ranged_face(int i, int ranged, int drawn, Icon *ic, char *letter, size_t size) {
    bool bow = ranged == WEAPON_BOW, out = drawn == 1;
    uint64_t b = ranged_buttons(i, drawn, ranged);
    *ic = i == C_RFIRE ? (bow ? I_BOW : I_SHOT)
        : i == C_RSECOND ? (!out ? I_GATHER : bow ? I_MELEE : I_RELOAD)
        : i == C_RSPECIAL ? (bow ? I_COATING : I_CROUCH)
                          : DEFS[i].icon;
    snprintf(letter, size, "%s", i == C_AMMO_UP || i == C_AMMO_DOWN ? "" : (b & B(BTN_X)) && (b & B(BTN_A)) ? "X+A" : b & B(BTN_A) ? "A"
                                  : b & B(BTN_X) ? "X" : b & B(BTN_R) ? "R" : DEFS[i].letter);
}

void control(ImDrawList *dl, ImFont *font, const Layout &l, int i, float w, float h, const State &s, float a) {
    Geo g = place(l, i, w, h);
    if (i == C_RSTICK) {
        ImVec2 knob = g.c;
        bool on = false;
        if (!s.edit) for (const Finger &f : s.f) if (f.kind == F_RSTICK && !f.done) {
            float dx = f.x - g.c.x, dy = f.y - g.c.y;
            float scale = g.r / std::max(g.r, hypotf(dx, dy));
            knob = ImVec2(g.c.x + dx * scale, g.c.y + dy * scale), on = true;
        }
        stick(dl, g.c, knob, g.r, a * (on ? 1.0f : .8f), on);
        return;
    }
    if (i == C_STICK) {
        if (s.stick_on && !s.edit) {
            bool image = stick(dl, ImVec2(s.bx, s.by), ImVec2(s.kx, s.ky), g.r, a, true, &l.icons[i]);
            if (s.run && !image) {  // (running: a gold ring round the rim, and streaks behind the knob)
                dl->AddCircle(ImVec2(s.bx, s.by), g.r * 1.12f, fade(GLOW, a * .85f), 48, g.r * .07f);
                float dx = s.kx - s.bx, dy = s.ky - s.by, n = std::max(1.0f, hypotf(dx, dy));
                dx /= n, dy /= n;
                for (int i = -1; i <= 1; i++) {
                    ImVec2 o(s.kx - dy * i * g.r * .22f, s.ky + dx * i * g.r * .22f);
                    dl->AddLine(ImVec2(o.x - dx * g.r * .55f, o.y - dy * g.r * .55f), ImVec2(o.x - dx * g.r * .95f, o.y - dy * g.r * .95f),
                                fade(GLOW, a * (i ? .5f : .8f)), g.r * .06f);
                }
            }
        }
        else if (s.edit || !floating_stick_enabled(s)) stick(dl, g.c, g.c, g.r, a * .8f, false, &l.icons[i]);
        return;
    }
    int mask = 0;
    for (const Finger &f : s.f)
        if (f.kind == F_BUTTON && !f.done) {
            if (f.ctl == i) mask |= i == C_ATTACK || i == C_MPILL ? (f.part == 2 ? 3 : 1 << f.part)
                                  : i == C_CORNER ? (f.part == 2 ? 3 : f.part == 3 ? 4 : 1 << f.part)
                                  : is_dpad(i) ? f.part : 1;
            if (i == C_HEAVY && f.ctl == C_LIGHT && f.part) mask |= 1;  // (the seam between them: both lit)
        }
    if (i < C_LAID && l.icons[i].choice) {
        // Probe the custom asset before replacing the native face, so fallback is visually identical.
        bool available = l.icons[i].choice > 0 || icon_texture(l.icons[i].hash);
        if (available) {
            float r = mask ? g.r * .95f : g.r;
            if (l.icons[i].choice == -1 && custom_icon(dl, l.icons[i], g.c, r, IM_COL32_WHITE, a)) return;
            disc(dl, g.c, r, mask != 0, a);
            custom_icon(dl, l.icons[i], g.c, r, fade(mask ? GLOW : INK, a), a);
            if (is_combo(i)) {
                char label[TOUCH_COMBO_NAME_MAX];
                combo_label(i, control_profile(s), label, sizeof label);
                float fs = r * .38f;
                ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);
                if (ts.x > r * 1.7f) fs *= r * 1.7f / ts.x, ts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);
                dl->AddText(font, fs, ImVec2(g.c.x-ts.x*.5f, g.c.y+r*.9f), fade(INK, a), label);
            } else badge(dl, font, ImVec2(g.c.x+r*.7f, g.c.y+r*.7f), r*.3f, DEFS[i].letter, a);
            return;
        }
    }
    if (i == C_DPAD_TOGGLE) {
        bool shown = config_live_touch_show(TB_DPAD) != 0;
        disc(dl, g.c, g.r, shown, a);
        dpad(dl, {g.c, g.r * .64f}, 0, a);
        if (!shown) dl->AddLine(ImVec2(g.c.x-g.r*.65f,g.c.y+g.r*.65f), ImVec2(g.c.x+g.r*.65f,g.c.y-g.r*.65f), fade(GOLD,a), g.r*.12f);
        return;
    }
    if (i == C_RSTICK_TOGGLE) {
        bool shown = g_right_stick_visible.load() != 0;
        disc(dl, g.c, g.r, shown, a);
        stick(dl, g.c, g.c, g.r * .68f, a, shown);
        if (!shown) dl->AddLine(ImVec2(g.c.x - g.r * .62f, g.c.y + g.r * .62f),
                                ImVec2(g.c.x + g.r * .62f, g.c.y - g.r * .62f), fade(GOLD, a), g.r * .1f);
        return;
    }
    if (i == C_ATTACK) { pill(dl, font, g, mask, a); return; }
    if (i == C_MPILL) { menu_pill(dl, font, g, mask, a); return; }
    if (is_tab(i)) { tab(dl, font, g, i == C_ML || i == C_MZL, DEFS[i].letter, mask != 0, a); return; }
    if (i == C_CORNER) { corner_band(dl, font, g, mask, a); return; }
    if (l.style != STYLE_CLASSIC && (i == C_HEAVY || i == C_LIGHT)) {  // (a great sword, a small one, as on the pill)
        float r = mask ? g.r * .95f : g.r;
        disc(dl, g.c, r, mask != 0, a);
        ImU32 col = fade(mask ? GLOW : INK, a);
        if (i == C_HEAVY) sword_along(dl, ImVec2(g.c.x - PILL_U.x * r * .08f, g.c.y - PILL_U.y * r * .08f), PILL_U, r * 1.55f, r * .36f, r * .72f, col, fade(DEEP, a), true);
        else sword_along(dl, ImVec2(g.c.x - PILL_U.x * r * .05f, g.c.y - PILL_U.y * r * .05f), PILL_U, r * 1.2f, r * .2f, r * .5f, col, fade(DEEP, a), false);
        badge(dl, font, ImVec2(g.c.x + r * .7f, g.c.y + r * .7f), r * .3f, DEFS[i].letter, a);
        ImVec2 at;
        float size;
        if (i == C_LIGHT && separate_seam(l, w, h, &at, &size)) {  // (between the two: both)
            bool both = false;
            for (const Finger &f : s.f) both |= f.kind == F_BUTTON && !f.done && f.ctl == C_LIGHT && f.part;
            float d = size * .55f;
            ImVec2 q[4] = {ImVec2(at.x, at.y - d), ImVec2(at.x + d, at.y), ImVec2(at.x, at.y + d), ImVec2(at.x - d, at.y)};
            dl->AddConvexPolyFilled(q, 4, fade(both ? GLOW : GOLD, a));
        }
        return;
    }
    if (is_dpad(i)) { dpad(dl, g, mask, a); return; }
    bool scope_r = i == C_R || i == C_RAIM;
    if (!scope_r && ((l.style == STYLE_CLASSIC && DEFS[i].buttons) || DEFS[i].icon == I_LETTER || DEFS[i].icon == I_COMBO)) {
        char label[TOUCH_COMBO_NAME_MAX];
        if (is_combo(i)) combo_label(i, control_profile(s), label, sizeof label);
        else snprintf(label, sizeof label, "%s", DEFS[i].letter);
        float r = mask ? g.r * .95f : g.r, fs = r * (i >= C_ML ? .9f : 1.05f);
        disc(dl, g.c, r, mask != 0, a);
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);
        if (ts.x > r * 1.55f) fs *= r * 1.55f / ts.x, ts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);  // (inside the disc)
        dl->AddText(font, fs, ImVec2(g.c.x - ts.x * .5f + fs * .04f, g.c.y - ts.y * .5f + fs * .05f), fade(IM_COL32(0, 0, 0, 255), a * .7f), label);
        dl->AddText(font, fs, ImVec2(g.c.x - ts.x * .5f, g.c.y - ts.y * .52f), fade(mask ? GLOW : INK, a), label);
        return;
    }
    float r = mask ? g.r * .95f : g.r;
    disc(dl, g.c, r, mask != 0, a);
    if (i == C_RUN && s.run) dl->AddCircle(g.c, g.r * 1.16f, fade(GLOW, a * (.6f + .3f * sinf(SDL_GetTicksNS() / 1e9f * 4))), 40, g.r * .09f);
    if (i == C_L && s.lock) dl->AddCircle(g.c, g.r * 1.16f, fade(GLOW, a * (.6f + .3f * sinf(SDL_GetTicksNS() / 1e9f * 4))), 40, g.r * .09f);
    Icon ic = scope_r ? I_SCOPE : DEFS[i].icon;
    char letter[8];
    snprintf(letter, sizeof letter, "%s", DEFS[i].letter);
    if (is_ranged(i)) ranged_face(i, ranged_layout_profile(control_profile(s)), s.edit ? 1 : s.drawn, &ic, letter, sizeof letter);
    if (i == C_LOCK && ic == I_LOCK) padlock(dl, g.c, r * .62f, s.lock, fade(mask ? GLOW : INK, a), fade(DEEP, a));
    else icon(dl, ic, g.c, i == C_RFIRE ? r * .94f : r, fade(mask ? GLOW : scope_r ? GOLD : INK, a), fade(DEEP, a));
    float br = std::max(r * (i == C_RFIRE ? .22f : .3f), .021f * h);  // (the large one's as large as the others')
    badge(dl, font, ImVec2(g.c.x + r * .7f, g.c.y + r * .7f), br, letter, a);
}

// a plate in the game's window style: wine-dark, a black edge, red and green rules top and bottom
void plate(ImDrawList *dl, Rect r, float line, float a, bool lit) {
    dl->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), fade(lit ? IM_COL32(96, 52, 30, 255) : WINE, a * .94f));
    dl->AddRect(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), fade(IM_COL32(0, 0, 0, 255), a), 0, 0, line);
    dl->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y0 + line), fade(RED, a));
    dl->AddRectFilled(ImVec2(r.x0, r.y0 + line), ImVec2(r.x1, r.y0 + line * 1.7f), fade(MOSS, a));
    dl->AddRectFilled(ImVec2(r.x0, r.y1 - line * 1.7f), ImVec2(r.x1, r.y1 - line), fade(MOSS, a));
    dl->AddRectFilled(ImVec2(r.x0, r.y1 - line), ImVec2(r.x1, r.y1), fade(RED, a));
}

void text_center(ImDrawList *dl, ImFont *font, float size, ImVec2 c, ImU32 col, const char *t, float w = 0) {
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, t);
    if (w > 0) {
        float lo = ts.x * .5f + size * .3f, hi = w - ts.x * .5f - size * .3f;
        c.x = hi < lo ? w * .5f : std::clamp(c.x, lo, hi);  // (inside the screen; a long hint may be wider)
    }
    dl->AddText(font, size, ImVec2(c.x - ts.x * .5f + size * .05f, c.y - ts.y * .5f + size * .06f), IM_COL32(0, 0, 0, 200), t);
    dl->AddText(font, size, ImVec2(c.x - ts.x * .5f, c.y - ts.y * .5f), col, t);
}

void draw_mix_pause(ImDrawList *dl, ImFont *font, const MenuGeom &g, float w, float h) {
    const Rect r = mix_pause_rect(g, w, h);
    if (!r.ok) return;
    plate(dl, r, (r.y1 - r.y0) * .055f, 1, false);
    const char *label = settings_text(config_language(), "Pause combining");
    float fs = (r.y1 - r.y0) * .5f, room = (r.x1 - r.x0) * .9f;
    const float wide = font->CalcTextSizeA(fs, FLT_MAX, 0, label).x;
    if (wide > room) fs *= room / wide;
    text_center(dl, font, fs, ImVec2((r.x0 + r.x1) * .5f, (r.y0 + r.y1) * .5f), INK, label);
}

void dashed_rect(ImDrawList *dl, Rect r, ImU32 col, float t) {
    float seg = t * 5;
    for (float x = r.x0; x < r.x1; x += seg * 2) {
        dl->AddLine(ImVec2(x, r.y0), ImVec2(std::min(x + seg, r.x1), r.y0), col, t);
        dl->AddLine(ImVec2(x, r.y1), ImVec2(std::min(x + seg, r.x1), r.y1), col, t);
    }
    for (float y = r.y0; y < r.y1; y += seg * 2) {
        dl->AddLine(ImVec2(r.x0, y), ImVec2(r.x0, std::min(y + seg, r.y1)), col, t);
        dl->AddLine(ImVec2(r.x1, y), ImVec2(r.x1, std::min(y + seg, r.y1)), col, t);
    }
}

int g_language;  // the settings menu's (touch_draw, each frame): the editor's texts in it
const char *T(const char *english) { return settings_text(g_language, english); }

void draw_editor(ImDrawList *dl, ImFont *font, const State &s, float w, float h) {
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), IM_COL32(0, 0, 0, 96));
    static const char *const ZONE_HINT[TZ_COUNT] = {"Items: tap to use, swipe to change - drag to move",
                                                   "Hunter Arts - drag to move", "Lock-on - drag to move",
                                                   "Map - drag to move"};
    for (int k = 0; k < TZ_COUNT; k++) {
        if (control_profile(s) < 0) break;
        Rect r = editor_zone_rect(s.layout, k, w, h, s.in_quest);
        if (!r.ok) continue;
        bool sel = s.sel == ZONE_SEL + k;
        dashed_rect(dl, r, sel ? GLOW : IM_COL32(222, 186, 96, 200), (sel ? .006f : .004f) * h);
        text_center(dl, font, .026f * h, ImVec2((r.x0 + r.x1) * .5f, k == TZ_ITEM ? r.y0 - .022f * h : r.y1 + .022f * h),
                    INK, T(ZONE_HINT[k]), w);
    }
    if (perfstats_visible()) {  // the frame rate plate, moved like the HUD's parts
        float x0, y0, x1, y1;
        if (perfstats_panel_rect(&x0, &y0, &x1, &y1)) {
            Rect r = {x0, y0, x1, y1, true};
            bool sel = s.sel == STATS_SEL;
            dashed_rect(dl, r, sel ? GLOW : IM_COL32(222, 186, 96, 200), (sel ? .006f : .004f) * h);
            text_center(dl, font, .026f * h, ImVec2((r.x0 + r.x1) * .5f, r.y1 + .022f * h), INK,
                        T("Frame rate panel - drag to move"), w);
        }
    }
    for (int i = 0; i < C_LAID; i++) {
        if (!in_editor(i, s.in_quest, control_profile(s))) continue;  // (the controls no longer there stay in the file's order only)
        control(dl, font, s.layout, i, w, h, s, 1.0f);
        Geo g = place(s.layout, i, w, h);
        float rr = i == C_ATTACK ? g.r * PILL_HALF * .75f + g.r : g.r;
        if (i == s.sel) {
            float t = SDL_GetTicksNS() / 1e9f, pulse_a = .65f + .35f * sinf(t * 6);
            if (i == C_ATTACK) {
                capsule_path(dl, g.c, g.r * PILL_HALF, g.r * 1.22f);
                dl->PathStroke(fade(GLOW, pulse_a), ImDrawFlags_Closed, .006f * h);
            } else if (i == C_CORNER) {
                band_path(dl, g, 0, g.r * BAND_LEN, g.r * BAND_T * 1.2f, true, true);
                dl->PathStroke(fade(GLOW, pulse_a), ImDrawFlags_Closed, .006f * h);
            } else {
                dl->AddCircle(g.c, g.r * 1.25f, fade(GLOW, pulse_a), 48, .006f * h);
            }
        }
        if (i == C_CORNER) {  // (its name above its upright part, its size beside it)
            ImVec2 top = band_point(g, g.r * BAND_LEN, 0);
            float ny = top.y - g.r * BAND_T - .03f * h;
            text_center(dl, font, .024f * h, ImVec2(top.x - g.r * .22f, ny), i == s.sel ? GLOW : INK, T(DEFS[i].name), w);
            if (i == s.sel) {
                char pct[16];
                snprintf(pct, sizeof pct, "%d%%", (int)lroundf(s.layout.scale[i] * 100));
                text_center(dl, font, .03f * h, ImVec2(top.x - g.r * .22f, ny - .035f * h), GLOW, pct, w);
            }
            continue;
        }
        // its name below it, or above it near the bottom edge, or beside it in a column at an edge (the control below
        // would be under it); the selected one's size on the other side
        char own[TOUCH_COMBO_NAME_MAX];
        if (is_combo(i)) combo_label(i, control_profile(s), own, sizeof own);
        const char *t = is_combo(i) ? own : s.layout.style == STYLE_CLASSIC && DEFS[i].buttons ? DEFS[i].letter : T(DEFS[i].name);
        float fs = .024f * h;
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, t);
        float side = from_right(s.layout, i) ? -1.0f : 1.0f, tx = g.c.x + side * (g.r * 1.3f + ts.x * .5f);
        bool beside = s.layout.x[i] < .12f && i != C_ATTACK && i != C_STICK && i != C_RSTICK;
        for (int j = 0; j < C_LAID && beside; j++) {  // (not over another control: then below or above it)
            if (j == i || !in_editor(j, s.in_quest, control_profile(s))) continue;
            Geo o = place(s.layout, j, w, h);
            if (j == C_CORNER) continue;
            if (j == C_ATTACK) {  // (a thin tilted capsule: the label's corners, edges and middle against its axis)
                for (int k = 0; k < 9; k++)
                    if (pill_distance(o, tx + (k % 3 - 1) * ts.x * .5f, g.c.y + (k / 3 - 1) * fs * .6f) < o.r) beside = false;
                continue;
            }
            if (fabsf(o.c.x - tx) < ts.x * .5f + o.r && fabsf(o.c.y - g.c.y) < fs * .6f + o.r) beside = false;
        }
        if (beside) {
            text_center(dl, font, fs, ImVec2(tx, g.c.y), i == s.sel ? GLOW : INK, t, w);
            if (i == s.sel) {
                char pct[16];
                snprintf(pct, sizeof pct, "%d%%", (int)lroundf(s.layout.scale[i] * 100));
                text_center(dl, font, .03f * h, ImVec2(tx, g.c.y + .035f * h), GLOW, pct, w);
            }
            continue;
        }
        bool above = g.c.y + rr + .05f * h > h;
        float ny = above ? g.c.y - rr - .03f * h : g.c.y + rr + .03f * h, py = above ? g.c.y + rr + .035f * h : g.c.y - rr - .035f * h;
        if (py > h - .02f * h || py < .02f * h) py = g.c.y;
        text_center(dl, font, .024f * h, ImVec2(g.c.x, ny), i == s.sel ? GLOW : INK, t, w);
        if (i == s.sel) {
            char pct[16];
            snprintf(pct, sizeof pct, "%d%%", (int)lroundf(s.layout.scale[i] * 100));
            text_center(dl, font, .03f * h, ImVec2(g.c.x, py), GLOW, pct, w);
        }
    }
    Rect panel, btn[E_COUNT];
    editor_panel(s.layout, w, h, &panel, btn);
    float line = .004f * h;
    plate(dl, panel, line, 1.0f, false);
    const char *title = T(s.save_failed ? "Could not save layout; please try again." : "Drag toolbar to move");
    float header = std::max(.06f * h, 28.0f), title_size = std::max(.028f * h, 16.0f);
    float title_width = font->CalcTextSizeA(title_size, FLT_MAX, 0, title).x, title_room = (panel.x1 - panel.x0) * .82f;
    if (title_width > title_room) title_size *= title_room / title_width;
    text_center(dl, font, title_size, ImVec2((panel.x0 + panel.x1) * .5f, panel.y0 + header * .5f), GLOW, title);
    for (int i = -1; i <= 1; ++i) {
        float y = panel.y0 + header * (.5f + i * .15f);
        dl->AddLine(ImVec2(panel.x0 + .015f * h, y), ImVec2(panel.x0 + .045f * h, y), INK, line);
    }
    const char *const LABEL[E_COUNT] = {"-", "+", "Defaults", "Cancel", "Save"};
    for (int i = 0; i < E_COUNT; i++) {
        bool off = (i == E_SMALLER || i == E_BIGGER) && (s.sel < 0 || s.sel >= C_COUNT);
        bool lit = false;
        for (const Finger &f : s.f)
            if (f.kind == F_MENU && btn[i].in(f.x, f.y)) lit = true;
        plate(dl, btn[i], line * .8f, off ? .45f : 1.0f, lit);
        float fs = std::max((i < 2 ? .05f : .033f) * h, i < 2 ? 24.0f : 16.0f);
        float room = (btn[i].x1 - btn[i].x0) * .92f, wide = font->CalcTextSizeA(fs, FLT_MAX, 0, T(LABEL[i])).x;
        if (wide > room) fs *= room / wide;  // (a narrow screen, a long word: on one line, smaller)
        text_center(dl, font, fs, ImVec2((btn[i].x0 + btn[i].x1) * .5f, (btn[i].y0 + btn[i].y1) * .5f),
                    fade(i == E_SAVE ? GLOW : INK, off ? .45f : 1.0f), T(LABEL[i]));
    }
}

}  // namespace

extern "C" void touch_draw(float w, float h) {
    icon_textures_frame();
    if (overlay_menu_open()) return;
    MenuGeom pause;
    bool pausing = menuptr_mix_pause_region(&pause);
    if (!g_visible && !g_gear_only && !pausing) return;
    State s;
    {
        std::lock_guard<std::mutex> l(g_lock);
        s = g_s;
    }
    if (!s.loaded) return;
    if (s.typing || s.edit) pausing = false;
    if (s.w > 0 && (s.w != w || s.h != h)) {  // (the fingers' pixels are the window's; the picture's may differ)
        float kx = w / s.w, ky = h / s.h;
        s.bx *= kx, s.kx *= kx, s.by *= ky, s.ky *= ky;
        for (Finger &f : s.f) f.x *= kx, f.y *= ky;
    }
    ImFont *font = ImGui::GetFont();
    if (s.edit) {
        g_language = config_editable().language;
        draw_editor(ImGui::GetForegroundDrawList(), font, s, w, h);
        return;
    }
    uint64_t now = SDL_GetTicksNS();
    float idle = s.last_ns ? (now - s.last_ns) / 1e9f : 99.0f;
    float a = config_live_touch_opacity() * (idle > 5.0f ? .65f : 1.0f);  // (dimmer after a while untouched)
    ImDrawList *dl = ImGui::GetBackgroundDrawList();  // (under the port's menus and notices)
    if (!g_visible) {  // (hidden: the settings button alone, a little fainter)
        if (g_gear_only) control(dl, font, s.layout, C_SETTINGS, w, h, s, a * .75f);
        if (pausing) draw_mix_pause(dl, font, pause, w, h);
        return;
    }
    int ranged = ranged_layout_profile(control_profile(s));
    if (s.menu && in_mode(C_DPAD, s.menu, s.in_quest, ranged)) control(dl, font, s.layout, C_DPAD, w, h, s, a);
    for (int i = 0; i < C_COUNT; i++)
        if (i != C_DPAD && !is_ammo(i) && in_mode(i, s.menu, s.in_quest, ranged)) control(dl, font, s.layout, i, w, h, s, a);
    for (int i : {C_AMMO_UP, C_AMMO_DOWN})
        if (in_mode(i, s.menu, s.in_quest, ranged)) control(dl, font, s.layout, i, w, h, s, a);
    // the HUD parts that answer a finger: the item bar's turn, the art performed, the lock-on
    Zones z = zones();
    Rect item = zone_rect(z, TZ_ITEM, w, h),
         target = zone_rect(z, TZ_TARGET, w, h), arts = zone_rect(z, TZ_ARTS, w, h);
    if (item.ok && !s.menu && config_live_touch_show(TB_ITEM_ARROWS)) {
        for (int d = -1; d <= 1; d += 2) {
            bool lit = now < s.item_flash && s.item_dir == d;
            Geo g = item_arrow(item, d, h);
            disc(dl, g.c, g.r, lit, a);
            float ch = g.r * .42f;
            dl->AddTriangleFilled(ImVec2(g.c.x + d * ch, g.c.y), ImVec2(g.c.x - d * ch * .6f, g.c.y - ch), ImVec2(g.c.x - d * ch * .6f, g.c.y + ch),
                                  fade(lit ? GLOW : INK, a));
        }
    }
    if (arts.ok && now < s.art_flash) {
        float rows[3][2];
        int nr = arts_rows(z, w, h, rows);
        if (s.art_row >= 0 && s.art_row < nr)
            dl->AddRect(ImVec2(arts.x0, rows[s.art_row][0]), ImVec2(arts.x1, rows[s.art_row][1]), fade(GLOW, a), .01f * h, 0, .005f * h);
    }
    if (target.ok && config_live_lock_on()) {  // the lock-on: a padlock by the target camera's icon, lit (and its ring) while on
        ImVec2 c((target.x0 + target.x1) * .5f, (target.y0 + target.y1) * .5f);
        float rr = std::max(target.x1 - target.x0, target.y1 - target.y0) * .52f;
        if (s.lock) dl->AddCircle(c, rr, fade(GLOW, a * (.6f + .3f * sinf(now / 1e9f * 4))), 40, .005f * h);
        ImVec2 pc(target.x0 - .02f * h, target.y1 - .02f * h);
        dl->AddCircleFilled(pc, .022f * h, fade(DEEP, a * .85f), 20);
        dl->AddCircle(pc, .022f * h, fade(GOLD, a), 20, .003f * h);
        padlock(dl, pc, .026f * h, s.lock, fade(s.lock ? GLOW : INK, a), fade(DEEP, a));
    }
    if (pausing) draw_mix_pause(dl, font, pause, w, h);
}
