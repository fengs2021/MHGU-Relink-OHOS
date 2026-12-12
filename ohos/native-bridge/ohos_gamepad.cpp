// Game Controller Kit (API 21+) -> the runtime's virtual Xbox gamepad.
// Device detection, button mapping and axis decoding follow NX2Harmony's proven OHOS backend
// (backends/KSA/native-harmonyos/ohos/frontend_gamepad_ohos.c): the Kit is loaded with dlopen, every
// accessor is resolved with dlsym, axes are decoded by GetAxisSourceType (not by which monitor fired),
// and a trigger's value is taken as the largest of all trigger-like axes. The decoded state is forwarded
// to core_gamepad(), which drives the SDL virtual pad this runtime reads.
#include <GameControllerKit/game_device.h>
#include <GameControllerKit/game_pad.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

extern "C" int core_gamepad(int action, int idx, int val);
extern "C" void core_gamepad_zlzr(int zl, int zr);
extern "C" void core_gamepad_zlzr_readback(void);

// SDL_GamepadButton: A0 B1 X2 Y3 BACK4 GUIDE5 START6 LSTICK7 RSTICK8 LB9 RB10
//                   DUP11 DDOWN12 DLEFT13 DRIGHT14
// SDL_GamepadAxis:  LEFTX0 LEFTY1 RIGHTX2 RIGHTY3 LT4 RT5
// This runtime reads L/R from LB/RB, ZL/ZR from the TRIGGER AXES, Plus/Minus from START/BACK.

typedef GameController_ErrorCode (*button_reg_fn)(GamePad_ButtonInputMonitorCallback);
typedef GameController_ErrorCode (*axis_reg_fn)(GamePad_AxisInputMonitorCallback);
typedef GameController_ErrorCode (*axis_get_fn)(const struct GamePad_AxisEvent *, double *);
typedef GameController_ErrorCode (*action_get_fn)(const struct GamePad_ButtonEvent *, GamePad_Button_ActionType *);
typedef GameController_ErrorCode (*source_get_fn)(const struct GamePad_AxisEvent *, GamePad_AxisSourceType *);
typedef GameController_ErrorCode (*device_reg_fn)(GameDevice_DeviceMonitorCallback);

static action_get_fn p_action;
static source_get_fn p_source;
static axis_get_fn p_x, p_y, p_z, p_rz, p_hat_x, p_hat_y, p_brake, p_gas;

static double get(axis_get_fn f, const struct GamePad_AxisEvent *e) {
    double v = 0;
    if (!f || f(e, &v) != GAME_CONTROLLER_SUCCESS || !isfinite(v)) return 0;
    return v;
}


static double axabs(double v) { return v < 0 ? -v : v; }
static double axis_unit(double v) {           // -1..1, or raw 8/16-bit scaled down (NX2Harmony)
    if (axabs(v) > 1.0001) v /= (axabs(v) <= 255.5 ? 255.0 : 32767.0);
    return v > 1 ? 1 : v < -1 ? -1 : v;
}

// ---- buttons: one callback, the Kit's action decides press/release -------------------------------
// trigger_axis >= 0 means this button feeds an SDL trigger axis (ZL/ZR as this runtime reads them).
static void on_button(const struct GamePad_ButtonEvent *e, int sdl_btn, int trigger_axis) {
    core_gamepad(0, 0, 0);  // lazy attach (SDL is ready by the time input arrives)
    GamePad_Button_ActionType act = UP;
    if (!e || !p_action || p_action(e, &act) != GAME_CONTROLLER_SUCCESS) return;
    int down = (act == DOWN);
    // [PAD-DIAG] every button event the Kit delivers (which one, down/up)
    static int prev_state[64];
    int key = trigger_axis >= 0 ? 64 + trigger_axis : sdl_btn;
    if (key >= 0 && key < 128) {
        int st = down ? 1 : 0;
        if (prev_state[key] != st) {
            prev_state[key] = st;
            fprintf(stderr, "[PAD-DIAG] kit button %d %s (sdl %d trig_axis %d)\n", key, down ? "down" : "up", sdl_btn, trigger_axis);
        }
    }
    // Direct channel: write the game's ZL/ZR pad bits (the SDL virtual axis loses the release edge on this device).
    // trigger_axis 4 = LT/ZL, 5 = RT/ZR; sdl_btn -1 means a trigger.
    if (trigger_axis == 4) core_gamepad_zlzr(down, -1);
    else if (trigger_axis == 5) core_gamepad_zlzr(-1, down);
    if (trigger_axis >= 0) core_gamepad(2, trigger_axis, down ? 32767 : 0);
    else                   core_gamepad(1, sdl_btn, down ? 1 : 0);
}
#define BTN(name, sdl, trig) \
static void cb_##name(const struct GamePad_ButtonEvent *e) { on_button(e, sdl, trig); }
BTN(a, 0, -1) BTN(b, 1, -1) BTN(x, 2, -1) BTN(y, 3, -1)
BTN(l, 9, -1) BTN(r, 10, -1)
BTN(zl, -1, 4) BTN(zr, -1, 5)          // ZL/ZR -> SDL trigger axes 4/5 (this runtime reads BTN_ZL/ZR there)
BTN(plus, 6, -1)                        // Menu -> START -> BTN_PLUS
BTN(left, 13, -1) BTN(up, 11, -1) BTN(right, 14, -1) BTN(down, 12, -1)
BTN(ls, 7, -1) BTN(rs, 8, -1)

