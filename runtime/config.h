// Player settings: mhgurecomp.ini in the game folder (written with the defaults when it is missing).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { DISPLAY_WINDOWED, DISPLAY_FULLSCREEN, DISPLAY_BORDERLESS };
enum { FACE_POSITION, FACE_LABEL };
enum { COMBO_LENIENT, COMBO_STRICT };
enum { TOUCH_AUTO, TOUCH_ON, TOUCH_OFF };  // [Touch] Controls (runtime/touch.cpp)
// [Touch] MoveHUD: while the touch controls show, the native HUD moves out of the thumbs' way.
enum { HUD_OFF, HUD_ON };
enum { AUDIO_OUT_STEREO, AUDIO_OUT_51 };  // [Audio] Output (runtime/services/audio.c)
enum { BATTERY_OFF, BATTERY_WITH_FPS, BATTERY_ALONE };  // [Performance] ShowBattery
enum { MENU_CONFIRM_ORIGINAL, MENU_CONFIRM_SOUTH, MENU_CONFIRM_EAST };
enum { FXAA_ORIGINAL, FXAA_311 };  // [Anti-aliasing] FXAAMode (runtime/nvn/vulkan/exec.c)
enum { VOICE_OFF, VOICE_ALWAYS, VOICE_PTT };  // [Voice] VoiceChat: PTT holds the voice key to speak (runtime/voice.c)

// [Keybinds]: the keyboard and mouse controls (runtime/host_input.c), in the file's order. Each takes up to two keys
// or mouse buttons: an SDL scancode, KEY_MOUSE + SDL_BUTTON_*, or the wheel's KEY_WHEEL_UP / KEY_WHEEL_DOWN (0: none).
// BIND_ITEM_LEFT / RIGHT turn the item bar directly (runtime/hle/itembar.c), not a Switch button.
enum {
    BIND_MOVE_UP, BIND_MOVE_DOWN, BIND_MOVE_LEFT, BIND_MOVE_RIGHT, BIND_WALK,
    BIND_A, BIND_B, BIND_X, BIND_Y, BIND_L, BIND_R, BIND_ZL, BIND_ZR, BIND_PLUS, BIND_MINUS,
    BIND_DPAD_UP, BIND_DPAD_DOWN, BIND_DPAD_LEFT, BIND_DPAD_RIGHT, BIND_LSTICK, BIND_RSTICK,
    BIND_ITEM_LEFT, BIND_ITEM_RIGHT, BINDS
};
#define BIND_KEYS 2
#define KEY_MOUSE 0x1000
#define KEY_WHEEL_UP (KEY_MOUSE + 0x10)
#define KEY_WHEEL_DOWN (KEY_MOUSE + 0x11)

// [Monster HP]: factors on the HP multiplier of Hub-type quests' large monsters
#define HP_QUESTS_MAX 256
#define HP_SCALE_MIN 0.5f
#define HP_SCALE_MAX 10.0f
#define HP_VILLAGE_MIN 1.0f  // [Village Quests] HubHP: never below the Village quest's own HP
// v clamped to lo..HP_SCALE_MAX (a value saved by an older version, or a hub host's); NaN gives lo
static inline float hp_clamp(float v, float lo) { return v >= lo ? (v <= HP_SCALE_MAX ? v : HP_SCALE_MAX) : lo; }
// The game's buttons, for showing each on the screen or not ([Touch] Show*: runtime/touch.cpp)
enum { TB_ATTACKS, TB_DODGE, TB_GUARD, TB_SHEATHE, TB_PLUS, TB_MINUS, TB_DPAD, TB_L, TB_ZL, TB_ZR, TB_L3, TB_R3, TB_STICK,
       TB_RANGED, TB_FIRE, TB_SECOND, TB_AIM, TB_RSPECIAL, TB_AMMO, TB_ITEM_ARROWS, TB_MENU_ZL, TB_MENU_ZR, TB_COUNT };
#define TOUCH_SHOW_DEFAULT {1, 1, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0}
#define TOUCH_COMBOS 6
#define SIMPLE_TOUCH_MODES 4  // [Touch] SimpleHeavy/Light/Bow/ProwlerRanged; Xth 0.2.5 adaptive ranged layouts
#define TOUCH_COMBO_NAME_MAX 64
#define TOUCH_WEAPON_LAYOUTS 15
#define TOUCH_LEGACY_LAYOUTS 4
#define TOUCH_UNIVERSAL_PROFILE (TOUCH_WEAPON_LAYOUTS + TOUCH_LEGACY_LAYOUTS)
#define TOUCH_LAYOUT_PROFILES (TOUCH_UNIVERSAL_PROFILE + 1)
// a controller's buttons a combined button can be on (the less used ones)
enum { PADB_NONE, PADB_L3, PADB_R3, PADB_MINUS, PADB_GUIDE, PADB_MISC, PADB_PADDLE1, PADB_PADDLE2, PADB_PADDLE3, PADB_PADDLE4,
       PADB_TOUCHPAD, PADB_COUNT };
typedef struct {
    float scale[4];  // by the number of hunters (index: hunters - 1)
    float village;   // Village quests posted in the Hub / Pub: this first, then scale ([Village Quests] HubHP)
    int quests;
    struct { uint32_t quest; float scale[4]; } quest[HP_QUESTS_MAX];  // per quest, in place of scale
} HpScale;

