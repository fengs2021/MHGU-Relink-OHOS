#include <dlfcn.h>
// libmhgucore.so 入口：同步跑 main，关键步骤用 OH_LOG 直接打印（不依赖文件）
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include "platform.h"
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <hilog/log.h>
#include <native_window/external_window.h>
#include <SDL3/SDL.h>
#define LOG(...) OH_LOG_Print(LOG_APP, LOG_INFO, 0x4D4755, "MHGU", __VA_ARGS__)

/* SDL OHOS video backend: feed it the XComponent native window. */
extern "C" void SDL_OHOS_SetWindow(void *nw, int w, int h);
static OHNativeWindow *g_nw = NULL;
static char g_files[1024] = {0}, g_game[1024] = {0};
static uint64_t g_set_sid = 0;  // surfaceId already turned into g_nw

extern "C" int core_setSurface(const char *surfaceId, int w, int h) {
    { char lp4[1200]; snprintf(lp4, sizeof(lp4), "%s/setsurface.log", g_files[0] ? g_files : ".");
      FILE *df = fopen(lp4, "a");
      if (df) { fprintf(df, "setSurface sid=%s w=%d h=%d\n", surfaceId ? surfaceId : "(null)", w, h); fclose(df); } }
    uint64_t sid = surfaceId ? strtoull(surfaceId, NULL, 10) : 0;
    if (!sid) return -1;
    /* OH_NativeWindow_CreateNativeWindowFromSurfaceId hands out a NEW wrapper pointer every
       call, even for the same surfaceId. The Vulkan surface recovery in device.c compares
       window POINTERS to detect window changes: a fresh pointer every time made it rebuild the
       whole surface+swapchain every frame (black screen / 1 FPS). Idempotent: one window per
       surfaceId; only the size is refreshed. */
    if (sid == g_set_sid && g_nw) {
        SDL_OHOS_SetWindow(g_nw, w, h);
        return 0;
    }
    if (g_nw) { OH_NativeWindow_DestroyNativeWindow(g_nw); g_nw = NULL; }
    int rc = OH_NativeWindow_CreateNativeWindowFromSurfaceId(sid, &g_nw);
    LOG("setSurface sid=%llu -> rc=%d w=%d h=%d nw=%p", (unsigned long long)sid, rc, w, h, (void*)g_nw);
    if (rc != 0 || !g_nw) return -2;
    g_set_sid = sid;
    SDL_OHOS_SetWindow(g_nw, w, h);
    return 0;
}

extern int main(int argc, char **argv);
extern int g_mhgu_reserve_failed;
extern int g_mhgu_reserve_errno;
extern void *g_mhgu_reserve_got;
extern uint64_t g_mhgu_reserve_base;
/* Diagnose which real path the picked game folder maps to from native code. */
static const char *g_cands[] = {
  "%s/exefs/main",
  "/storage/media/100/local/files/Docs/HO_DATA_EXT_MISC/MHGU/date/exefs/main",
  "/storage/media/100/local/files/Docs/HO_DATA_EXT_MISC/MHGU/date ",
  "/mnt/docs/HO_DATA_EXT_MISC/MHGU/date/exefs/main",
  "/storage/Users/currentUser/HO_DATA_EXT_MISC/MHGU/date/exefs/main",
};

static const char *g_diag_game = "";
static void diag_into(FILE *df) {
    const char *game = g_diag_game;
    if (!df) return;
    (void)game;
    for (unsigned i = 0; i < sizeof(g_cands)/sizeof(g_cands[0]); i++) {
        char p[1400];
        if (strstr(g_cands[i], "%s")) snprintf(p, sizeof(p), g_cands[i], game ? game : "");
        else snprintf(p, sizeof(p), "%s", g_cands[i]);
        FILE *f = fopen(p, "rb");
        if (f) {
            char head[5] = {0};
            size_t got = fread(head, 1, 4, f); fclose(f);
            fprintf(df, "OK   [%s] got=%zu head=%s\n", p, got, got == 4 ? head : "(short)");
        } else {
            fprintf(df, "FAIL [%s] errno=%d (%s)\n", p, errno, strerror(errno));
        }
    }
    fflush(df);
}

