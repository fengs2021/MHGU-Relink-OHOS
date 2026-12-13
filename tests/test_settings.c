// Host-only persistence regression test. No game files or live save are used.
// clang -Iruntime tests/test_settings.c runtime/config.c runtime/config_store.c -lSDL3 -o test-settings.exe
#include "config.h"
#include "menu_confirm.h"
#include "settings_locale.h"
#include <SDL3/SDL.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define set_env(key, value) _putenv_s(key, value)
#else
#define set_env(key, value) setenv(key, value, 1)
#endif

volatile uint64_t g_present_count;  // (runtime/ui.c's frame counter: config.c's model previews read it)

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    char *text = malloc(size + 1); assert(text);
    assert(fread(text, 1, size, f) == (size_t)size); text[size] = 0;
    fclose(f); return text;
}
static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fputs(text, f) >= 0 && !fclose(f));
}
static void file_equals(const char *path, const char *expected) {
    char *actual = read_file(path);
    assert(!strcmp(actual, expected));
    free(actual);
}
static void removed_motion_settings(const char *path) {
    const char *const keys[] = {"Motion", "MotionGain", "MotionInvertX", "MotionInvertY"};
    char error[256], help[256];
    float minimum, maximum;
    for (int i = 0; i < 4; ++i) {
        assert(!config_setting(keys[i]));
        assert(!config_help(keys[i], help, sizeof help));
        assert(!config_range(keys[i], &minimum, &maximum) && !config_restart_key(keys[i]));
    }
    assert(config_setting("ObjectMotion")); // FSR object motion is unrelated to sensor input.
    remove(path);
    g_config = config_defaults(); config_load();
    char *text = read_file(path);
    assert(!strstr(text, "\nMotion =") && !strstr(text, "MotionGain") &&
           !strstr(text, "MotionInvertX") && !strstr(text, "MotionInvertY"));
    free(text);

    const char *legacy = "[Controls]\nMotion = Always\nMotionGain = not-a-number\n"
                         "MotionInvertX = invalid\nMotionInvertY = On\n";
    write_file(path, legacy);
    g_config = config_defaults(); config_load();
    Config expected = config_defaults(), loaded = config_editable();
    for (int i = 0; i < g_nsettings; ++i) assert(config_equal(&g_settings[i], &loaded, &expected));
    loaded.volume = expected.volume = 37;
    assert(config_save(&loaded, error, sizeof error));
    text = read_file(path);
    assert(strstr(text, legacy)); // Preserve unknown lines, without letting them affect settings or validation.
    free(text);
    g_config = config_defaults(); config_load();
    loaded = config_editable();
    for (int i = 0; i < g_nsettings; ++i) assert(config_equal(&g_settings[i], &loaded, &expected));
    puts("PASS: removed motion keys have no settings, help or defaults; legacy values including invalid values are ignored, preserved on Save and cannot affect current settings");
}
static void auto_r_roundtrip(const char *path) {
    char error[256];
    remove(path);
    g_config = config_defaults(); config_load();
    assert(!config_editable().touch_auto_r && !config_live_touch_auto_r());
    char *text = read_file(path);
    assert(strstr(text, "AutoR = Off"));
    free(text);
    for (int enabled = 0; enabled < 2; enabled++) {
        char legacy[256];
        snprintf(legacy, sizeof legacy,
                 "; Existing user configuration\n[Touch]\nAutoR = %s ; keep my choice\n"
                 "FloatingStick = On\nShowGuard = Off\n", enabled ? "On" : "Off");
        write_file(path, legacy);
        g_config = config_defaults(); config_load();
        Config loaded = config_editable();
        assert(loaded.touch_auto_r == enabled && config_live_touch_auto_r() == enabled);
        assert(loaded.touch_floating && !loaded.touch_show[TB_GUARD]);
        text = read_file(path);
        assert(strstr(text, legacy)); // Loading may append missing sections but must not migrate AutoR.
        free(text);
        loaded.volume = 37;
        assert(config_save(&loaded, error, sizeof error)); // An unrelated Save preserves the explicit choice.
        g_config = config_defaults(); config_load();
        assert(config_editable().touch_auto_r == enabled && config_live_touch_auto_r() == enabled);
        Config edited = config_editable();
        edited.touch_auto_r = !enabled;
        assert(config_save(&edited, error, sizeof error) && config_live_touch_auto_r() == !enabled);
        assert(!config_restart_required(&edited) && !config_restart_key("AutoR"));
        text = read_file(path);
        assert(strstr(text, enabled ? "AutoR = Off" : "AutoR = On"));
        free(text);
        g_config = config_defaults(); config_load();
        Config roundtrip = config_editable();
        assert(roundtrip.touch_auto_r == !enabled && config_live_touch_auto_r() == !enabled);
        assert(roundtrip.touch_floating && !roundtrip.touch_show[TB_GUARD]);
    }
    puts("PASS: automatic running (AutoR) defaults Off for new files, honors existing On/Off without migration, and saves/reloads both choices live without changing floating-stick or manual-R visibility");
}
static void companion_transaction(const char *path) {
    char companion[1024], staged[1024], backup[1060], error[256];
    snprintf(companion, sizeof companion, "%s.layout", path);
    snprintf(staged, sizeof staged, "%s.staged", path);
    snprintf(backup, sizeof backup, "%s.previous", companion);
    remove(companion); remove(staged); remove(backup);
    Config current = config_editable(), next = current;
    next.volume = current.volume == 19 ? 29 : 19;
    strcpy(next.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE][0], "L+R");
    next.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE][0] = PADB_R3;
    strcpy(next.touch_combo_name[0], "模板连招");
    write_file(companion, "old common layout\n");
    write_file(staged, "new common layout\n");
    assert(config_save_with_companion(&next, staged, companion, error, sizeof error));
    assert(config_editable().volume == next.volume);
    assert(fabsf(config_audio_gain() - next.volume / 100.0f) < 0.001f);
    file_equals(companion, "new common layout\n");
    assert(!fopen(staged, "rb") && !fopen(backup, "rb"));
    g_config = config_defaults(); config_load();
    Config persisted = config_editable();
    assert(persisted.volume == next.volume);
    assert(!strcmp(persisted.touch_combo_name[0], "模板连招"));
    assert(!strcmp(persisted.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE][0], "L+R"));
    assert(persisted.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE][0] == PADB_R3);
    char *ini_before = read_file(path);
    next.volume = current.volume;
    strcpy(next.touch_combo_name[0], "不应写入");

    // A missing staged layout and a retained recovery backup both fail closed.
    assert(!config_save_with_companion(&next, staged, companion, error, sizeof error));
    file_equals(companion, "new common layout\n");
    file_equals(path, ini_before);
    write_file(staged, "candidate layout\n");
    write_file(backup, "recoverable previous layout\n");
    assert(!config_save_with_companion(&next, staged, companion, error, sizeof error));
    file_equals(companion, "new common layout\n");
    file_equals(staged, "candidate layout\n");
    file_equals(backup, "recoverable previous layout\n");
    file_equals(path, ini_before);
    remove(backup);
    // Invalid settings and overlapping destinations may not consume the staged layout.
    Config invalid = next; invalid.volume = 101;
    assert(!config_save_with_companion(&invalid, staged, companion, error, sizeof error));
    assert(!config_save_with_companion(&next, companion, companion, error, sizeof error));
    assert(!config_save_with_companion(&next, staged, path, error, sizeof error));
    assert(!config_save_with_companion(&next, NULL, companion, error, sizeof error));
    file_equals(staged, "candidate layout\n");
    file_equals(companion, "new common layout\n");
    file_equals(path, ini_before);