typedef struct {
    int display_mode;         // DISPLAY_*
    int width, height;        // screen / window size (Fullscreen: the monitor mode)
    int render_w, render_h;   // the game's 3D resolution (16:9)
    int fps;                  // frame rate cap: 30..240
    int vsync;                // 1: present without tearing (mailbox / FIFO, at most the refresh rate), 0: immediate
    int msaa;                 // samples of the 3D scene: 1 (off), 2, 4, 8
    int fxaa;                 // the game's own FXAA pass: 1 on, 0 off
    int face_buttons;         // FACE_*: controller face buttons by position (the Switch layout) or by their labels
    int stick_deadzone[2];    // [Controls] Left/RightStickDeadzone: the tilt (percent) a controller's stick starts at
                              // (runtime/host_input.c); 39 is the game's own
    int camera_key_speed;     // [Controls] CameraKeySpeed: degrees a second the CameraLeft / Right / Up / Down actions turn
                              // the hunt camera (runtime/hle/mousecam.c)
    int stick_camera_smoothing;  // [Controls] StickCameraSmoothing: 1 the game eases the hunt camera after a stick turn,
                                 // 0 the turn goes to the camera's eased angles too (runtime/hle/mousecam.c)
    int ldn_port;             // local play: the port a hosted hub listens on (TCP; UDP for LAN search)
    char ldn_join[256];       // local play: hosts to search besides the LAN (host[:port], comma separated)
    int sync_small_monsters;  // multiplayer: small monsters synced like large ones (runtime/net/emsync.c)
    int lag_compensation;     // multiplayer: melee and bow/bowgun hits count as the hunter saw them (runtime/net/hitsync.c)
    int bonus_content;        // free downloads copied from a donor save into saves without any (runtime/services/bonus.c)
    int village_in_hub;       // L / R at the Hub's / Pub's quest counter switch to Village quests (runtime/hle/villagehub.c)
    int quest_hold_send;      // [Quest Rewards] HoldASend: A held on the Reward Box sends the items one after another (runtime/hle/rewardbox.c)
    int share_urgent;         // an unlocked Urgent quest someone else posted counts when cleared (runtime/hle/urgentcredit.c)
    int share_deviant;        // the same for an unlocked Deviant (Special Permit) quest (runtime/hle/urgentcredit.c)
    HpScale hp;               // large monster HP in Hub-type quests (runtime/hle/hpscale.c)
    float mouse_sensitivity;  // mouse look: times the hunt camera's angle per count (runtime/hle/mousecam.c), and
                              // the speed for full right stick tilt elsewhere is divided by it (runtime/host_input.c)
    float mouse_sensitivity_y;  // [Mouse] MouseSensitivityY: times the vertical angle per count, on top of the above
    int mouse_invert_y;       // [Mouse] MouseInvertY: up / down turned round, on top of the game's own invert option
    float mouse_smoothing;    // [Mouse] MouseSmoothing: 0 none, towards 1 the turn trails the mouse (hunt camera only)
    int mouse_capture;        // [Mouse] MouseCapture: MOUSE_CAPTURE_*
    int menu_mouse;           // [Mouse] MenuMouse: the mouse points at the game's menus (hle/menuptr.c) and its buttons
                              // confirm / back out in menus and towns (actions.c act_default_binding); 0: as before 0.17,
                              // the mouse is the camera / right stick only and its buttons are the [Keybinds]
    int mouse_input;          // [Mouse] MouseInput: 0: the game takes nothing from the mouse (or a touch screen's taps,
                              // which come as a mouse): no camera, no clicks, no menu pointer (Forge's menu still has it)
    float aspect_ratio;       // the picture's shape (width / height), 0: the window's; never below 16:10 (config.c)
    float fov;                // 3D camera field of view factor (1: the game's)
    int ui_anchor;            // where the HUD goes on a picture wider than 16:9: UI_*
    int background_input;     // the controller keeps working while the window is in the background (runtime/ui.c)
    int volume;               // host master volume, 0..100; independent of the game's music / SFX settings
    int button_icons;         // 0: Xbox, 1: Switch, 2: PlayStation (visual guides only)
    int language;             // 0: English, 1: Spanish (host menu only)
    int menu_scale;           // host UI text/layout scale, 50..200 percent
    int menu_confirm;         // independent confirmation policy for the host settings menu
    int confirm_exit;         // ask before closing the application
    int fsr;                  // [Upscaler] FSR 3.1: 1 on (runtime/nvn/vulkan/fsr.c), 0 off
    int fsr_quality;          // FSR_*: the render scale
    float fsr_sharpness;      // FSR's RCAS sharpening, 0..1
    int fsr_objmotion;        // FSR: motion vectors of moving objects (characters, monsters): 1 on, 0 camera only
    float fsr_reactive;       // FSR: reactive mask strength on the game's moving-object mask, 0 (off) .. 1
    int fsr_animsurf;         // FSR: surfaces animated through their texture (banners, water): 1 detected, 0 off
    int fsr_upscaler;         // [Upscaler] Upscaler: FSR_UP_3 (FSR 3.1) or FSR_UP_4 (FSR 4, runtime/nvn/vulkan/fsr4.c)
    int updates;              // [Application] Updates: UPDATES_*, read by the updater (updater/updater.c), not the game
    int shader_prewarm;       // [Performance] ShaderPrewarm: translate the game's shaders at start-up (nvn/vulkan/exec.c)
    int loading_indicator;    // [Performance] LoadingIndicator: the start-up's "Loading" corner (overlay.cpp); ini only
    float stats_x, stats_y;   // [Performance] StatsX / StatsY: where the frame rate plate sits, 0..1 of the screen
    float draw_distance;      // [Graphics] DrawDistance: town NPCs' fade distance factor, 0 no limit (config.c npc_fade_dist2)
    int aniso;                // [Graphics] AnisotropicFiltering: 1 (off: the game's own), 2, 4, 8, 16: at least that much on
                              // the game's mipmapped textures (nvn/vulkan/textures.c vk_sampler)
    int mute_in_background;   // [Audio] MuteInBackground: no sound while the window is not focused (config_audio_gain)
    int audio_output;         // [Audio] Output: AUDIO_OUT_*, the game's 5.1 mix folded to stereo or played as it is
    char audio_device[256];   // [Audio] Device: the playback device's name as SDL gives it; "" (or "Default") the system's
                              // default, followed when it changes (runtime/services/audio.c)
    int voice_mode;           // [Voice] VoiceChat: VOICE_*, talking to the other hunters (runtime/voice.c)
    int mic_volume;           // [Voice] MicVolume: your microphone's gain, 0..100 (config_voice_mic_gain)
    int voice_volume;         // [Voice] VoiceVolume: the other hunters' voices, 0..100 (config_voice_play_gain: twice this)
    int noise_suppression;    // [Voice] NoiseSuppression: filter the microphone's signal (config_voice_noise)
    int combo_window;         // [Controls] ComboInputWindow: COMBO_*, how long a press waits for a second button
    char ldn_server[256];     // [Multiplayer] Server: hub server for internet hubs (host[:port]); "" the default, "Off" none
    char ldn_key[64];         // [Multiplayer] Key: matchmaking key, hubs seen only by players with the same; "" public
    int ldn_direct;           // [Multiplayer] Direct: in an internet hub, game packets go straight between the players when
                              // their routers let them (hole punching; they see each other's IP address), else through the server
    int ldn_friend_requests;  // [Multiplayer] FriendRequests: get friend requests and share the friend code in hubs (net/ldn.c)
    int ldn_friend_online_notices;  // [Multiplayer] FriendOnlineNotices: a notice when a friend comes online (net/ldn.c)
    int ldn_friend_hub_notices;     // [Multiplayer] FriendHubNotices: a notice when a friend opens a hub (net/ldn.c)
    char ryu_servers[256];    // [Multiplayer] RyuServers: RyuLdn servers (host[:port], comma separated)
    int ryu_host;             // [Multiplayer] RyuHost: run the RyuLdn server in this process when hosting
    int ryu_port;             // [Multiplayer] RyuPort: the embedded server's TCP port
    char ryu_password[64];    // [Multiplayer] RyuPassword: the lobby's passphrase (empty: public)
    char room_server[256];    // [Multiplayer] RoomServer: suyu room server (host[:port]); empty: none
    int room_host;            // [Multiplayer] RoomHost: run the room server in this process when hosting
    int room_port;            // [Multiplayer] RoomPort: the embedded room server's port
    char room_name[64];       // [Multiplayer] RoomName: the room's name
    char room_password[64];   // [Multiplayer] RoomPassword: the room's password (empty: open)
    char chat_key[32];        // [Controls] ChatKey: the key that opens a line of chat (runtime/hle/chat.c), by SDL's
    char pause_key[32];       // [Controls] PauseKey: Pause/Suspend's key (runtime/pause.h), by SDL's name; "" none
                              // name for it ("/", "Y"...); "" none
    int fxaa_mode;            // [Anti-aliasing] FXAAMode: FXAA_*, which FXAA draws while FXAA is on
    int smooth_gradients;     // [Graphics] SmoothGradients: the game's RGBA8 render targets as RGBA16 (nvn/vulkan/textures.c)
    int fix_kerning;          // [Graphics] FixKerning: UI text at exact places, even margins, kerning (hle/textlayout.c)
    int fix_walk_cycle;       // [Graphics] FixWalkCycle: the village walk's root motion evened out as it loads (hle/walkcycle.c)
    int bold_text;            // [Graphics] BoldText: UI letters stretched by the texture inset, as the game draws them
                              // (default on on Android, off elsewhere)
    int compat_mode;          // [Graphics] CompatibilityMode: optional GPU features left off for drivers that crash on
                              // them (nvn/vulkan/device.c vk_compat; restart)
    int no_write_watch;       // [Graphics] NoWriteWatch: no page write tracking: the renderer hashes texture and buffer
                              // contents instead of trusting a dirty-page list (platform/ohos.c; restart). On on
                              // HarmonyOS: with the tracking on, a movie's frames fault every 16 KB and the process
                              // died there silently twice (docs/upstream-sync-0.22.0.zh.md section 12)
    int hdr;                  // [HDR] HDR: HDR10 / scRGB output on an HDR display (nvn/vulkan/hdr.c), 0 SDR
    float hdr_peak;           // [HDR] PeakBrightness: the display's peak, nits
    float hdr_game;           // [HDR] GameBrightness: the 3D picture's white (SDR 100%), nits
    float hdr_ui;             // [HDR] UIBrightness: HUD, menus, text and the settings menu, nits
    int hdr_tonemap;          // [HDR] ToneMapper: HDR_TONEMAP_*
    int hdr_gamma;            // [HDR] GammaCorrection: HDR_GAMMA_* (as RenoDX: Off, 2.2, BT.1886 = 2.4)
    float hdr_exposure;       // [HDR] Exposure: 0 .. 2, 1 = the game's
    float hdr_highlights;     // [HDR] Highlights, Shadows, Contrast, Saturation, HighlightSaturation: 0 .. 100, 50 = the
    float hdr_shadows;        //       game's (RenoDX's colour grading sliders)
    float hdr_contrast;
    float hdr_saturation;
    float hdr_highlight_saturation;
    float hdr_flare;          // [HDR] Flare: 0 .. 100, 0 = none
    float hdr_bloom;          // [HDR] Bloom: the game's bloom strength, 0 .. 100 %
    int hdr_scene;            // [HDR] UnclampedScene: the render-size scene targets as RGBA16F too (not only the post chain)
    int hdr_format;           // [HDR] HDRFormat: HDR_FORMAT_*, the window image's format (ini only)
    int hdr_analysis;         // [HDR] Analysis: the HDR analysis overlay (nvn/vulkan/hdr.c, overlay.cpp)
    int binds[BINDS][BIND_KEYS];  // [Keybinds]: BIND_* -> its keys (an SDL scancode or KEY_MOUSE + button; 0 none)
    int menu_theme;           // [Application] Theme: THEME_*, the settings menu's colours (runtime/settings_panel.cpp)
    int discord;              // [Discord] RichPresence: what you play, on your Discord profile (runtime/net/discord.c)
    int discord_hunter;       // [Discord] ShowHunter: your hunter's name and HR there too (runtime/hle/presence.c)
    int fill_screen;          // [Display] FillScreen: movies and menu backdrops cover a wider screen (nvn/vulkan/exec.c)
    int touch_controls;       // [Touch] Controls: TOUCH_*, the controls on the screen (runtime/touch.cpp)
    int touch_hud;            // [Touch] MoveHUD: HUD_*: native HUD moved for touch (nvn/vulkan/exec.c)
    int simple_touch_enabled[SIMPLE_TOUCH_MODES];   // [Touch] SimpleHeavy/Light/Bow/ProwlerRanged:简易触控开关
    int simple_touch_delay[SIMPLE_TOUCH_MODES];     // [Touch] Simple*Delay: 手势触发延迟，默认 30
    int simple_touch_distance[SIMPLE_TOUCH_MODES];  // [Touch] Simple*Distance: 滑动距离阈值，默认 2
    int touch_combo_simultaneous;                   // [Touch] ComboSimultaneous: 1 同时按下，0 有序组合
    int touch_auto_r;         // [Touch] AutoR: full movement-stick travel requests running only; default Off
    int touch_floating;       // [Touch] FloatingStick: start the left stick at the finger's landing point
    float touch_camera;       // [Touch] CameraSpeed: the camera's turn for a drag (1: about 90 degrees a screen height)
    float touch_opacity;      // [Touch] Opacity: of the controls, 0.2 .. 1
    int render_scale;         // [Display] RenderScale: RenderResolution Auto's 3D size, percent of the screen's (25..100)
    int hud_size;             // [Display] HUDSize: the whole hunt HUD's size, percent (60..100; 100 leaves it as it is)
    int touch_vibration;      // [Touch] Vibration: a short tick when a touch control is pressed (runtime/haptics.c)
    int phone_rumble;         // [Controls] PhoneRumble: the game's rumble on the phone's vibrator too (runtime/haptics.c)
    int show_stats;           // [Performance] ShowStats: the frame rate and the phone's temperature on screen (perfstats)
    int pause_background;     // [Application] PauseInBackground: the game stops while the app is in the background
    int low_end;              // [Performance] LowEnd: 0 off, 1 a weak GPU's frame, 2 Toaster (LOW_END_TOASTER: all of it and more)
    int lock_on;              // [Controls] LockOn: the camera stays on the monster, and with it a bow's or gun's shots (touch.cpp)
    int persistent_lock_on;   // [Controls] PersistentLockOn: keep the lock until cancelled, including tracking while aiming
    // (every field's default is in config.c's CONFIG_DEFAULT_VALUES, by position: a new field needs one there)
    int shadows;              // [Performance] Shadows: 0 none drawn (nvn/vulkan/exec.c shadow_skipped)
    int draw_grass;           // [Performance] GrassOn: 0 the scenery grass draw is skipped (hle/grass.c)
    int upscale_filter;       // [Graphics] UpscaleFilter: 0 Smooth (linear), 1 Sharp (nearest) when the picture is scaled
    int effects;              // [Performance] Effects: 0 the game's particles are not drawn (hle/effects.c)
    int full_textures;        // [Graphics] FullTextures: on a phone under 5 GB, keep the 3D textures' largest level anyway
                              // (nvn/vulkan/textures.c; at the player's risk: the app may be closed for memory)
    int adreno_fix;           // [Performance] AdrenoFix: 0 Auto, 1 Off (nvn/vulkan/device.c msaa_floor)
    int bloom;                // [Performance] Bloom: 0 the bloom and depth of field chain is left out (nvn/vulkan/exec.c lowend_skipped)
    int reverb;               // [Audio] Reverb: 0 the game's reverb effects let the sound through dry (services/audio.c)
    int touch_show[TB_COUNT]; // [Touch] Show*: which of the game's buttons are on the screen in a hunt (runtime/touch.cpp)
    char touch_combo[TOUCH_COMBOS][32];  // [Touch] Combo1..: the game's buttons one screen button presses together
                                         // ("A+X"; config_combo_mask); "" none
    int touch_combo_pad[TOUCH_COMBOS];   // [Touch] Combo1Pad..: PADB_*, a controller's button that does the same
    char touch_combo_name[TOUCH_COMBOS][TOUCH_COMBO_NAME_MAX];  // [Touch] Combo1Name..: empty uses the button names
    char touch_weapon_combo[TOUCH_LAYOUT_PROFILES][TOUCH_COMBOS][32];
    int touch_weapon_combo_pad[TOUCH_LAYOUT_PROFILES][TOUCH_COMBOS];
    int show_fps;             // [Performance] ShowFPS: the frame rate in a box on the screen (runtime/overlay.cpp)
    int menu_chord;           // [Controls] MenuChord: Plus + Minus together open the settings menu (runtime/host_input.c)
    int title_back_exit;      // [Controls] TitleBackExit: B on the title screen's Main Menu asks to quit (runtime/hle/title_exit.c)
    int kbm_prompts;          // [Controls] KeyboardPrompts: the game's button glyphs show keys and mouse buttons (hle/prompts.c)
    int prompt_icons;         // [Controls] PromptIcons: 0 Switch, 1 Xbox, 2 PlayStation (in-game prompts, hle/prompts.c)
    int show_battery;         // [Performance] ShowBattery: BATTERY_*, the battery's charge beside the frame rate or alone
    char save_location[256];  // [Application] SaveLocation (PC): a folder holding save_0/, "" Saves/ in the user folder
    int backups_on;           // [Save Backups] Backups: a copy of the save at each save (services/fs.c)
    int save_backups;         // [Save Backups] BackupsKept: how many of those copies are kept, 1-100
    char backup_location[256]; // [Save Backups] BackupLocation (PC): the folder the backups go in, "" <save folder>/backups
                              // (%APPDATA%\Saves, ~/.local/share/Saves: save_layout.c)
    char save_dir[256];       // [Android] SaveFolder: a folder holding save_0/, "" Saves/ in the files folder (save_layout.c)
    char game_dir[256];       // [Android] GameFolder: the folder holding exefs/ and romfs/, "" the app's own (main.c)
    // (MHGU_DUAL_SCREEN: MHXX's bottom screen on a second display; nvn/vulkan/bottom_hud.c, second_display*.c)
    int second_display;       // [Dual Screen] SecondDisplay: on when the device has a second display to show it on
    char bottom_panels[256];  // [Dual Screen] Panels: the bottom screen's panels and their cells (bottom_hud.c)
    int bottom_background;    // [Dual Screen] Background: BOTTOM_BG_*, under the panels
    char bottom_wallpaper[64]; // [Dual Screen] Wallpaper: a BMP in the wallpapers folder, "" each in turn
} Config;
#ifndef MHGU_NULL_BACKEND
#define MHGU_DUAL_SCREEN 1
#endif
enum { BOTTOM_BG_WALLPAPER, BOTTOM_BG_DARK, BOTTOM_BG_BLACK };
#define BOTTOM_PANELS_DEFAULT "itembar@0,0 map@0,1 arts3v@2,0"  // (MHXX's quest screen: item, map below, Hunter Arts right)
uint32_t config_combo_mask(const char *text);  // "A+X" -> the BTN_* bits, 0 if there is nothing or anything else in it
void config_combo_text(uint32_t mask, char *out, size_t size);  // and back
// The hub server used when ini Server is empty (runtime/net/ldn.c, crates/mhgu-hub): the project's public one (an Oracle
// Cloud VM). "" = no default: no internet hubs unless the player names a server.
#define LDN_DEFAULT_SERVER "114.66.25.224:39510"
#define LOW_END_SCALE 40  // what the menu's Low-end mode sets: RenderScale, FPS
#define LOW_END_FPS 30
#define LOW_END_TOASTER 2   // LowEnd = Toaster: everything for speed and the battery (config.c, textures.c, the menu)
#define TOASTER_SCALE 25    // what the menu's Toaster sets: RenderScale (and LOW_END_FPS)
#define TOASTER_HUD_LINES 540  // Toaster: the HUD's picture at most this tall (config.c, fsr.c's output)
#define LOW_END_BRICK 3     // LowEnd = Brick: the weakest phones and the battery above all (15%, 30 FPS, 360 lines)
#define BRICK_SCALE 15      // what the menu's Brick sets: RenderScale (and LOW_END_FPS)
#define BRICK_HUD_LINES 360 // Brick: the HUD's picture at most this tall (config.c, fsr.c's output)
enum { UPDATES_ASK, UPDATES_AUTO, UPDATES_OFF };
enum { HDR_GAMMA_OFF, HDR_GAMMA_22, HDR_GAMMA_24 };
enum { HDR_TONEMAP_VANILLA, HDR_TONEMAP_NONE, HDR_TONEMAP_RENODRT };
enum { HDR_FORMAT_AUTO, HDR_FORMAT_HDR10, HDR_FORMAT_SCRGB };
enum { THEME_GOLD, THEME_BLUE, THEME_HUNTER };  // [Application] Theme
enum { UI_CENTER = 1, UI_21_9, UI_32_9, UI_EDGES };  // the middle 16:9, 21:9, 32:9, the picture's sides
enum { FSR_UP_3, FSR_UP_4 };  // [Upscaler] Upscaler
enum { FSR_NATIVE, FSR_QUALITY, FSR_BALANCED, FSR_PERFORMANCE, FSR_ULTRA_PERFORMANCE };  // output / render: 1, 1.5, 1.7, 2, 3