// ---- axis: decode by SOURCE, not by which monitor fired -----------------------------------------
// A physical control's value can appear on X/Y/Z/RZ/brake/gas depending on the pad; only the event's
// source type tells us what it is. This is the key fix over the old "callback name == axis" approach.
static void on_axis(const struct GamePad_AxisEvent *e) {
    core_gamepad(0, 0, 0);  // lazy attach
    GamePad_AxisSourceType src;
    if (!e || !p_source || p_source(e, &src) != GAME_CONTROLLER_SUCCESS) return;
    double x = get(p_x, e), y = get(p_y, e), z = get(p_z, e), rz = get(p_rz, e);
    double brake = get(p_brake, e), gas = get(p_gas, e), hx = get(p_hat_x, e), hy = get(p_hat_y, e);
    switch (src) {
        case LEFT_THUMBSTICK:
            core_gamepad(2, 0, (int)(axis_unit(x) * 32767));
            core_gamepad(2, 1, (int)(axis_unit(y) * 32767));
            break;
        case RIGHT_THUMBSTICK: {
            double sx = x, sy = y;
            if (z || rz) { sx = z; sy = rz; }
            core_gamepad(2, 2, (int)(axis_unit(sx) * 32767));
            core_gamepad(2, 3, (int)(axis_unit(sy) * 32767));
            break;
        }
        // ZL/ZR and the d-pad are handled by their ButtonInputMonitors above (one DOWN/UP event each, exactly once).
        // Their AxisInputMonitors are deliberately not written here: on pads whose trigger axis sticks after release,
        // an axis write would undo the digital UP and latch the button; and a d-pad axis event would fight the
        // button's own down/up. Nothing is lost: every trigger and d-pad direction has its own button monitor.
        default: break;
    }
}

// ---- devices: only real gamepads matter (a watch is reported by the Kit as unknown) --------------
static void on_device(const struct GameDevice_DeviceEvent *e) { (void)e; }