#ifdef _WIN32
    // Deny only deletion of the INI: both layout moves succeed, then the final INI rename fails.
    // This exercises real rollback with the actual Windows filesystem, without production hooks.
    HANDLE locked = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(locked != INVALID_HANDLE_VALUE);
    assert(!config_save_with_companion(&next, staged, companion, error, sizeof error));
    assert(CloseHandle(locked));
    file_equals(companion, "new common layout\n");
    file_equals(path, ini_before);
    assert(!fopen(backup, "rb"));
    assert(config_editable().volume == persisted.volume);
    assert(fabsf(config_audio_gain() - persisted.volume / 100.0f) < 0.001f);
    char live_name[TOUCH_COMBO_NAME_MAX];
    config_live_touch_combo_name(0, live_name, sizeof live_name);
    assert(!strcmp(live_name, "模板连招"));

    // On the first layout save there is no old file: failed INI commit removes the installed candidate.
    remove(companion);
    write_file(staged, "first common layout\n");
    locked = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(locked != INVALID_HANDLE_VALUE);
    assert(!config_save_with_companion(&next, staged, companion, error, sizeof error));
    assert(CloseHandle(locked));
    assert(!fopen(companion, "rb") && !fopen(backup, "rb"));
    file_equals(path, ini_before);
    assert(config_editable().volume == persisted.volume);