extern Config g_config;
extern uint32_t g_render_size[2];  // read by the game code (tools/gen.py PATCHES: its docked render size)
extern uint32_t g_render_host[2];  // the 3D picture's real size: g_render_size, or larger with resolution scaling
extern float g_rscale[2];          // resolution scaling: g_render_host / g_render_size (1: off). The game renders at
                                   // g_render_size, the renderer its screen-sized targets this much larger (textures.c)
extern float g_render_aspect;      // the picture's shape, 16:10 or wider: the 3D cameras' aspect (tools/gen.py PATCHES)
extern float g_fov_scale;          // boot diagnostic value; camera_fovy reads config_live_fov()
extern uint32_t g_ui_size[2];      // the game's 2D canvas size (tools/gen.py PATCHES: 0xdbcd48, 0xdbcd54)
extern float g_ui_anchor_aspect;   // the HUD's width / height, 16:9 .. g_render_aspect (nvn/vulkan/exec.c)
extern uint32_t g_fsr_output[2];   // FSR on: the size it upscales to (what g_render_size would be without it), else 0
extern float g_fsr_lod_bias;       // FSR on: texture LOD bias for the lower render size, log2(render / output); else 0
extern const char *g_fsr4_fallback;  // Upscaler = FSR4 but FSR 3.1 runs: why, for the settings panel (nvn/vulkan/fsr4.c); else NULL
float camera_fovy(float fovy, float aspect);  // a 3D camera's vertical field of view for its aspect (gen.py PATCHES)
float camera_aspect(float aspect);            // a 3D camera's aspect: the screen's, a preview's 16:9 shape (gen.py PATCHES)
extern volatile float g_preview_box_aspect[4];  // model preview boxes drawn lately: shape (render pixels), when; and when
extern volatile uint64_t g_preview_box_present[4], g_preview_cam_present;  // a camera got its 16:9 shape (camera_aspect)