/* Cloud bridge: mhgu-cloud's symbols are local (--exclude-libs), so wrap them here for NAPI. */
#include "/root/build/relink/runtime/cloud.h"
extern "C" int core_cloudTest(const char *user, const char *pass) {
    char why[512] = {0};
    int rc = cloud_test(user, pass, why, sizeof(why));
    LOG("cloud_test rc=%d why=%{public}s", rc, why);
    return rc;
}
extern "C" int core_cloudUpload(const char *user, const char *pass, const char *save_path, const char *name) {
    char why[512] = {0};
    int rc = cloud_upload(user, pass, "MHGU", save_path, NULL, name, why, sizeof(why));
    LOG("cloud_upload rc=%d why=%{public}s", rc, why);
    return rc;
}
extern "C" int core_cloudDownload(const char *user, const char *pass, const char *name, const char *save_path) {
    char why[512] = {0};
    int rc = cloud_download(user, pass, "MHGU", name, save_path, NULL, why, sizeof(why));
    LOG("cloud_download rc=%d why=%{public}s", rc, why);
    return rc;
}
extern "C" int core_cloudList(const char *user, const char *pass, char *out, int out_size) {
    CloudItem items[16]; int count = 0; char why[512] = {0};
    int rc = cloud_list(user, pass, "MHGU", items, 16, &count, why, sizeof(why));
    if (rc == 0) {
        int used = 0;
        for (int i = 0; i < count && used < out_size - 1; i++) {
            int n = snprintf(out + used, (size_t)(out_size - used), "%s|%lld|%s\n", items[i].name,
                             items[i].size, items[i].modified);
            if (n < 0 || n >= out_size - used) break;
            used += n;
        }
        out[used] = 0;
    } else if (out_size > 0) out[0] = 0;
    LOG("cloud_list rc=%d count=%d why=%{public}s", rc, count, why);
    return rc == 0 ? count : rc;
}

/* Text input bridge: the game's SWKBD calls SDL_StartTextInput; our OHOS video backend has no IME,
   so ArkTS shows a native TextInput and pushes committed text back as SDL_EVENT_TEXT_INPUT. */
extern "C" bool textinput_active(void);
extern "C" int overlay_wants_text(void);  // (runtime/overlay.cpp)
extern "C" int core_isTextInput(void) {
    /* Either the game's software keyboard or one of the runtime's own ImGui fields
       (settings pages such as cloud save) is asking for text. */
    return (textinput_active() || overlay_wants_text()) ? 1 : 0;
}
/* Official system IME (replaces the ArkTS TextInput overlay). */
extern "C" int core_imeStart(void);
extern "C" int core_imeStop(void);

/* Generic env switch for ArkTS-side diagnostics (e.g. MHGU_NO_AUDIO=1). */
extern "C" int core_setEnv(const char *key, const char *value) {
    if (!key || !*key) return -1;
    setenv(key, value ? value : "", 1);
    return 0;
}

extern "C" int core_textInput(const char *text, int action) {
    SDL_Event e;
    SDL_zero(e);
    if (action == 0 && text && *text) {
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = 0;
        static char s_text_buf[512];  // SDL3's text event holds a pointer: keep it alive past SDL_PushEvent
        snprintf(s_text_buf, sizeof(s_text_buf), "%s", text);
        e.text.text = s_text_buf;
        SDL_PushEvent(&e);
    } else if (action == 1 || action == 2 || action == 3) {
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.type = SDL_EVENT_KEY_DOWN;
        e.key.repeat = false;
        e.key.scancode = action == 1 ? SDL_SCANCODE_RETURN : action == 2 ? SDL_SCANCODE_BACKSPACE : SDL_SCANCODE_ESCAPE;
        e.key.key = action == 1 ? SDLK_RETURN : action == 2 ? SDLK_BACKSPACE : SDLK_ESCAPE;
        SDL_PushEvent(&e);
        SDL_Event up = e; up.type = SDL_EVENT_KEY_UP; up.key.type = SDL_EVENT_KEY_UP;
        SDL_PushEvent(&up);
    }
    return 0;
}