// ---- register everything once, resolved at run time (NX2Harmony style) --------------------------
static bool g_monitors_registered = false;
static void ensure_monitors(void) {
    if (g_monitors_registered) return;
    g_monitors_registered = true;
    void *lib = dlopen("libohgame_controller.z.so", RTLD_NOW);
    if (!lib) {
        fprintf(stderr, "[gamepad] GameControllerKit not available (%s); on-screen controls only\n", dlerror());
        return;
    }
#define SYM(var, name) (*(void **)&var = dlsym(lib, name))
    SYM(p_action, "OH_GamePad_ButtonEvent_GetButtonAction");
    SYM(p_source, "OH_GamePad_AxisEvent_GetAxisSourceType");
    SYM(p_x,      "OH_GamePad_AxisEvent_GetXAxisValue");
    SYM(p_y,      "OH_GamePad_AxisEvent_GetYAxisValue");
    SYM(p_z,      "OH_GamePad_AxisEvent_GetZAxisValue");
    SYM(p_rz,     "OH_GamePad_AxisEvent_GetRZAxisValue");
    SYM(p_hat_x,  "OH_GamePad_AxisEvent_GetHatXAxisValue");
    SYM(p_hat_y,  "OH_GamePad_AxisEvent_GetHatYAxisValue");
    SYM(p_brake,  "OH_GamePad_AxisEvent_GetBrakeAxisValue");
    SYM(p_gas,    "OH_GamePad_AxisEvent_GetGasAxisValue");
    if (!p_action || !p_source) {
        fprintf(stderr, "[gamepad] GameControllerKit lacks its event accessors; on-screen controls only\n");
        return;
    }
    static const struct { const char *name; GamePad_ButtonInputMonitorCallback cb; } buttons[] = {
        {"OH_GamePad_ButtonA_RegisterButtonInputMonitor", cb_a},
        {"OH_GamePad_ButtonB_RegisterButtonInputMonitor", cb_b},
        {"OH_GamePad_ButtonX_RegisterButtonInputMonitor", cb_x},
        {"OH_GamePad_ButtonY_RegisterButtonInputMonitor", cb_y},
        {"OH_GamePad_LeftShoulder_RegisterButtonInputMonitor", cb_l},
        {"OH_GamePad_RightShoulder_RegisterButtonInputMonitor", cb_r},
        {"OH_GamePad_LeftTrigger_RegisterButtonInputMonitor", cb_zl},
        {"OH_GamePad_RightTrigger_RegisterButtonInputMonitor", cb_zr},
        {"OH_GamePad_ButtonMenu_RegisterButtonInputMonitor", cb_plus},
        {"OH_GamePad_Dpad_LeftButton_RegisterButtonInputMonitor", cb_left},
        {"OH_GamePad_Dpad_UpButton_RegisterButtonInputMonitor", cb_up},
        {"OH_GamePad_Dpad_RightButton_RegisterButtonInputMonitor", cb_right},
        {"OH_GamePad_Dpad_DownButton_RegisterButtonInputMonitor", cb_down},
        {"OH_GamePad_LeftThumbstick_RegisterButtonInputMonitor", cb_ls},
        {"OH_GamePad_RightThumbstick_RegisterButtonInputMonitor", cb_rs},
    };
    static const char *const axis_monitors[] = {
        "OH_GamePad_LeftThumbstick_RegisterAxisInputMonitor",
        "OH_GamePad_RightThumbstick_RegisterAxisInputMonitor",
        "OH_GamePad_LeftTrigger_RegisterAxisInputMonitor",
        "OH_GamePad_RightTrigger_RegisterAxisInputMonitor",
        "OH_GamePad_Dpad_RegisterAxisInputMonitor",
    };
    int ok = 0, total = 0;
    for (unsigned i = 0; i < sizeof buttons / sizeof *buttons; i++, total++) {
        button_reg_fn reg; SYM(reg, buttons[i].name);
        if (reg && reg(buttons[i].cb) == GAME_CONTROLLER_SUCCESS) ok++;
        else fprintf(stderr, "[gamepad] %s failed\n", buttons[i].name);
    }
    for (unsigned i = 0; i < sizeof axis_monitors / sizeof *axis_monitors; i++, total++) {
        axis_reg_fn reg; SYM(reg, axis_monitors[i]);
        if (reg && reg(on_axis) == GAME_CONTROLLER_SUCCESS) ok++;
        else fprintf(stderr, "[gamepad] %s failed\n", axis_monitors[i]);
    }
    device_reg_fn reg_device; SYM(reg_device, "OH_GameDevice_RegisterDeviceMonitor");
    if (!reg_device || reg_device(on_device) != GAME_CONTROLLER_SUCCESS)
        fprintf(stderr, "[gamepad] device monitor unavailable\n");
#undef SYM
    fprintf(stderr, "[gamepad] monitors registered: %d of %d\n", ok, total);
}

extern "C" void core_gamepad_register_monitors(void) {
    ensure_monitors();
}
extern "C" void core_gamepad_init(void) { ensure_monitors(); }

// ---- self-test (test builds only) --------------------------------------------------------
// Synthesises ZL press/release through the direct channel (core_gamepad_zlzr -> runtime pad bits)
// so the whole native -> runtime path can be checked without a physical pad. It starts when the
// library is loaded, so it works even when the game itself does not run (e.g. the folder
// authorisation is missing).
#ifdef MHGU_TEST_AUTOTEST

static void *pad_zlzr_autotest(void *arg) {
    (void)arg;
    for (int i = 0; i < 12; i++) {
        usleep(3000000);
        fprintf(stderr, "[ZLAUTO] cycle %d: ZL DOWN\n", i);
        core_gamepad_zlzr(1, -1);
        core_gamepad_zlzr_readback();
        usleep(1000000);
        fprintf(stderr, "[ZLAUTO] cycle %d: ZL UP\n", i);
        core_gamepad_zlzr(0, -1);
        core_gamepad_zlzr_readback();
    }
    return NULL;
}

__attribute__((constructor)) static void gamepad_autotest_ctor(void) {
    pthread_t th;
    int prc = pthread_create(&th, NULL, pad_zlzr_autotest, NULL);
    if (prc == 0) pthread_detach(th);
    fprintf(stderr, "[ZLAUTO-SPAWN] library-load self-test, thread rc=%d\n", prc);
}

#endif // MHGU_TEST_AUTOTEST