void config_load(void);  // before the window and the guest start
void config_path(char *buf, size_t size);  // the settings file (MHGU_CONFIG, else mhgurecomp.ini)

// The settings of the file, one row each (config.c g_settings): what reads, writes and checks them, and what the
// settings menu (settings_panel.cpp) marks as needing a restart. Quest<number> entries ([Monster HP]) are apart: hp.quest.
enum { SET_BOOL, SET_INT, SET_FLOAT, SET_FACTOR, SET_CHOICE, SET_SIZE, SET_ASPECT, SET_TEXT, SET_KEYS };
typedef struct {
    const char *section, *key;  // [section] and key; "FPS|FrameRate": other spellings of the key it reads too
    int kind;                   // SET_*
    size_t field, field2;       // offsetof(Config, ...): the value (SET_SIZE: width; field2 its height)
    float min, max;             // SET_INT, SET_FLOAT, SET_FACTOR: the range
    // SET_CHOICE: the values as the file writes them, ',' between them, each with other spellings it reads after '|'
    // ('*' at the end: anything starting so); SET_SIZE: the spelling of 0x0 ("Desktop|Auto")
    const char *choices;
    const int *values;          // SET_CHOICE: each choice's value (NULL: 0, 1, 2...)
    bool restart;               // takes effect at the next start, not at once
    const char *error;          // config_validate's message for a bad value (English: settings_locale.h translates)
} ConfigSetting;
extern const ConfigSetting g_settings[];
extern const int g_nsettings;
const ConfigSetting *config_setting(const char *key);  // by key or another spelling of it; NULL: none
bool config_parse(const ConfigSetting *s, const char *value, Config *c);  // a value as the file has it into *c
void config_format(const ConfigSetting *s, const Config *c, char *buf, size_t size);  // as the file writes it
bool config_valid(const ConfigSetting *s, const Config *c);
bool config_equal(const ConfigSetting *s, const Config *a, const Config *b);
bool config_restart_key(const char *key);  // the setting takes effect at the next start
bool config_range(const char *key, float *min, float *max);  // a number setting's range
bool config_help(const char *key, char *buf, size_t size);  // what the default ini's comments say of it (the menu's help)
// [Keybinds]: a key's or mouse button's name as the file writes it and the menu shows it (SDL's, "Mouse Left"...;
// "" for one that has none), and the code a name is for (0: none of them)
const char *config_key_name(int code);
int config_key_code(const char *name);
bool config_parse_keys(const char *value, int keys[BIND_KEYS]);  // a [Keybinds] value as the file has it ("" or None: no keys)
void config_format_keys(const int keys[BIND_KEYS], char *buf, size_t size);  // as the file writes it
const ConfigSetting *config_bind_setting(int bind);  // the [Keybinds] row of BIND_*