/* In-game menu: the runtime's own settings panel (overlay.cpp), toggled from an ArkTS button. */
extern "C" void overlay_toggle_settings(void);
extern "C" void overlay_menu_chord(void);
extern "C" int core_toggleMenu(void) {
    overlay_toggle_settings();
    LOG("core_toggleMenu: settings toggled");
    return 0;
}

/* Touch bridge: ArkTS XComponent onTouch -> SDL finger events (runtime/touch.cpp consumes them). */
extern "C" void core_touch(int action, float nx, float ny, int id) {
    SDL_Event e;
    SDL_zero(e);
    if (action == 0) e.type = SDL_EVENT_FINGER_DOWN;
    else if (action == 2) e.type = SDL_EVENT_FINGER_UP;
    else e.type = SDL_EVENT_FINGER_MOTION;
    e.tfinger.type = (SDL_EventType)e.type;
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = (SDL_FingerID)id;
    e.tfinger.x = nx;
    e.tfinger.y = ny;
    e.tfinger.dx = 0;
    e.tfinger.dy = 0;
    e.tfinger.pressure = 1.0f;
    /* SDL's event queue is bounded and PushEvent silently drops when it is full. Losing a
       FINGER_UP leaves the on-screen button pressed for good ("the buttons stick when tapping
       fast"), so make room: motion events are the ones flooding the queue during a slide. */
    if (!SDL_PushEvent(&e)) {
        SDL_FlushEvent(SDL_EVENT_FINGER_MOTION);
        SDL_PumpEvents();
        if (!SDL_PushEvent(&e)) {
            SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);
            SDL_PumpEvents();
            if (!SDL_PushEvent(&e)) {
                static int warned = 0;
                if (!warned) { warned = 1; LOG("core_touch: event queue full, a touch event was dropped"); }
            }
        }
    }
}

/* Gamepad bridge: the ArkTS layer (@ohos.multimodalInput) forwards real controller
   events here, and we drive an SDL virtual gamepad that host_input.c reads just like
   a physical pad. action: 0=attach pad, 1=button(idx,val), 2=axis(idx,val -32768..32767). */
static SDL_Joystick *g_vpad;
extern "C" void core_gamepad_register_monitors(void);  // ohos_gamepad.cpp

// Direct ZL/ZR from the OHOS native gamepad backend: write the runtime pad bits directly
// (SDL virtual trigger axes lose the release edge on this device, so ZL/ZR got stuck).
// The runtime's direct trigger channel (runtime/hle/input.c): C functions, so declare them C-style here.
extern "C" void input_set_pad_zlzr(int zl, int zr);
extern "C" uint64_t input_pad_zlzr(void);

extern "C" void core_gamepad_zlzr(int zl, int zr) { input_set_pad_zlzr(zl != 0, zr != 0); }
#ifdef MHGU_TEST_AUTOTEST
extern "C" void core_gamepad_zlzr_readback(void) {
    uint64_t b = input_pad_zlzr();
    fprintf(stderr, "[ZLAUTO] runtime readback bits=%llx (ZL=%d ZR=%d)\n", (unsigned long long)b,
            (b & (1ull << 8)) ? 1 : 0, (b & (1ull << 9)) ? 1 : 0);
}
#endif // MHGU_TEST_AUTOTEST

