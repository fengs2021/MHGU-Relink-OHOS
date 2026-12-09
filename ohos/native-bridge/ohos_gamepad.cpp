// Game Controller Kit (API 21+) -> the runtime's virtual Xbox gamepad.
// HarmonyOS reports gamepad input through per-button / per-axis callbacks;
// we forward each to core_gamepad() which drives an SDL virtual Xbox One pad.
#include <GameControllerKit/game_pad.h>
#include <GameControllerKit/game_pad_event.h>
#include <GameControllerKit/game_device.h>
#include <GameControllerKit/game_device_event.h>
#include <stdio.h>

extern "C" int core_gamepad(int action, int idx, int val);

// SDL_GamepadButton indices (SDL_gamepad.h):
// A0 B1 X2 Y3 BACK4 GUIDE5 START6 LSTICK7 RSTICK8 LB9 RB10
// DP_UP11 DP_DOWN12 DP_LEFT13 DP_RIGHT14
// SDL_GamepadAxis: LEFTX0 LEFTY1 RIGHTX2 RIGHTY3 LT4 RT5
static void logc(const char *what, GameController_ErrorCode e) {
    if (e != GAME_CONTROLLER_SUCCESS)
        fprintf(stderr, "[gamepad] %s failed: %d\n", what, (int)e);
}

// ---- generic button callback: map to an SDL gamepad button index ----
static void on_button(const struct GamePad_ButtonEvent *ev, int sdl_btn) {
    core_gamepad(0, 0, 0);  // lazy: attach the virtual pad on first input
    GamePad_Button_ActionType act = UP;
    if (OH_GamePad_ButtonEvent_GetButtonAction(ev, &act) != GAME_CONTROLLER_SUCCESS) return;
    if (act == DOWN) fprintf(stderr, "[gamepad] button %d down\n", sdl_btn);  // (proof the Kit delivers)
    core_gamepad(1, sdl_btn, act == DOWN ? 1 : 0);
}
#define BTN_CB(name, sdlidx) \
static void cb_##name(const struct GamePad_ButtonEvent *ev) { on_button(ev, sdlidx); }
BTN_CB(ButtonA, 0)
BTN_CB(ButtonB, 1)
BTN_CB(ButtonX, 2)
BTN_CB(ButtonY, 3)
BTN_CB(ButtonMenu, 6)   // Menu -> START
BTN_CB(ButtonHome, 5)   // Home -> GUIDE
BTN_CB(LeftShoulder, 9)
BTN_CB(RightShoulder, 10)
/* ZL/ZR: the runtime reads them from the TRIGGER AXES (SDL_GAMEPAD_AXIS_LEFT_TRIGGER/RIGHT_TRIGGER
   > 8000), NOT from buttons. Mapping them to SDL buttons 4/6 made them arrive as BACK(menu)/START(home). */
static void cb_LeftTriggerBtn(const struct GamePad_ButtonEvent *ev) {
    core_gamepad(0, 0, 0);  // lazy attach
    GamePad_Button_ActionType act = UP;
    if (OH_GamePad_ButtonEvent_GetButtonAction(ev, &act) != GAME_CONTROLLER_SUCCESS) return;
    core_gamepad(2, 4, act == DOWN ? 32767 : 0);  // SDL axis LEFT_TRIGGER
}
static void cb_RightTriggerBtn(const struct GamePad_ButtonEvent *ev) {
    core_gamepad(0, 0, 0);  // lazy attach
    GamePad_Button_ActionType act = UP;
    if (OH_GamePad_ButtonEvent_GetButtonAction(ev, &act) != GAME_CONTROLLER_SUCCESS) return;
    core_gamepad(2, 5, act == DOWN ? 32767 : 0);  // SDL axis RIGHT_TRIGGER
}
BTN_CB(DpadLeft, 13)
BTN_CB(DpadRight, 14)
BTN_CB(DpadUp, 11)
BTN_CB(DpadDown, 12)
BTN_CB(LeftThumbBtn, 7)
BTN_CB(RightThumbBtn, 8)

// ---- generic axis callback: map to an SDL gamepad axis ----
static inline double axabs(double v) { return v < 0 ? -v : v; }
static void on_axis(const struct GamePad_AxisEvent *ev, int axis_x, int axis_y) {
    core_gamepad(0, 0, 0);  // lazy attach
    double x = 0, y = 0, z = 0, rz = 0;
    OH_GamePad_AxisEvent_GetXAxisValue(ev, &x);
    OH_GamePad_AxisEvent_GetYAxisValue(ev, &y);
    OH_GamePad_AxisEvent_GetZAxisValue(ev, &z);
    OH_GamePad_AxisEvent_GetRZAxisValue(ev, &rz);
    // [-1.0, 1.0] -> [-32768, 32767], with a small deadzone
    auto conv = [](double v) -> int {
        if (v > -0.08 && v < 0.08) return 0;
        int r = (int)(v * 32767.0);
        return r < -32768 ? -32768 : r > 32767 ? 32767 : r;
    };
    // Some controllers report the right stick on Z/RZ instead of X/Y (and HarmonyOS's RightThumbstick
    // monitor may hand back the same X/Y pair the left monitor uses). Use X/Y when they carry the
    // movement, otherwise fall back to Z/RZ — the diagnostic above shows which pair is live.
    double sx = x, sy = y;
    if (axabs(sx) < 0.02 && axabs(sy) < 0.02 && (axabs(z) > 0.02 || axabs(rz) > 0.02)) { sx = z; sy = rz; }
    if (axis_x >= 0) core_gamepad(2, axis_x, conv(sx));
    if (axis_y >= 0) core_gamepad(2, axis_y, conv(sy));
}
static void cb_axis_left(const struct GamePad_AxisEvent *ev)  { on_axis(ev, 0, 1); }
static void cb_axis_right(const struct GamePad_AxisEvent *ev) { on_axis(ev, 2, 3); }
static void cb_axis_lt(const struct GamePad_AxisEvent *ev)    {
    double z = 0; OH_GamePad_AxisEvent_GetZAxisValue(ev, &z);
    core_gamepad(2, 4, (int)(z * 32767.0));
}
static void cb_axis_rt(const struct GamePad_AxisEvent *ev)    {
    double rz = 0; OH_GamePad_AxisEvent_GetRZAxisValue(ev, &rz);
    core_gamepad(2, 5, (int)(rz * 32767.0));
}
static void cb_axis_dpad(const struct GamePad_AxisEvent *ev) {
    double hx = 0, hy = 0;
    OH_GamePad_AxisEvent_GetHatXAxisValue(ev, &hx);
    OH_GamePad_AxisEvent_GetHatYAxisValue(ev, &hy);
    /* Hat axes are -1/0/1. The Kit reports Y as "up is negative" (screen convention), while
       SDL_GAMEPAD_BUTTON_DPAD_UP is what a positive-up reading maps to: without the swap the
       d-pad's up and down came out mirrored on the phone. */
    core_gamepad(1, 13, hx < -0.5 ? 1 : 0);   // DPAD_LEFT
    core_gamepad(1, 14, hx >  0.5 ? 1 : 0);   // DPAD_RIGHT
    core_gamepad(1, 11, hy < -0.5 ? 1 : 0);   // DPAD_UP
    core_gamepad(1, 12, hy >  0.5 ? 1 : 0);   // DPAD_DOWN
}