// File values, before environment overrides and automatic resolution are resolved.
void config_store_loaded(const Config *config);
Config config_editable(void);
Config config_defaults(void);
bool config_save(const Config *config, char *error, size_t error_size);
// UI/game thread only, like config_save. Commit a staged layout with its settings;
// a failed commit restores the old layout, retaining .previous if recovery fails.
bool config_save_with_companion(const Config *config, const char *staged, const char *path,
                                char *error, size_t error_size);
bool config_validate(const Config *config, char *error, size_t error_size);
// Immutable boot settings stay in g_config. These getters are atomic live values.
void config_runtime_init(const Config *effective); // After environment/Auto resolution at startup.
float config_live_fps(void);
void config_set_live_fps(float fps);
float config_live_fov(void);
float config_live_mouse_sensitivity(void);
float config_live_mouse_sensitivity_y(void);
int config_live_mouse_invert_y(void);
float config_live_mouse_smoothing(void);
int config_live_mouse_capture(void);
int config_live_menu_mouse(void);  // [Mouse] MenuMouse (any thread)
int config_live_mouse_input(void);  // [Mouse] MouseInput (any thread)
enum { MOUSE_CAPTURE_CLICK, MOUSE_CAPTURE_HUNT };  // a click in the window captures the mouse; or a hunt does as well
float config_live_draw_distance(void);
int config_live_fxaa(void);
int config_live_msaa(void);
int config_live_vsync(void);
int config_live_face_buttons(void);
int config_live_camera_key_speed(void);     // [Controls] CameraKeySpeed (degrees a second)
int config_live_stick_camera_smoothing(void);  // [Controls] StickCameraSmoothing
int config_live_stick_deadzone(int stick);  // [Controls] Left/RightStickDeadzone (0 left, 1 right; percent)
int config_live_kbm_prompts(void);  // [Controls] KeyboardPrompts (any thread)
int config_live_prompt_icons(void);  // [Controls] PromptIcons (any thread)
int config_live_menu_confirm(void);
int config_live_background_input(void);
// [Dual Screen]: is there a display for the bottom screen (the backend tells, nvn/vulkan/second_display*.c; the settings
// menu greys the row out without one), and SecondDisplay / its options changed in g_config (the settings menu's Save):
// the UI thread applies it at its next turn (second_display_tick). Any thread.
int config_second_display_available(void);
void config_set_second_display_available(int yes);
void config_second_display_request(void);
int config_second_display_take_request(void);  // (1 once per request)
int config_live_combo_window(void);
int config_live_chat_key(void);  // [Controls] ChatKey as an SDL scancode (0: none)
int config_live_pause_key(void);  // [Controls] PauseKey as an SDL scancode (0: none)
int config_live_bind(int bind, int slot);  // [Keybinds]: one of BIND_*'s keys (Config.binds, or a mod's for now)
// A mod's keys for BIND_* for now (runtime/forge.c forge_input_setKeybind), over the settings' own; NULL: theirs again.
// Not saved: mhgurecomp.ini and the settings menu keep the player's.
void config_mod_bind(int bind, const int keys[BIND_KEYS]);
bool config_mod_bound(int bind);  // a mod has the row for now: config_live_bind is its keys
int config_player_bind(int bind, int slot);  // the settings' own (what config_live_bind has with no mod's)
int config_live_fxaa_mode(void);
int config_live_smooth_gradients(void);
int config_live_aniso(void);        // [Graphics] AnisotropicFiltering, read as samplers are bound (the GPU thread)
void config_set_live_aniso(int af); // (debug: the control file's "af"; 1, 2, 4, 8, 16, or 0: none, not even the
                                    // game's own; not saved)