extern "C" int core_gamepad(int action, int idx, int val) {
    /* action 9: register the GameControllerKit monitors only. Attaching a virtual pad
       here would tell the runtime a controller is connected, and its Auto touch-control
       setting hides the on-screen buttons (gear only). The pad is attached on the first
       real button/axis event instead. */
    if (action == 9) { core_gamepad_register_monitors(); return 0; }
    if (action == 0) {
        if (g_vpad) return 0;  // already attached
        SDL_VirtualJoystickDesc d;
        SDL_zero(d);
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        /* Real Xbox One S VID/PID: SDL's controller_type table maps 045E:02FD to
           XBOXONE, so the game shows Xbox button prompts instead of keyboard icons
           (PromptIcons=Xbox in mhgurecomp.ini). */
        d.name = "Xbox One S Controller (HarmonyOS)";
        d.vendor_id = 0x045E;
        d.product_id = 0x02FD;
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        g_vpad = id ? SDL_OpenJoystick(id) : NULL;
        LOG("core_gamepad: attach id=%u %s", (unsigned)id, g_vpad ? "ok" : SDL_GetError());
        return g_vpad ? 0 : -1;
    }
    if (action == 9) return 0;  // (register-only calls are handled by the gamepad module)
    if (!g_vpad) return -2;
    if (action == 1) {  // button
        if (idx < 0 || idx >= SDL_GAMEPAD_BUTTON_COUNT) return -3;
        SDL_SetJoystickVirtualButton(g_vpad, (SDL_GamepadButton)idx, val ? true : false);
        /* No extra SDL_PushEvent: SDL_SetJoystickVirtualButton already queues
           SDL_EVENT_GAMEPAD_BUTTON_DOWN/UP (which host_input.c uses to set g_last_dev=0 and to
           flip the controller prompts). Pushing a second copy made every physical press arrive
           twice, which the game read as a double tap. */
        return 0;
    }
    if (action == 2) {  // axis: OHOS gives -100..100 or raw; SDL wants -32768..32767
        if (idx < 0 || idx >= SDL_GAMEPAD_AXIS_COUNT) return -3;
        Sint16 v = (Sint16)(val < -32768 ? -32768 : val > 32767 ? 32767 : val);
        SDL_SetJoystickVirtualAxis(g_vpad, (SDL_GamepadAxis)idx, v);
        {
            SDL_Event e;
            SDL_zero(e);
            e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
            e.gaxis.type = (SDL_EventType)e.type;
            e.gaxis.which = SDL_GetJoystickID(g_vpad);
            e.gaxis.axis = (Uint8)idx;
            e.gaxis.value = v;
            SDL_PushEvent(&e);
        }
        return 0;
    }
    return -4;
}

struct CoreStartArgs { char files[1024]; char game[1024]; };

/* The game's main loop never returns while playing: run it off the UI thread so
   ArkUI keeps pumping events (a blocking UI thread is an ANR, which the system kills). */
static void *core_main_thread(void *arg) {
    CoreStartArgs *a = (CoreStartArgs *)arg;
    plat_affinity_set_full();  // the app runtime parks the process on the little cores; the guest threads then inherit that mask
    char *argv[3] = {(char *)"mhgurecomp", a->game, NULL};
    LOG("main thread: entering main()");
    int rc = main(2, argv);
    LOG("main() returned %d", rc);
    free(a);
    return NULL;
}

static char g_config_dir[1024] = {0};