static void ensure_monitors(void);
extern "C" void core_gamepad_init(void) { ensure_monitors(); }

static void cb_device(const struct GameDevice_DeviceEvent *ev) {
    GameDevice_StatusChangedType t = OFFLINE;
    if (OH_GameDevice_DeviceEvent_GetChangedType(ev, &t) != GAME_CONTROLLER_SUCCESS) return;
    if (t == ONLINE) {
        fprintf(stderr, "[gamepad] controller online\n");
        // Virtual pad is attached lazily on the first button/axis event,
        // by then SDL is initialized.
    }
}

static bool g_monitors_registered = false;

static void ensure_monitors(void) {
    if (g_monitors_registered) return;
    g_monitors_registered = true;
    // Device monitor first (per the Kit docs: required before button/axis monitors).
    logc("RegisterDeviceMonitor", OH_GameDevice_RegisterDeviceMonitor(cb_device));
    // If a pad is already connected, attach now too.
    GameDevice_AllDeviceInfos *all = NULL;
    if (OH_GameDevice_GetAllDeviceInfos(&all) == GAME_CONTROLLER_SUCCESS && all) {
        OH_GameDevice_DestroyAllDeviceInfos(&all);
    }
    logc("ButtonA", OH_GamePad_ButtonA_RegisterButtonInputMonitor(cb_ButtonA));
    logc("ButtonB", OH_GamePad_ButtonB_RegisterButtonInputMonitor(cb_ButtonB));
    logc("ButtonX", OH_GamePad_ButtonX_RegisterButtonInputMonitor(cb_ButtonX));
    logc("ButtonY", OH_GamePad_ButtonY_RegisterButtonInputMonitor(cb_ButtonY));
    logc("Menu", OH_GamePad_ButtonMenu_RegisterButtonInputMonitor(cb_ButtonMenu));
    logc("Home", OH_GamePad_ButtonHome_RegisterButtonInputMonitor(cb_ButtonHome));
    logc("LShoulder", OH_GamePad_LeftShoulder_RegisterButtonInputMonitor(cb_LeftShoulder));
    logc("RShoulder", OH_GamePad_RightShoulder_RegisterButtonInputMonitor(cb_RightShoulder));
    logc("LTriggerBtn", OH_GamePad_LeftTrigger_RegisterButtonInputMonitor(cb_LeftTriggerBtn));
    logc("RTriggerBtn", OH_GamePad_RightTrigger_RegisterButtonInputMonitor(cb_RightTriggerBtn));
    logc("DpadLeft", OH_GamePad_Dpad_LeftButton_RegisterButtonInputMonitor(cb_DpadLeft));
    logc("DpadRight", OH_GamePad_Dpad_RightButton_RegisterButtonInputMonitor(cb_DpadRight));
    logc("DpadUp", OH_GamePad_Dpad_UpButton_RegisterButtonInputMonitor(cb_DpadUp));
    logc("DpadDown", OH_GamePad_Dpad_DownButton_RegisterButtonInputMonitor(cb_DpadDown));
    logc("LThumbBtn", OH_GamePad_LeftThumbstick_RegisterButtonInputMonitor(cb_LeftThumbBtn));
    logc("RThumbBtn", OH_GamePad_RightThumbstick_RegisterButtonInputMonitor(cb_RightThumbBtn));
    logc("LThumbAxis", OH_GamePad_LeftThumbstick_RegisterAxisInputMonitor(cb_axis_left));
    logc("RThumbAxis", OH_GamePad_RightThumbstick_RegisterAxisInputMonitor(cb_axis_right));
    logc("LTriggerAxis", OH_GamePad_LeftTrigger_RegisterAxisInputMonitor(cb_axis_lt));
    logc("RTriggerAxis", OH_GamePad_RightTrigger_RegisterAxisInputMonitor(cb_axis_rt));
    logc("DpadAxis", OH_GamePad_Dpad_RegisterAxisInputMonitor(cb_axis_dpad));
    fprintf(stderr, "[gamepad] GameControllerKit monitors registered (lazy)\n");
}

extern "C" void core_gamepad_register_monitors(void) { ensure_monitors(); }