#endif
    remove(companion); remove(staged); remove(backup); free(ini_before);
    puts("PASS: real settings/layout companion transaction, persisted combos/names, missing input, retained recovery backup, invalid paths/settings and failed final INI commit keep prior files and live configuration");
}
static void universal_combo_roundtrip(const char *path) {
    FILE *f = fopen(path, "wb"); assert(f);
    fputs("[Touch]\n", f);
    for (int i = 1; i <= TOUCH_COMBOS; i++)
        fprintf(f, "Combo%d = X+A\nCombo%dPad = L3\n", i, i);
    fputs("GreatSwordCombo1 = B\nMelee1Combo1 = L+ZL\nMelee3Combo1 = R+ZR\n"
          "UniversalCombo2 =\nUniversalCombo2Pad = None\n", f);
    fclose(f);
    g_config = config_defaults(); config_load();
    Config migrated = config_editable();
    for (int i = 0; i < TOUCH_COMBOS; i++) {
        assert(!strcmp(migrated.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE][i], i == 1 ? "" : "X+A"));
        assert(migrated.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE][i] == (i == 1 ? PADB_NONE : PADB_L3));
    }
    const char *const combos[TOUCH_COMBOS] = {"L+R", "X+A", "ZL+ZR", "L+X", "R+A", "Plus+Minus"};
    const char *const names[TOUCH_COMBOS] = {"蓄力射击", "大剑连招", "翻滚防御", "狩技切换", "R+A 连击", "菜单组合"};
    Config edited = migrated;
    for (int i = 0; i < TOUCH_COMBOS; i++) {
        char key[32];
        snprintf(key, sizeof key, "UniversalCombo%d", i + 1);
        const ConfigSetting *combo = config_setting(key);
        assert(combo && !config_restart_key(key) && config_parse(combo, combos[i], &edited));
        snprintf(key, sizeof key, "UniversalCombo%dPad", i + 1);
        assert(config_setting(key));
        edited.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE][i] = PADB_L3 + i;
        snprintf(key, sizeof key, "Combo%dName", i + 1);
        const ConfigSetting *name = config_setting(key);
        assert(name && !config_restart_key(key) && config_parse(name, names[i], &edited));
    }
    char error[256];
    assert(config_save(&edited, error, sizeof error));
    config_set_touch_profile(TOUCH_UNIVERSAL_PROFILE);
    assert(config_live_touch_profile() == TOUCH_UNIVERSAL_PROFILE);
    for (int i = 0; i < TOUCH_COMBOS; i++) {
        assert(config_live_touch_combo(TOUCH_UNIVERSAL_PROFILE, i) == config_combo_mask(combos[i]));
        assert(config_live_touch_combo_pad(TOUCH_UNIVERSAL_PROFILE, i) == PADB_L3 + i);
        char name[TOUCH_COMBO_NAME_MAX];
        config_live_touch_combo_name(i, name, sizeof name);
        assert(!strcmp(name, names[i]));
    }
    g_config = config_defaults(); config_load();
    Config loaded = config_editable();
    assert(!memcmp(loaded.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE], edited.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE],
                   sizeof loaded.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE]));
    assert(!memcmp(loaded.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE], edited.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE],
                   sizeof loaded.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE]));
    assert(!memcmp(loaded.touch_weapon_combo, migrated.touch_weapon_combo,
                   TOUCH_UNIVERSAL_PROFILE * sizeof loaded.touch_weapon_combo[0]));
    assert(!memcmp(loaded.touch_weapon_combo_pad, migrated.touch_weapon_combo_pad,
                   TOUCH_UNIVERSAL_PROFILE * sizeof loaded.touch_weapon_combo_pad[0]));
    assert(!memcmp(loaded.touch_combo, migrated.touch_combo, sizeof loaded.touch_combo));
    assert(!memcmp(loaded.touch_combo_pad, migrated.touch_combo_pad, sizeof loaded.touch_combo_pad));
    assert(!memcmp(loaded.touch_combo_name, edited.touch_combo_name, sizeof loaded.touch_combo_name));
    char *saved = read_file(path);
    assert(strstr(saved, "Combo1Name = 蓄力射击") && strstr(saved, "Combo6Name = 菜单组合"));
    free(saved);
    // Invalid display names never replace the saved file or the published live value.
    const char *const invalid[] = {"name\nFPS=30", "name\rnext", "name;comment", "name#comment"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        Config bad = loaded;
        strcpy(bad.touch_combo_name[0], invalid[i]);
        assert(!config_save(&bad, error, sizeof error));
        char name[TOUCH_COMBO_NAME_MAX];
        config_live_touch_combo_name(0, name, sizeof name);
        assert(!strcmp(name, names[0]));
    }
    // A bounded UTF-8 read never emits a partial Chinese character.
    char short_name[6] = {'x', 'x', 'x', 'x', 'x', 'x'};
    config_live_touch_combo_name(0, short_name, sizeof short_name);
    assert(!strcmp(short_name, "蓄"));
    char untouched = 'x';
    config_live_touch_combo_name(0, &untouched, 0);
    assert(untouched == 'x');
    config_live_touch_combo_name(-1, short_name, sizeof short_name);
    assert(!*short_name);
    config_live_touch_combo_name(TOUCH_COMBOS, short_name, sizeof short_name);
    assert(!*short_name);
    Config bounded = loaded;
    char maximum[TOUCH_COMBO_NAME_MAX];
    memset(maximum, 'x', sizeof maximum - 1); maximum[sizeof maximum - 1] = 0;
    assert(config_parse(config_setting("Combo1Name"), maximum, &bounded));
    assert(config_save(&bounded, error, sizeof error));
    char multibyte[96];
    for (int i = 0; i < 30; i++) memcpy(multibyte + i * 3, "蓄", 3);
    multibyte[90] = 0;
    assert(config_parse(config_setting("Combo1Name"), multibyte, &bounded));
    assert(strlen(bounded.touch_combo_name[0]) == 63);
    assert(config_save(&bounded, error, sizeof error));
    loaded = bounded;
    loaded.touch_weapon_combo[TOUCH_UNIVERSAL_PROFILE][1][0] = 0;
    loaded.touch_weapon_combo_pad[TOUCH_UNIVERSAL_PROFILE][1] = PADB_NONE;
    loaded.touch_combo_name[1][0] = 0;
    strcpy(loaded.touch_combo_name[2], "   ");
    assert(config_save(&loaded, error, sizeof error));
    g_config = config_defaults(); config_load();
    assert(!config_live_touch_combo(TOUCH_UNIVERSAL_PROFILE, 1));
    assert(config_live_touch_combo_pad(TOUCH_UNIVERSAL_PROFILE, 1) == PADB_NONE);
    config_live_touch_combo_name(1, short_name, sizeof short_name);
    assert(!*short_name);
    config_live_touch_combo_name(2, short_name, sizeof short_name);
    assert(!*short_name);
    puts("PASS: six universal combos, controller mappings and UTF-8 names round-trip independently; blank names fall back, invalid names keep live data, bounded reads preserve UTF-8, and every legacy profile stays unchanged.");
}
static void combo_text_bounds(void) {
    char full[128];
    config_combo_text(0xffff, full, sizeof full);
    assert(config_combo_mask(full) == 0xffff);
    config_combo_text(0xffff, NULL, 0);
    config_combo_text(0xffff, NULL, 8);
    for (size_t size = 0; size <= strlen(full) + 2; size++) {
        char bounded[128];
        memset(bounded, '!', sizeof bounded);
        config_combo_text(0xffff, bounded, size);
        assert(bounded[size] == '!');
        if (!size) { assert(bounded[0] == '!'); continue; }
        assert(memchr(bounded, 0, size));
        const size_t length = strlen(bounded);
        assert(!length || bounded[length - 1] != '+');
        char restored[128];
        config_combo_text(config_combo_mask(bounded), restored, sizeof restored);
        assert(!strcmp(bounded, restored)); // A short buffer contains complete button names only.
    }
    puts("PASS: combined-button text handles null/zero buffers and every output capacity without overflow or partial tokens");
}
int main(int argc, char **argv) {
    assert(argc == 2);
    assert(!config_live_touch_auto_r()); // Before the first load the live default must also be Off.
    assert(config_live_mouse_input()); // [Mouse] MouseInput defaults On.
    char mouse_help[2048];
    assert(config_help("MouseInput", mouse_help, sizeof mouse_help) && strstr(mouse_help, "Off: the game takes nothing from the mouse"));
    assert(!strcmp(settings_text(1, "Mouse input"), "Entrada del ratón"));
    assert(!strcmp(settings_text(2, "Mouse input"), "鼠标输入"));
    assert(!strcmp(settings_text(1, "Off: the game takes nothing from the mouse - no camera, no clicks, no menu pointer - and a touch screen's taps"),
           "Desactivado: el juego no toma nada del ratón (ni cámara, ni clics, ni puntero de menús), y los toques de una pantalla táctil"));
    assert(settings_help_zh("MouseInput") && strstr(settings_help_zh("MouseInput"), "关闭"));
    {  // ([Monster HP] clamps an older version's or a hub host's out-of-range value)
        Config clamped = config_defaults();
        assert(config_parse(config_setting("1Player"), "0.05", &clamped) && clamped.hp.scale[0] == HP_SCALE_MIN);
        assert(config_parse(config_setting("1Player"), "20", &clamped) && clamped.hp.scale[0] == HP_SCALE_MAX);
        assert(config_parse(config_setting("HubHP"), "0.5", &clamped) && clamped.hp.village == HP_VILLAGE_MIN);
    }
    const char *path = argv[1];
    FILE *f = fopen(path, "wb"); assert(f);
    fputs("; Keep this comment\r\n[Display]\r\nMode = Borderless Window\r\nResolution = Desktop\r\nRenderResolution = Auto\r\n"
          "AspectRatio = 21:9\r\nFOV = 1.1 ; camera comment\r\n"
          "[Performance]\r\nFPS = 60\r\nFrameRate = 60\r\nGrassOn = Off\r\n[Monster HP]\r\nQuest101 = 0.6\r\nQuest102 = 1, 2, 3, 4\r\n"
          "[Upscaler]\r\nUpscaler = FSR4\r\n"  // (from when FSR 4 existed: ignored, and kept like any unknown line)
          "[Future section]\r\nFutureOption = preserve-me", f);
    fclose(f);
    set_env("MHGU_CONFIG", path);
    set_env("MHGU_WINDOW", "900x600");
    set_env("MHGU_FOV", "1.6");
    set_env("MHGU_FRAMERATE", "144.5");
    Config initial = g_config;
    config_load();
    Config c = config_editable();
    assert(c.width == 0 && c.height == 0 && c.render_w == 0 && c.render_h == 0);
    assert(fabsf(c.fov - 1.1f) < 0.001f);
    assert(g_config.width == 900 && fabsf(g_config.fov - 1.6f) < 0.001f);
    assert(c.hp.quests == 2 && c.language == 0 && c.button_icons == 0);
    assert(!c.draw_grass && !config_grass_draw());
    assert(c.mouse_input == 1 && config_live_mouse_input() == 1);  // (a file without MouseInput keeps the default)
    assert(c.touch_auto_r == 0 && config_live_touch_auto_r() == 0);
    assert(c.touch_floating == 0 && config_live_touch_floating() == 0);
    assert(!c.persistent_lock_on && !config_live_persistent_lock_on());
    assert(!config_restart_required(&c)); // Raw Auto/Desktop survives environment resolution.
    assert(fabsf(config_live_fov()-1.6f)<0.001f && fabsf(config_live_fps()-144.5f)<0.001f);
    Config volume_only=c; volume_only.volume=35;
    char error[256];
    assert(config_save(&volume_only,error,sizeof error));
    assert(fabsf(config_live_fov()-1.6f)<0.001f && fabsf(config_live_fps()-144.5f)<0.001f);
    float camera_before=camera_fovy(0.5f,g_render_aspect);
    c.menu_confirm = MENU_CONFIRM_SOUTH; c.menu_scale = 170; c.fps = 120; c.fov = 1.2f; c.volume = 25; c.confirm_exit = 0; c.language = 1; c.button_icons = 2;
    c.fxaa=0; c.msaa=4; c.vsync=0; c.face_buttons=FACE_LABEL; c.background_input=0; c.mouse_sensitivity=2.5f; c.mouse_sensitivity_y=1.5f; c.mouse_invert_y=1; c.mouse_smoothing=0.5f; c.mouse_capture=MOUSE_CAPTURE_HUNT; c.mouse_input=0;
    c.touch_auto_r = 0;
    c.touch_floating = 1;
    c.persistent_lock_on = 1;
    assert(config_save(&c,error,sizeof error) && !config_restart_required(&c));
    assert(config_live_fps()==120 && fabsf(config_live_fov()-1.2f)<0.001f);
    assert(config_live_msaa()==4 && !config_live_vsync() && !config_live_fxaa());
    assert(config_live_face_buttons()==FACE_LABEL && !config_live_background_input());
    assert(!config_live_touch_auto_r());
    assert(config_live_touch_floating());
    assert(config_live_persistent_lock_on());
    assert(config_live_mouse_sensitivity_y()==1.5f && config_live_mouse_invert_y()==1 && config_live_mouse_smoothing()==0.5f && config_live_mouse_capture()==MOUSE_CAPTURE_HUNT);
    assert(!config_live_mouse_input());
    assert(config_live_mouse_sensitivity()==2.5f && camera_fovy(0.5f,g_render_aspect)<camera_before);
    assert(camera_fovy(0.5f,g_render_aspect*1.002f)<camera_before && camera_fovy(0.5f,g_render_aspect*1.1f)==0.5f); // (pixel rounding)
    float aspect_was=g_render_aspect; uint32_t size_was[2]={g_render_size[0],g_render_size[1]};
    g_render_aspect=3.57778f, g_render_size[0]=426, g_render_size[1]=118; // (FSR Ultra Performance at 1280x720: 0.9% off)
    assert(camera_fovy(0.5f,426.0f/118.0f)!=0.5f && camera_fovy(0.5f,3.3f)==0.5f);
    g_render_aspect=aspect_was, g_render_size[0]=size_was[0], g_render_size[1]=size_was[1];
    assert(g_config.fps==60 && g_config.fxaa==1 && g_config.face_buttons==FACE_POSITION); // Boot snapshot is immutable.
    c.hp.quest[0] = c.hp.quest[1]; c.hp.quests = 1; // (monster HP is live: config_live_hp)
    assert(config_save(&c, error, sizeof error));
    assert(fabsf(config_audio_gain() - 0.25f) < 0.001f && !config_confirm_exit());
    assert(config_language() == 1);
    assert(!config_restart_required(&c));
    snprintf(c.save_location, sizeof c.save_location, "/tmp/mhgu-save"); // (SaveLocation restarts)
    assert(config_save(&c, error, sizeof error));
    assert(config_restart_required(&c));
    Config restored=c; restored.hp=initial.hp; // Reconstruct the loaded quest overrides, not compiled defaults.
    restored.hp.quests=2; restored.hp.quest[0].quest=101;
    for(int i=0;i<4;i++) restored.hp.quest[0].scale[i]=0.6f;
    restored.hp.quest[1]=c.hp.quest[0];
    assert(config_restart_required(&restored));
    assert(!strcmp(settings_text(1, "Language"), "Idioma"));
    assert(!strcmp(settings_text(0, "Language"), "Language"));
    assert(!strcmp(settings_text(2, "Language"), "语言"));
    assert(!strcmp(settings_text(2, "Full stick automatically runs"), "拉满摇杆自动跑步"));
    assert(!strcmp(settings_text(2, "D-pad visibility"), "十字键显示／隐藏"));
    assert(!strcmp(settings_text(1, "Base weapon"), "Arma base"));
    assert(!strcmp(settings_text(2, "Base weapon"), "基础武器"));
    assert(!strcmp(settings_text(2, "Base: %s"), "基础：%s"));
    assert(!strcmp(settings_text(2, "Selected preset %d/20: %s"), "已选择方案 %d/20：%s"));
    const char *preset_messages[] = {
        "Selected preset %d/20: %s", "Not initialized",
        "Tap any saved preset to use it in quests, regardless of weapon. Preset 16 uses traditional virtual buttons; presets 17-20 need a base weapon only for initialization. Outside quests, switch between Melee layout 2 and Ranged layout.",
        "Tap to use traditional virtual buttons in quests, regardless of weapon. No extra Save is needed.",
        "Choose a base weapon to initialize this reserved preset, then use it with any weapon.",
        "Tap to use this saved preset in quests, regardless of weapon. No extra Save is needed.",
        "Choose a base weapon to copy its current layout into this preset and use it immediately. Changing the base replaces this preset's saved layout; it does not limit which weapon can use it.",
        "Outside quests, switch between Melee layout 2 and Ranged layout. In quests, use the selected preset regardless of weapon.",
        "Edit the active layout during quests. Outside quests, edit 20 presets and two general layouts: Melee layout 2 and Ranged layout. Presets 1-15 start from individual weapons and Prowler; preset 16 uses traditional virtual buttons. Presets 17-20 copy a base weapon's layout. Save and use selects any preset for quests, regardless of weapon.",
        "Choose a base weapon to copy its layout; Save and use confirms.",
        "Save and use selects this preset for quests, regardless of weapon.",
    };
    for (size_t i = 0; i < sizeof preset_messages / sizeof *preset_messages; i++) {
        assert(!strcmp(settings_text(0, preset_messages[i]), preset_messages[i]));
        assert(strcmp(settings_text(1, preset_messages[i]), preset_messages[i]));
        assert(strcmp(settings_text(2, preset_messages[i]), preset_messages[i]));
    }
    assert(!strcmp(settings_text(1, "Duplicate quest ID."), "ID de misión repetido."));
    char *text = read_file(path);
    assert(strstr(text, "; Keep this comment\r\n"));
    assert(strstr(text, "; camera comment"));
    assert(strstr(text, "FutureOption = preserve-me"));
    assert(strstr(text, "Resolution = Desktop") && strstr(text, "RenderResolution = Auto"));
    // Unchanged values keep the player's spelling; changed numbers are written short.
    assert(strstr(text, "Mode = Borderless Window\r\n") && strstr(text, "AspectRatio = 21:9\r\n"));
    assert(strstr(text, "FOV = 1.2 ; camera comment") && strstr(text, "MouseSensitivity = 2.5\r\n"));
    assert(!strstr(text, "Quest101 ="));
    assert(strstr(text, "Quest102 = 1, 2, 3, 4"));
    assert(strstr(text, "FPS = 120") && strstr(text, "FrameRate = 120"));
    assert(strstr(text, "Volume = 25") && strstr(text, "ConfirmExit = Off"));
    assert(strstr(text, "Language = Spanish") && strstr(text, "ButtonIcons = PlayStation"));
    assert(strstr(text, "AutoR = Off"));
    assert(strstr(text, "FloatingStick = On"));
    assert(strstr(text, "PersistentLockOn = On"));
    // Invalid edits must leave both the file and the live audio setting intact.
    Config bad=c;bad.menu_confirm=3;assert(!config_save(&bad,error,sizeof error));
    bad=c;bad.menu_scale=49;assert(!config_save(&bad,error,sizeof error));
    bad.menu_scale=201;assert(!config_save(&bad,error,sizeof error));
    bad = c; bad.button_icons = 3;
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.language = 3;
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.touch_auto_r = 2;
    assert(!config_save(&bad, error, sizeof error) && !config_live_touch_auto_r());
    bad = c; bad.touch_floating = 2;
    assert(!config_save(&bad, error, sizeof error) && config_live_touch_floating());
    bad = c; bad.persistent_lock_on = 2;
    assert(!config_save(&bad, error, sizeof error) && config_live_persistent_lock_on());
    bad = c; bad.fov = NAN;
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.ldn_port = 0; assert(!config_save(&bad, error, sizeof error));
    bad = c; strcpy(bad.ldn_join, "host\nFPS=30"); assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.hp.quests = 2; bad.hp.quest[1] = bad.hp.quest[0];
    assert(!config_save(&bad, error, sizeof error));
    char *after = read_file(path); assert(!strcmp(text, after)); free(after);
    set_env("MHGU_CONFIG", "missing-settings-parent/settings.ini");
    bad = c; bad.volume = 90; bad.language = 0; bad.fps=30; bad.fov=2; bad.msaa=1; bad.vsync=1; bad.fxaa=1; bad.face_buttons=FACE_POSITION; bad.background_input=1; bad.mouse_sensitivity=9;
    assert(!config_save(&bad, error, sizeof error));
    assert(fabsf(config_audio_gain() - 0.25f) < 0.001f);
    assert(config_live_fps()==120 && config_live_msaa()==4 && !config_live_vsync() && !config_live_fxaa());
    assert(config_live_face_buttons()==FACE_LABEL && !config_live_background_input() && config_live_mouse_sensitivity()==2.5f);
    assert(fabsf(config_live_fov()-1.2f)<0.001f);
    assert(config_language() == 1); // Failed writes must not change the UI language.
    set_env("MHGU_CONFIG", path);
    set_env("MHGU_WINDOW", ""); set_env("MHGU_FOV", ""); set_env("MHGU_FRAMERATE", "");
    set_env("MHGU_UPSCALER", "FSR3");  // the A/B override, before it is cleared below
    g_config = initial; config_load();
    assert(g_config.upscaler_method == UPSCALER_FSR3);
    set_env("MHGU_UPSCALER", "");
    g_config = initial; config_load();
    Config loaded = config_editable();
    assert(loaded.language == 1 && config_language() == 1 && loaded.button_icons == 2);
    assert(!loaded.touch_auto_r && !config_live_touch_auto_r());
    assert(loaded.touch_floating && config_live_touch_floating());
    assert(loaded.persistent_lock_on && config_live_persistent_lock_on());
    assert(loaded.menu_scale == 170 && loaded.menu_confirm == MENU_CONFIRM_SOUTH);
    assert(config_live_menu_confirm() == MENU_CONFIRM_SOUTH);
    assert(loaded.fps == 120 && loaded.volume == 25 && loaded.hp.quests == 1);
    assert(loaded.hp.quest[0].quest == 102 && loaded.hp.quest[0].scale[3] == 4);
    assert(loaded.width == 0 && loaded.render_w == 0);
    assert(!loaded.confirm_exit && fabsf(loaded.fov - 1.2f) < 0.001f);
    assert(!config_restart_required(&loaded));
    assert(config_live_fps()==120 && config_live_msaa()==4 && config_live_face_buttons()==FACE_LABEL);
    assert(config_restart_key("RenderResolution") && !config_restart_key("FOV"));
    assert(!config_restart_key("MSAA") && !config_restart_key("VSync") && !config_restart_key("FaceButtons"));
    assert(!config_restart_key("AutoR"));
    assert(!config_restart_key("PersistentLockOn"));
    assert(!config_restart_key("FloatingStick"));
    assert(!config_restart_key("ShowDpad"));
    assert(config_restart_key("framerate") == config_restart_key("FPS") && !config_restart_key("NoSuchKey"));
    // The menu's help: the default ini's comments, wrapped lines joined, the default last (none when empty)
    char help[2048];
    assert(config_help("FPS", help, sizeof help) && !strcmp(help, "Framerate cap\nBetween 30 and 240\nDefault: 60"));
    assert(config_help("3Players", help, sizeof help) && !strncmp(help, "Playercount-specific HP multipliers", 35));
    assert(config_help("Server", help, sizeof help) && strstr(help, " and Search Hubs shows") && !strstr(help, "Default"));
    assert(config_help("Key", help, sizeof help) && !strncmp(help, "Matchmaking key:", 16));
    assert(config_help("DrawDistance", help, sizeof help) && strstr(help, "twice as far, 0.5 half") && strstr(help, "\nBetween 0"));
    assert(config_help("AutoR", help, sizeof help) && strstr(help, "when the game allows running") &&
           strstr(help, "1.60x the radius") && strstr(help, "With the weapon drawn it does not run") &&
           strstr(help, "Manual R, combos and a controller's R work as before") &&
           strstr(help, "Default: Off"));
    assert(!config_help("NoSuchKey", help, sizeof help));
    // A second save must not append duplicate sections or change resolved Auto settings.
    assert(config_save(&loaded, error, sizeof error));
    after = read_file(path); assert(!strcmp(text, after)); free(text); free(after);
    loaded.language = 0; loaded.button_icons = 1;
    assert(config_save(&loaded, error, sizeof error) && config_language() == 0);
    g_config = initial; config_load();
    assert(config_editable().language == 0 && config_language() == 0 && config_editable().button_icons == 1);
    bool waiting=true;
    assert(menu_release_buttons(0x41,0xf,&waiting)==0x40 && waiting);
    assert(menu_release_buttons(0x42,0xf,&waiting)==0x40 && waiting);
    assert(menu_release_buttons(0x40,0xf,&waiting)==0x40 && !waiting);
    assert(menu_release_buttons(0x42,0xf,&waiting)==0x42);
    int confirm, cancel;
    menu_confirm_buttons(MENU_CONFIRM_ORIGINAL,1,0,1,0,&confirm,&cancel);assert(confirm&&!cancel);
    menu_confirm_buttons(MENU_CONFIRM_SOUTH,1,0,0,1,&confirm,&cancel);assert(confirm&&!cancel);
    menu_confirm_buttons(MENU_CONFIRM_SOUTH,1,0,1,0,&confirm,&cancel);assert(!confirm&&cancel);
    menu_confirm_buttons(MENU_CONFIRM_EAST,0,1,0,1,&confirm,&cancel);assert(confirm&&!cancel);
    assert(menu_confirm_position(MENU_CONFIRM_SOUTH,1,0,0)==0);
    assert(menu_confirm_position(MENU_CONFIRM_SOUTH,1,0,1)==1);
    Config fsr_config=config_editable();
    assert(config_defaults().sync_small_monsters==1);
    assert(config_defaults().share_urgent==1);
    assert(config_defaults().share_deviant==1);
    assert(config_defaults().aniso==1);
    assert(config_defaults().backups_on==1 && config_defaults().save_backups==10);
    assert(config_defaults().second_display==0);
    assert(config_setting("ShareDeviantCredit") && config_setting("AnisotropicFiltering"));
    assert(config_setting("Backups") && config_setting("BackupsKept") && config_setting("BackupLocation"));
    assert(config_setting("MenuMouse") && config_setting("TitleBackExit") && config_setting("Device"));
    assert(config_defaults().shader_prewarm==1);
    assert(config_defaults().loading_indicator==1);
    assert(config_defaults().draw_distance==1.0f);
    assert(config_defaults().mute_in_background==0);
    assert(config_defaults().combo_window==COMBO_LENIENT);
    assert(config_defaults().fxaa_mode==FXAA_ORIGINAL);
    assert(config_defaults().touch_auto_r==0);
    assert(config_defaults().touch_floating==0);
    assert(config_defaults().voice_mode==VOICE_OFF && config_defaults().mic_volume==100);
    assert(config_defaults().voice_volume==70 && !config_defaults().noise_suppression);
    fsr_config.fsr=1;fsr_config.fsr_quality=FSR_BALANCED;
    fsr_config.fsr_sharpness=.65f;fsr_config.fsr_objmotion=0;fsr_config.fsr_reactive=.35f;fsr_config.fsr_animsurf=0;
    fsr_config.fsr_upscaler=FSR_UP_4;  // (FSR 4 is a setting again: runtime/nvn/vulkan/fsr4.c)
    fsr_config.msaa=8;fsr_config.fxaa=1;
    assert(config_save(&fsr_config,error,sizeof error));assert(config_restart_required(&fsr_config));
    text = read_file(path);
    assert(strstr(text, "Sharpness = 0.65\r\n") && strstr(text, "Reactive = 0.35\r\n") && strstr(text, "Upscaler = FSR4\r\n") &&
           strstr(text, "Method = SGSR2\r\n"));
    free(text);
    g_config=initial;config_load();Config fsr_saved=config_editable();
    assert(fsr_saved.fsr && fsr_saved.fsr_quality==FSR_BALANCED && fsr_saved.upscaler_method==UPSCALER_SGSR2);
    assert(config_restart_key("Method"));
    assert(fabsf(fsr_saved.fsr_sharpness-.65f)<.001f && fabsf(fsr_saved.fsr_reactive-.35f)<.001f);
    assert(!fsr_saved.fsr_objmotion && !fsr_saved.fsr_animsurf);
    assert(config_live_msaa()==1 && config_live_fxaa()==0);
    fsr_saved.volume=37;assert(config_save(&fsr_saved,error,sizeof error));
    assert(config_editable().msaa==8 && config_editable().fxaa==1);
    assert(config_live_msaa()==1 && config_live_fxaa()==0); // Saving cannot undo FSR's AA override.
    bad=fsr_saved;bad.fsr_quality=5;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_sharpness=NAN;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_reactive=1.1f;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_objmotion=2;assert(!config_save(&bad,error,sizeof error));
    fsr_saved.hp.quests=HP_QUESTS_MAX;
    for(int i=0;i<HP_QUESTS_MAX;i++){fsr_saved.hp.quest[i].quest=50000+i;for(int j=0;j<4;j++)fsr_saved.hp.quest[i].scale[j]=1;}
    for(int quality=FSR_NATIVE;quality<=FSR_ULTRA_PERFORMANCE;quality++){
        fsr_saved.fsr_quality=quality;assert(config_save(&fsr_saved,error,sizeof error));
        g_config=initial;config_load();assert(config_editable().fsr_quality==quality);
        assert(config_editable().hp.quests==HP_QUESTS_MAX && config_editable().hp.quest[255].quest==50255);
    }
    fsr_saved.fsr=0;assert(config_save(&fsr_saved,error,sizeof error));
    assert(config_live_msaa()==1 && config_live_fxaa()==0); // Remains active until restart.
    g_config=initial;config_load();assert(config_live_msaa()==8 && config_live_fxaa()==1);
    // [Keybinds]: SDL's key names, the mouse's, Comma for ','; up to two or None; the recomp's own keys refused
    Config keys = config_editable();
    assert(keys.binds[BIND_X][0] == KEY_MOUSE + SDL_BUTTON_LEFT && keys.binds[BIND_PLUS][1] == SDL_SCANCODE_KP_ENTER);
    assert(config_live_bind(BIND_MOVE_UP, 0) == SDL_SCANCODE_W && config_live_bind(BIND_A, 0) == KEY_MOUSE + SDL_BUTTON_RIGHT);
    const ConfigSetting *bind_b = config_bind_setting(BIND_B);
    assert(bind_b && !strcmp(bind_b->key, "B") && config_setting("leftstickclick") == config_bind_setting(BIND_LSTICK));
    char value[256];
    assert(config_parse(bind_b, " comma ,Mouse 5", &keys) && keys.binds[BIND_B][0] == SDL_SCANCODE_COMMA &&
           keys.binds[BIND_B][1] == KEY_MOUSE + SDL_BUTTON_X2);
    config_format(bind_b, &keys, value, sizeof value); assert(!strcmp(value, "Comma, Mouse 5"));
    {  // the wheel: a key of its own, on the item bar by default
        Config wheel = keys;
        assert(config_editable().binds[BIND_ITEM_LEFT][0] == KEY_WHEEL_UP && !config_editable().binds[BIND_ITEM_LEFT][1]);
        assert(config_editable().binds[BIND_ITEM_RIGHT][0] == KEY_WHEEL_DOWN);
        assert(config_editable().binds[BIND_Y][1] == KEY_MOUSE + SDL_BUTTON_MIDDLE);
        assert(config_setting("itemleft") == config_bind_setting(BIND_ITEM_LEFT));
        assert(config_parse(bind_b, "wheel down, Mouse 4", &wheel) && wheel.binds[BIND_B][0] == KEY_WHEEL_DOWN &&
               wheel.binds[BIND_B][1] == KEY_MOUSE + SDL_BUTTON_X1);
        config_format(bind_b, &wheel, value, sizeof value); assert(!strcmp(value, "Wheel Down, Mouse 4"));
    }
    Config parsed = keys;
    assert(!config_parse(bind_b, "F12", &keys) && !config_parse(bind_b, "Escape", &keys) && !config_parse(bind_b, ",", &keys));
    assert(!config_parse(bind_b, "A, B, C", &keys) && !config_parse(bind_b, "NoSuchKey", &keys));
    assert(!memcmp(keys.binds, parsed.binds, sizeof keys.binds));  // (a value it doesn't take leaves the keys alone)
    assert(config_parse(bind_b, "None", &keys) && !keys.binds[BIND_B][0] && !keys.binds[BIND_B][1]);
    config_format(bind_b, &keys, value, sizeof value); assert(!strcmp(value, "None"));
    keys.binds[BIND_B][0] = SDL_SCANCODE_F;
    assert(config_save(&keys, error, sizeof error) && config_live_bind(BIND_B, 0) == SDL_SCANCODE_F);
    // A mod's keys for a row (forge_input_setKeybind): over the settings' while set, the settings' kept; NULL: theirs again
    int mod_keys[BIND_KEYS] = {0};
    assert(!config_parse_keys("F12", mod_keys) && !config_parse_keys("A, B, C", mod_keys));
    assert(config_parse_keys("Left Ctrl, Q", mod_keys) && mod_keys[0] == SDL_SCANCODE_LCTRL && mod_keys[1] == SDL_SCANCODE_Q);
    config_format_keys(mod_keys, value, sizeof value); assert(!strcmp(value, "Left Ctrl, Q"));
    assert(!config_mod_bound(BIND_B));
    config_mod_bind(BIND_B, mod_keys);
    assert(config_mod_bound(BIND_B) && config_live_bind(BIND_B, 1) == SDL_SCANCODE_Q && config_player_bind(BIND_B, 0) == SDL_SCANCODE_F);
    config_mod_bind(BIND_B, NULL);
    assert(!config_mod_bound(BIND_B) && config_live_bind(BIND_B, 0) == SDL_SCANCODE_F);
    text = read_file(path);
    // (the section added to the file has the platform's line ends)
    assert((strstr(text, "\nB = F\r\n") || strstr(text, "\nB = F\n")) && strstr(text, "\nPlus = Return, Keypad Enter"));
    free(text);
    bad = keys; bad.binds[BIND_A][1] = SDL_SCANCODE_F1; assert(!config_save(&bad, error, sizeof error));
    bad = keys; bad.binds[BIND_A][1] = KEY_MOUSE + 9; assert(!config_save(&bad, error, sizeof error));
    g_config = initial; config_load();
    assert(config_editable().binds[BIND_B][0] == SDL_SCANCODE_F && !config_editable().binds[BIND_B][1]);
    assert(config_editable().binds[BIND_RSTICK][1] == SDL_SCANCODE_RALT);
    Config touch = config_editable();
    touch.touch_auto_r = 1;
    touch.touch_floating = 0;
    assert(config_save(&touch, error, sizeof error) && config_live_touch_auto_r());
    int dpad = config_live_touch_show(TB_DPAD);
    config_toggle_touch_dpad();
    assert(config_live_touch_show(TB_DPAD) == !dpad && config_editable().touch_show[TB_DPAD] == !dpad);
    touch = config_editable();
    assert(!config_restart_required(&touch));
    assert(config_save(&touch, error, sizeof error) && config_live_touch_show(TB_DPAD) == !dpad);
    g_config = initial; config_load();
    assert(config_editable().touch_auto_r && config_live_touch_auto_r());
    assert(!config_editable().touch_floating && !config_live_touch_floating());
    assert(config_editable().touch_show[TB_DPAD] == !dpad && config_live_touch_show(TB_DPAD) == !dpad);
    config_toggle_touch_dpad();
    assert(config_live_touch_show(TB_DPAD) == dpad && config_editable().touch_show[TB_DPAD] == dpad);
    // Existing HDR and network settings must survive saves containing the new touch options.
    Config preserved = config_editable();
    preserved.hdr = 1; preserved.hdr_format = HDR_FORMAT_HDR10; preserved.hdr_gamma = HDR_GAMMA_24;
    preserved.hdr_peak = 1200; preserved.hdr_game = 210; preserved.hdr_ui = 180;
    preserved.hdr_tonemap = HDR_TONEMAP_RENODRT; preserved.hdr_scene = 1;
    preserved.ldn_direct = 0;
    strcpy(preserved.ryu_servers, "127.0.0.1:30457,localhost:30458");
    preserved.ryu_host = 1; preserved.ryu_port = 30457; strcpy(preserved.ryu_password, "ryu-test");
    strcpy(preserved.room_server, "localhost:24873");
    preserved.room_host = 1; preserved.room_port = 24873;
    strcpy(preserved.room_name, "roundtrip-room"); strcpy(preserved.room_password, "room-test");
    assert(config_save(&preserved, error, sizeof error));
    assert(config_live_hdr() && config_live_hdr_format() == HDR_FORMAT_HDR10 && config_live_hdr_gamma() == HDR_GAMMA_24);
    assert(config_live_hdr_peak() == 1200 && config_live_hdr_game() == 210 && config_live_hdr_ui() == 180);
    assert(!config_live_ldn_direct());
    Config network = {0}; config_live_crossplay(&network);
    assert(network.ryu_host && network.ryu_port == 30457);
    assert(!strcmp(network.ryu_servers, preserved.ryu_servers) && !strcmp(network.ryu_password, "ryu-test"));
    assert(network.room_host && network.room_port == 24873 && !strcmp(network.room_server, "localhost:24873"));
    assert(!strcmp(network.room_name, "roundtrip-room") && !strcmp(network.room_password, "room-test"));
    g_config = initial; config_load();
    Config roundtrip = config_editable();
    assert(roundtrip.hdr && roundtrip.hdr_format == HDR_FORMAT_HDR10 && roundtrip.hdr_gamma == HDR_GAMMA_24);
    assert(roundtrip.hdr_peak == 1200 && roundtrip.hdr_game == 210 && roundtrip.hdr_ui == 180);
    assert(roundtrip.hdr_tonemap == HDR_TONEMAP_RENODRT && roundtrip.hdr_scene);
    assert(!roundtrip.ldn_direct && !config_live_ldn_direct());
    assert(roundtrip.ryu_host && roundtrip.ryu_port == 30457 && !strcmp(roundtrip.ryu_servers, preserved.ryu_servers));
    assert(!strcmp(roundtrip.ryu_password, "ryu-test") && roundtrip.room_host && roundtrip.room_port == 24873);
    assert(!strcmp(roundtrip.room_server, "localhost:24873") && !strcmp(roundtrip.room_name, "roundtrip-room"));
    assert(!strcmp(roundtrip.room_password, "room-test"));
    assert(roundtrip.touch_auto_r && !roundtrip.touch_floating && roundtrip.touch_show[TB_DPAD] == dpad);
    assert(!roundtrip.mouse_input && !config_live_mouse_input());
    // [Voice]: the defaults, then the values saved for runtime/voice.c's gain getters
    Config voice = config_editable();
    assert(voice.voice_mode == VOICE_OFF && voice.mic_volume == 100 && voice.voice_volume == 70 && !voice.noise_suppression);
    assert(config_voice_mode() == VOICE_OFF && !config_voice_noise());
    assert(fabsf(config_voice_mic_gain() - 1.0f) < 0.001f && fabsf(config_voice_play_gain() - 1.4f) < 0.001f);
    voice.voice_mode = VOICE_PTT; voice.mic_volume = 80; voice.voice_volume = 50; voice.noise_suppression = 1;
    assert(config_save(&voice, error, sizeof error));
    assert(config_voice_mode() == VOICE_PTT && config_voice_noise());
    assert(fabsf(config_voice_mic_gain() - 0.8f) < 0.001f && fabsf(config_voice_play_gain() - 1.0f) < 0.001f);
    text = read_file(path);
    assert(strstr(text, "VoiceChat = PushToTalk") && strstr(text, "MicVolume = 80"));
    assert(strstr(text, "VoiceVolume = 50") && strstr(text, "NoiseSuppression = On"));
    free(text);
    g_config = initial; config_load();
    Config voice_loaded = config_editable();
    assert(voice_loaded.voice_mode == VOICE_PTT && voice_loaded.mic_volume == 80);
    assert(voice_loaded.voice_volume == 50 && voice_loaded.noise_suppression == 1);
    assert(config_voice_mode() == VOICE_PTT && config_voice_noise());
    assert(fabsf(config_voice_mic_gain() - 0.8f) < 0.001f && fabsf(config_voice_play_gain() - 1.0f) < 0.001f);
    bad = voice_loaded; bad.voice_mode = 3;
    assert(!config_save(&bad, error, sizeof error) && config_voice_mode() == VOICE_PTT);
    bad = voice_loaded; bad.mic_volume = 101; assert(!config_save(&bad, error, sizeof error));
    bad = voice_loaded; bad.voice_volume = -1; assert(!config_save(&bad, error, sizeof error));
    bad = voice_loaded; bad.noise_suppression = 2;
    assert(!config_save(&bad, error, sizeof error) && config_voice_noise());
    universal_combo_roundtrip(path);
    companion_transaction(path);
    combo_text_bounds();
    auto_r_roundtrip(path);
    removed_motion_settings(path);
    remove(path);
    puts("PASS: INI round trip, Auto/Desktop, environment overrides, comments/unknown keys, duplicate aliases, quest removal, invalid input, atomic write failure, live volume and English/Spanish/Chinese, icons, hot settings, keybinds and restart classification.");
    return 0;
}