/* ---- tiny file helpers for the direct-read migration -------------------------------------- */
static bool path_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}
static void mkdirs_simple(const char *p) {
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s", p);
    for (char *q = tmp + 1; *q; q++) {
        if (*q == '/') { *q = 0; mkdir(tmp, 0755); *q = '/'; }
    }
    mkdir(tmp, 0755);
}
static void copy_file_simple(const char *src, const char *dst) {
    FILE *a = fopen(src, "rb");
    if (!a) return;
    FILE *b = fopen(dst, "wb");
    if (!b) { fclose(a); return; }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) {
        if (fwrite(buf, 1, n, b) != n) break;
    }
    fclose(a);
    fclose(b);
}
/* Copies files that the destination lacks; never overwrites newer data already there. */
static void copy_tree_missing(const char *src, const char *dst, int depth) {
    if (depth > 12) return;
    DIR *d = opendir(src);
    if (!d) return;
    mkdirs_simple(dst);
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char s[1400], t[1400];
        snprintf(s, sizeof s, "%s/%s", src, e->d_name);
        snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        struct stat st;
        if (stat(s, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            copy_tree_missing(s, t, depth + 1);
        } else if (!path_exists(t)) {
            copy_file_simple(s, t);
        }
    }
    closedir(d);
}
static bool has_save_in(const char *saves) {
    char p[1500];
    snprintf(p, sizeof p, "%s/system", saves);          // default layout: contents directly in Saves/
    if (path_exists(p)) return true;
    snprintf(p, sizeof p, "%s/save_0/system", saves);   // custom / save_0 layout
    return path_exists(p);
}
extern "C" int core_start(const char *files, const char *game, const char *config) {
    snprintf(g_files, sizeof(g_files), "%s", files ? files : "");
    snprintf(g_game, sizeof(g_game), "%s", game ? game : "");
    snprintf(g_config_dir, sizeof(g_config_dir), "%s", (config && config[0]) ? config : files);
    g_diag_game = g_game;
    { char lp2[1200]; snprintf(lp2, sizeof(lp2), "%s/gamedir_raw.log", g_files[0] ? g_files : ".");
      FILE *df = fopen(lp2, "w");
      if (df) { fprintf(df, "RAW=[%s] len=%zu\n", game ? game : "(null)", game ? strlen(game) : 0); diag_into(df); fclose(df); } }
    /* trim trailing whitespace from the picked folder path */
    size_t gl = strlen(g_game);
    while (gl > 0 && (g_game[gl-1] == ' ' || g_game[gl-1] == '\n' || g_game[gl-1] == '\r' || g_game[gl-1] == '\t')) g_game[--gl] = 0;
    LOG("core_start: files=%{public}s game=%{public}s", g_files, g_game);
    /* The game resolves "save/save_0", mods/ and cheats/ relative to the cwd, and
       plat_user_dir() needs HOME/XDG_DATA_HOME: without these the save mount lands on
       "/" and the game reports the SD card as non-accessible. */
    if (chdir(g_files) != 0) LOG("chdir(%{public}s) failed errno=%d", g_files, errno);
    setenv("HOME", g_files, 1);
    setenv("XDG_DATA_HOME", g_files, 1);
    setenv("XDG_CONFIG_HOME", g_files, 1);
    setenv("MHGU_HOME", g_files, 1);   // all writable files (mods/cheats/saves/ini) live in the app sandbox:
                                      // the picked folder is read-only through the file service, so native writes
                                      // (config .tmp + rename, saves) fail there (NX2Harmony does the same).
    setenv("MHGU_DATA_DIR", g_game, 1);
#ifndef MHGU_NO_TESTMODE
    // Test mode (test build only): a non-empty control.txt in the files folder boots straight into
    // quest 101 with action/log tracing and the auto-evade timer, for unattended input testing.
    {
        char ctl[1100];
        struct stat sb;
        snprintf(ctl, sizeof ctl, "%s/control.txt", g_files);
        if (stat(ctl, &sb) == 0 && sb.st_size > 0) {
            setenv("MHGU_CONTROL", ctl, 1);
            setenv("MHGU_QUICKHUNT", "101", 1);
            setenv("MHGU_LOG_MOVES", "1", 1);
            setenv("MHGU_EMTRACE", "1", 1);
            setenv("MHGU_CJTRACE", "1", 1);
            setenv("MHGU_AUTO_ART", "1", 1);
            setenv("MHGU_PAD_AUTOTEST", "1", 1);  // self-test the direct ZL/ZR channel
            LOG("test mode: control=%{public}s", ctl);
        }
    }
#endif
    /* ---- direct-read mode ----------------------------------------------------------------
       The launcher passes the player's REAL folders (game + config) and sets MHGU_DIRECT=1.
       Then nothing is mirrored into the sandbox: the config .ini, Saves/, mods/ and the game
       files are opened by their POSIX paths. Works where the picked folder is a real path
       (e.g. Download/...); a file-service virtual area (HO_DATA_EXT_MISC/...) cannot be opened
       natively, which is what the probe below reports. */
    const bool direct = getenv("MHGU_DIRECT") && strcmp(getenv("MHGU_DIRECT"), "1") == 0;
    if (direct && g_config_dir[0]) {
        chdir(g_config_dir);
        setenv("HOME", g_config_dir, 1);
        setenv("XDG_DATA_HOME", g_config_dir, 1);
        setenv("XDG_CONFIG_HOME", g_config_dir, 1);
        setenv("MHGU_HOME", g_config_dir, 1);
        char dini[1200], dsv[1200], dctl[1200], dmods[1200];
        snprintf(dini, sizeof dini, "%s/mhgurecomp.ini", g_config_dir);
        setenv("MHGU_CONFIG", dini, 1);
        snprintf(dsv, sizeof dsv, "%s/Saves", g_config_dir);
        snprintf(dctl, sizeof dctl, "%s/control.txt", g_config_dir);
        setenv("MHGU_CONTROL", dctl, 1);
        /* mods resolve through the cwd fallback ("mods"); pin them so a stray <game>/mods can never
           take precedence over the player's config folder. */
        snprintf(dmods, sizeof dmods, "%s/mods", g_config_dir);
        setenv("MHGU_MODS_DIR", dmods, 1);
        /* One-time migration: earlier builds kept the ini, saves, mods and cheats in the app sandbox
           (MHGU_HOME). Direct mode moves those roots into the player's folders, so carry the existing
           profile along instead of booting into an empty save list. Only files that are MISSING at the
           destination are copied, so newer data in the player's folder always wins. */
        if (g_files[0]) {
            char sbp[1400], dstp[1400];
            snprintf(sbp, sizeof sbp, "%s/mhgurecomp.ini", g_files);
            if (!path_exists(dini) && path_exists(sbp)) {
                copy_file_simple(sbp, dini);
                LOG("direct: settings migrated from the sandbox");
            }
            snprintf(sbp, sizeof sbp, "%s/Saves", g_files);
            if (!has_save_in(dsv)) { copy_tree_missing(sbp, dsv, 0); }
            snprintf(sbp, sizeof sbp, "%s/save", g_files);       // older save/save_0 layout
            if (!has_save_in(dsv)) { copy_tree_missing(sbp, dsv, 0); }
            if (has_save_in(dsv)) {
                LOG("direct: save migrated into %{public}s", dsv);
            }
            // mods belong to the CONFIG folder (not the game folder): bring the sandbox copy over
            // only when the player's mods folder is missing, never overwriting what is there.
            snprintf(sbp, sizeof sbp, "%s/mods", g_files);
            snprintf(dstp, sizeof dstp, "%s/mods", g_config_dir);
            copy_tree_missing(sbp, dstp, 0);
            snprintf(sbp, sizeof sbp, "%s/cheats", g_files);
            snprintf(dstp, sizeof dstp, "%s/cheats", g_config_dir);
            copy_tree_missing(sbp, dstp, 0);
        }
        /* IMPORTANT: do NOT set MHGU_SAVE_DIR here. Its presence makes save_layout_init() return
           before recording the slot, and fs.c then mounts "<MHGU_SAVE_DIR>/save_0" instead of the
           slot itself — the exact "There is no data to load" we hit with the save sitting directly
           in <config>/Saves. With MHGU_HOME only, base_dir() takes MHGU_HOME and the slot becomes
           <config>/Saves (its contents, not a nested save_0). */
        LOG("core_start: DIRECT mode home=%{public}s (saves follow MHGU_HOME)", g_config_dir);
    }
    /* POSIX probe: proves whether native open()/opendir() reach the picked folders at all. */
    {
        char pl[1400];
        snprintf(pl, sizeof pl, "%s/direct_probe.log", g_files[0] ? g_files : ".");
        FILE *pf = fopen(pl, "w");
        if (pf) {
            fprintf(pf, "direct=%d\n", direct ? 1 : 0);
            fprintf(pf, "game=[%s]\nconfig=[%s]\n", g_game, g_config_dir);
            char p[1400];
            snprintf(p, sizeof p, "%s/exefs/main", g_game);
            struct stat st;
            int sr = stat(p, &st);
            fprintf(pf, "stat exefs/main -> %d errno=%d size=%lld\n", sr, errno,
                    sr == 0 ? (long long)st.st_size : -1LL);
            FILE *f = fopen(p, "rb");
            fprintf(pf, "fopen exefs/main -> %s\n", f ? "ok" : strerror(errno));
            if (f) fclose(f);
            DIR *dg = opendir(g_game);
            fprintf(pf, "opendir game -> %s\n", dg ? "ok" : strerror(errno));
            if (dg) {
                struct dirent *de; int n = 0;
                while ((de = readdir(dg)) != NULL && n < 10) { fprintf(pf, "  %s\n", de->d_name); n++; }
                closedir(dg);
            }
            snprintf(p, sizeof p, "%s/romfs", g_game);
            DIR *dr = opendir(p);
            fprintf(pf, "opendir game/romfs -> %s\n", dr ? "ok" : strerror(errno));
            if (dr) closedir(dr);
            snprintf(p, sizeof p, "%s/mods", g_config_dir);
            DIR *dm = opendir(p);
            fprintf(pf, "opendir config/mods -> %s\n", dm ? "ok" : strerror(errno));
            if (dm) {
                struct dirent *de; int n = 0;
                while ((de = readdir(dm)) != NULL && n < 10) { fprintf(pf, "  %s\n", de->d_name); n++; }
                closedir(dm);
            }
            snprintf(p, sizeof p, "%s/Saves", g_config_dir);
            DIR *ds = opendir(p);
            fprintf(pf, "opendir config/Saves -> %s\n", ds ? "ok" : strerror(errno));
            if (ds) closedir(ds);
            /* write test: the config .ini must be creatable in place */
            snprintf(p, sizeof p, "%s/.write_probe", g_config_dir);
            FILE *wf = fopen(p, "wb");
            fprintf(pf, "fopen config/.write_probe -> %s\n", wf ? "ok" : strerror(errno));
            if (wf) { fputs("x", wf); fclose(wf); remove(p); }
            fclose(pf);
        }
    }
    /* Control channel (runtime/host_input.c): "shot <name>", "fill 1", "keyev", "type"... appended from outside
       while the game runs. Defaulting it here keeps the diagnostics reachable without an ArkTS change. */
    { char ctl[1200]; snprintf(ctl, sizeof(ctl), "%s/control.txt", g_files);
      setenv("MHGU_CONTROL", ctl, 0); }  // (keep an explicit one if the launcher set it)
    { char cfg[1200]; snprintf(cfg, sizeof(cfg), "%s/mhgurecomp.ini", g_files);
      setenv("MHGU_CONFIG", cfg, 1); }
    /* Direct mode re-applies its roots HERE, after the sandbox defaults above: otherwise MHGU_CONFIG
       (and the control channel) silently pointed back at the app sandbox while HOME/MHGU_MODS_DIR
       stayed on the player's folder — the mix that made the game read the sandbox ini (FSR on / 120 fps)
       and drop the frame rate. */
    if (direct && g_config_dir[0]) {
        char dcfg[1200], dctl2[1200];
        snprintf(dcfg, sizeof dcfg, "%s/mhgurecomp.ini", g_config_dir);
        setenv("MHGU_CONFIG", dcfg, 1);
        snprintf(dctl2, sizeof dctl2, "%s/control.txt", g_config_dir);
        setenv("MHGU_CONTROL", dctl2, 1);
        LOG("core_start: DIRECT config=%{public}s", dcfg);
    }
    /* ArkTS syncConfig() mirrors the picked config folder into the sandbox before start,
       and pushes everything back on exit: native stays on the reliable sandbox filesystem. */
    { /* game lib lives next to this .so in the app's nativeLibraryDir; use dladdr on a known symbol */
      Dl_info di; char gamelib[1200] = {0};
      if (dladdr((void*)(uintptr_t)&core_start, &di) && di.dli_fname) {
        const char *slash = strrchr(di.dli_fname, '/');
        if (slash) { snprintf(gamelib, sizeof(gamelib), "%.*s/libmhgugame.so", (int)(slash - di.dli_fname), di.dli_fname); }
      }
      if (!gamelib[0]) snprintf(gamelib, sizeof(gamelib), "%s/libmhgugame.so", g_files);
      setenv("MHGU_GAME_LIB", gamelib, 1);
      { char lp3[1200]; snprintf(lp3, sizeof(lp3), "%s/gamelib_path.log", g_files[0] ? g_files : ".");
        FILE *df = fopen(lp3, "w"); if (df) { fprintf(df, "%s\n", gamelib); fclose(df); } }
    }
    setenv("SDL_VIDEODRIVER", "ohos", 1);
    SDL_SetHint("SDL_VIDEO_DRIVER", "ohos");
    char logpath[1200];
    snprintf(logpath, sizeof(logpath), "%s/mhgu.log", g_files);
    FILE *lf = fopen(logpath, "w");
    LOG("open log %{public}s -> %{public}s", logpath, lf ? "OK" : "FAILED");
    if (lf) { freopen(logpath, "w", stderr); freopen(logpath, "a", stdout); fclose(lf); }
    LOG("guest reserve: failed=%d errno=%d got=%p base=0x%llx", g_mhgu_reserve_failed, g_mhgu_reserve_errno, g_mhgu_reserve_got, (unsigned long long)g_mhgu_reserve_base);
    CoreStartArgs *args = (CoreStartArgs *)calloc(1, sizeof(CoreStartArgs));
    if (!args) return -2;
    snprintf(args->files, sizeof(args->files), "%s", g_files);
    snprintf(args->game, sizeof(args->game), "%s", g_game);
    pthread_t th;
    if (pthread_create(&th, NULL, core_main_thread, args) != 0) { free(args); return -3; }
    pthread_detach(th);
    LOG("core_start: main thread launched");
    /* Game Controller Kit monitors disabled for diagnosis (v120):
       their early device callbacks race with the guest JIT setup and caused
       SIGILL in libmhgugame.so __do_init. Keep ohos_gamepad.cpp linked. */
    return 0;
}