int config_live_fix_kerning(void);  // [Graphics] FixKerning, read as each text is set (game threads)
int config_live_bold_text(void);    // [Graphics] BoldText, read as each glyph is drawn (game threads)
int config_live_hdr(void);                // [HDR] HDR (nvn/vulkan/device.c: the window image is made again when it changes)
int config_live_hdr_format(void);         // [HDR] HDRFormat
float config_live_hdr_peak(void);         // [HDR] PeakBrightness, GameBrightness, UIBrightness (nits) and the tone mapping /
float config_live_hdr_game(void);         // grading settings: read every frame (nvn/vulkan/hdr.c)
float config_live_hdr_ui(void);
int config_live_hdr_tonemap(void);
int config_live_hdr_gamma(void);
int config_live_hdr_scene(void);
int config_live_hdr_analysis(void);
float config_live_hdr_exposure(void);
float config_live_hdr_highlights(void);
float config_live_hdr_shadows(void);
float config_live_hdr_contrast(void);
float config_live_hdr_saturation(void);
float config_live_hdr_highlight_saturation(void);
float config_live_hdr_flare(void);
float config_live_hdr_bloom(void);
float config_live_fsr_sharpness(void);  // [Upscaler] Sharpness, read by each FSR dispatch (nvn/vulkan/fsr.c)
float config_live_fsr_reactive(void);   // [Upscaler] Reactive, read by each FSR frame (nvn/vulkan/fsr.c)
void config_live_hp(HpScale *out);      // [Monster HP] and [Village Quests] HubHP as saved now (hle/hpscale.c)
float config_live_hp_village(void);     // [Village Quests] HubHP as saved now
int config_live_village_in_hub(void);   // [Village Quests] VillageQuestsInHub (hle/villagehub.c)
int config_live_quest_hold_send(void);  // [Quest Rewards] HoldASend (hle/rewardbox.c)
int config_live_ldn_port(void);         // [Multiplayer] Port as saved now: counts from the next hub hosted or search
void config_live_ldn_join(char *join, size_t size);  // [Multiplayer] Join: the next search (net/ldn.c)
int config_live_ldn_direct(void);  // [Multiplayer] Direct (net/ldn.c: for the next player link)
int config_live_friend_requests(void);  // [Multiplayer] FriendRequests (net/ldn.c)
int config_live_friend_online_notices(void);  // [Multiplayer] FriendOnlineNotices (net/ldn.c)
int config_live_friend_hub_notices(void);     // [Multiplayer] FriendHubNotices (net/ldn.c)
int config_live_sync_small_monsters(void);  // [Multiplayer] SyncSmallMonsters (net/emsync.c)
int config_live_save_backups(void);     // [Save Backups] BackupsKept while Backups is on, else 0 (services/fs.c)
int config_live_share_urgent(void);    // [Multiplayer] ShareUrgentCredit (hle/urgentcredit.c)
int config_live_share_deviant(void);   // [Multiplayer] ShareDeviantCredit (hle/urgentcredit.c)
int config_live_lag_compensation(void);  // [Multiplayer] LagCompensation (net/hitsync.c)
int config_live_bonus_content(void);    // [Bonus Content] BonusContent: each time the game opens a save (services/bonus.c)
int config_live_discord(void);         // [Discord] RichPresence
int config_live_discord_hunter(void);  // [Discord] ShowHunter
int config_live_touch_controls(void);  // [Touch] (runtime/touch.cpp)
int config_live_touch_hud(void);
int config_live_touch_auto_r(void);
int config_live_simple_touch_enabled(int mode);    // mode 0..3；越界 0
int config_live_simple_touch_delay(int mode);      // 越界 30
int config_live_simple_touch_distance(int mode);   // 越界 2
int config_live_touch_combo_simultaneous(void);    // [Touch] ComboSimultaneous
int config_live_touch_floating(void);
int config_live_lock_on(void);
int config_live_persistent_lock_on(void);
int config_live_touch_show(int button);        // TB_*
void config_toggle_touch_dpad(void);           // shared by the hunt and menu layouts
int config_live_touch_profile(void);
void config_set_touch_profile(int profile);
uint32_t config_live_touch_combo(int profile, int index);   // per-layout buttons (config_combo_mask)
int config_live_touch_combo_pad(int profile, int index);    // per-layout PADB_*
void config_live_touch_combo_name(int index, char *out, size_t size);  // UTF-8 copy; empty uses the button names
float config_live_touch_camera(void);
float config_live_touch_opacity(void);
int config_live_touch_vibration(void);  // [Touch] Vibration
int config_live_phone_rumble(void);     // [Controls] PhoneRumble
int config_live_show_stats(void);       // [Performance] ShowStats
int config_live_pause_background(void); // [Application] PauseInBackground
int config_live_shadows(void);          // [Performance] Shadows
int config_live_hud_size(void);         // [Display] HUDSize: the hunt HUD's size, percent (60..100)
int config_live_effects(void);          // [Performance] Effects: 0 no particles drawn
int config_live_upscale_filter(void);   // [Graphics] UpscaleFilter: 1 samples the picture sharp (nearest)
int config_grass_draw(void);            // [Performance] GrassOn
int config_live_bloom(void);            // [Performance] Bloom
int config_live_reverb(void);           // [Audio] Reverb
void config_live_test(const Config *c);  // (config.c: a test run's overrides of Shadows, Bloom, FPS; not saved)
void config_live_ldn(char *server, size_t server_size, char *key, size_t key_size);  // [Multiplayer] Server, Key
void config_live_crossplay(Config *out);  // coherent snapshot of saved Crossplay/Ryu*/Room* settings
bool config_restart_required(const Config *draft); // Raw cold fields vs this process's startup INI values.
float config_audio_gain(void);  // atomic, safe on audio threads; 0 while muted in the background
int config_audio_output(void);  // [Audio] Output as saved (AUDIO_OUT_*), atomic: the audio thread reopens the device
void config_audio_device(char *name, size_t size);  // [Audio] Device as saved ("" the default), for the audio threads
// [Voice]: atomic, safe on the voice chat's audio threads (runtime/voice.c). Mic gain is MicVolume / 100; the other
// hunters' voices are VoiceVolume / 100 x 2 (MHXX's boost), so 50 in the file is unity against the game's own sound.
int config_voice_mode(void);        // VOICE_OFF, VOICE_ALWAYS or VOICE_PTT
float config_voice_mic_gain(void);  // 0 .. 1
float config_voice_play_gain(void); // 0 .. 2
int config_voice_noise(void);       // NoiseSuppression: 1 on, 0 off
void config_window_focus(bool focused);  // the window got / lost the focus (runtime/host_input.c)
int config_language(void);     // last saved UI language, atomic across host threads
bool config_confirm_exit(void); // atomic, safe on the host main thread
bool config_menu_chord(void);   // [Controls] MenuChord as saved, atomic (the input is read on another thread)
bool config_title_back_exit(void);  // [Controls] TitleBackExit as saved, atomic (the game's thread reads it)
int config_show_battery(void);  // [Performance] ShowBattery as saved, atomic
bool config_show_fps(void);     // [Performance] ShowFPS as saved, atomic (the game's thread draws it)

#ifdef __cplusplus
}
#endif