/* Can the native side open <dir>/exefs/main? ArkTS's fs goes through the file service
   and can hold a grant that native open() does not (a reinstall drops the grant and
   fopen returns EPERM). The UI asks this before starting so the game never dies on
   "cannot load exefs/main". */
extern "C" int core_probe(const char *dir) {
    if (!dir || !*dir) return -1;
    char p[1400];
    snprintf(p, sizeof p, "%s/exefs/main", dir);
    /* open(), not fopen(): in the OHOS sandbox fopen() can be refused (EPERM) where a plain
       open() of the very same file succeeds, which made the launcher say "no exefs/main" while the
       game itself could read it (runtime/host_input.c's direct probe does exactly this). */
    int fd = open(p, O_RDONLY);
    if (fd < 0) { LOG("probe: %s -> errno=%d", p, errno); return -errno; }
    close(fd);
    LOG("probe: %s -> ok", p);
    return 0;
}

extern "C" const char *core_getlog(void) {
    static char buf[1024 * 1024];
    buf[0] = 0;
    char path[1200];
    snprintf(path, sizeof(path), "%s/mhgu.log", g_files);
    FILE *f = fopen(path, "rb");
    if (!f) return "(no log file)";
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) sz = 0; if (sz > (long)sizeof(buf) - 1) sz = (long)sizeof(buf) - 1;
    size_t got = fread(buf, 1, (size_t)sz, f); buf[got] = 0; fclose(f);
    return buf;
}
