// Player settings (config.h): mhgurecomp.ini in the game folder (next to the executable, or MHGU_HOME; with a game
// folder argument, the current folder). A missing file is written with the defaults, so
// deleting it resets everything; keys that are missing or not understood keep their defaults (the log says which).
//   MHGU_CONFIG=<path>   another settings file
//   MHGU_WINDOW=WxH      windowed at that size, MHGU_RENDER=WxH  3D resolution, MHGU_MSAA=1|2|4|8, MHGU_FXAA=0|1,
//                        MHGU_RT16=0|1 (SmoothGradients), MHGU_FIX_KERNING=0|1, MHGU_BOLD_TEXT=0|1, MHGU_HDR=0|1,
//                        MHGU_PAD_POSITIONAL=0|1 (test runs; override the file)
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "config.h"
#include "rt.h"

#include "keymap.h"

#define DEFAULT_BINDS {{SDL_SCANCODE_W}, {SDL_SCANCODE_S}, {SDL_SCANCODE_A}, {SDL_SCANCODE_D}, {SDL_SCANCODE_LSHIFT},     \
    {KEY_MOUSE + SDL_BUTTON_RIGHT}, {SDL_SCANCODE_SPACE}, {KEY_MOUSE + SDL_BUTTON_LEFT},                               \
    {SDL_SCANCODE_R, KEY_MOUSE + SDL_BUTTON_MIDDLE},                                                                   \
    {SDL_SCANCODE_Q}, {SDL_SCANCODE_E}, {SDL_SCANCODE_TAB}, {SDL_SCANCODE_T}, {SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER}, \
    {SDL_SCANCODE_BACKSPACE}, {SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT},          \
    {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL}, {SDL_SCANCODE_LALT, SDL_SCANCODE_RALT}, {KEY_WHEEL_UP}, {KEY_WHEEL_DOWN}}
#ifdef __ANDROID__  // (phones: the screen's own size, full screen; the rest as on PC)
#define CONFIG_DEFAULT_W 0
#define CONFIG_DEFAULT_H 0
#define CONFIG_DEFAULT_FXAA 0  // (as the new mhgurecomp.ini says: the first run, before that file is read, too)
#else
#define CONFIG_DEFAULT_W 1920
#define CONFIG_DEFAULT_H 1080
#define CONFIG_DEFAULT_FXAA 1
#endif
// [Graphics] BoldText: on by default on Android (a phone's small screen reads the bolder letters more easily)
#ifdef __ANDROID__
#define BOLD_TEXT_DEFAULT 1
#define BOLD_TEXT_DEFAULT_INI "On"
#else
#define BOLD_TEXT_DEFAULT 0
#define BOLD_TEXT_DEFAULT_INI "Off"
#endif
// [HDR] UnclampedScene: off by default on Android (every scene target in 16-bit float doubles the frame's colour
// bandwidth, which phones' GPUs can least afford: HDR was reported very laggy there)
#ifdef __ANDROID__
#define HDR_SCENE_DEFAULT 0
#define HDR_SCENE_DEFAULT_INI "Off"
#else
#define HDR_SCENE_DEFAULT 1
#define HDR_SCENE_DEFAULT_INI "On"
#endif
// (designated: a new field in config.h needs its default here, and nowhere else)
#define CONFIG_DEFAULT_VALUES                                                                       \
    /* [Display] */                                                                                 \
    .display_mode = DISPLAY_BORDERLESS,                                                             \
    .width = CONFIG_DEFAULT_W,                                                                      \
    .height = CONFIG_DEFAULT_H,                                                                     \
    .render_w = 0,                                                                                  \
    .render_h = 0,                                                                                  \
    .aspect_ratio = 0.0f,                                                                           \
    .fov = 1.0f,                                                                                    \
    .ui_anchor = UI_CENTER,                                                                         \
    .fill_screen = 1,                                                                               \
    .render_scale = 100,                                                                            \
    .hud_size = 100,                                                                                \
    /* [Anti-aliasing] */                                                                           \
    .msaa = 1,                                                                                      \
    .fxaa = CONFIG_DEFAULT_FXAA,                                                                    \
    .fxaa_mode = FXAA_ORIGINAL,                                                                     \
    /* [Upscaler] */                                                                                \
    .fsr = 0,                                                                                       \
    .fsr_quality = FSR_NATIVE,                                                                      \
    .fsr_sharpness = 0.8f,                                                                          \
    .fsr_objmotion = 1,                                                                             \
    .fix_walk_cycle = 1,                                                                            \
    .fsr_reactive = 0.9f,                                                                           \
    .fsr_animsurf = 1,                                                                              \
    .fsr_upscaler = FSR_UP_3,                                                                       \
    /* [Graphics] */                                                                                \
    .stats_x = 0.62f, .stats_y = 0.01f,                                                            \
    .draw_distance = 1.0f,                                                                          \
    .aniso = 1,                                                                                     \
    .smooth_gradients = 0,                                                                          \
    .fix_kerning = 1,                                                                               \
    .bold_text = BOLD_TEXT_DEFAULT,                                                                 \
    .compat_mode = 0,                                                                               \
    .no_write_watch = 1,                                                                            \
    /* [HDR] */                                                                                 \
    .hdr = 0,                                                                                   \
    .hdr_peak = 1000.0f,                                                                        \
    .hdr_game = 203.0f,                                                                         \
    .hdr_ui = 203.0f,                                                                           \
    .hdr_tonemap = HDR_TONEMAP_RENODRT,                                                         \
    .hdr_gamma = HDR_GAMMA_22,                                                                  \
    .hdr_exposure = 0.65f,                                                                      \
    .hdr_highlights = 60.0f,                                                                    \
    .hdr_shadows = 50.0f,                                                                       \
    .hdr_contrast = 50.0f,                                                                      \
    .hdr_saturation = 50.0f,                                                                    \
    .hdr_highlight_saturation = 82.0f,                                                          \
    .hdr_flare = 0.0f,                                                                          \
    .hdr_bloom = 100.0f,                                                                        \
    .hdr_scene = HDR_SCENE_DEFAULT,                                                             \
    .hdr_format = HDR_FORMAT_AUTO,                                                              \
    .hdr_analysis = 0,                                                                          \
    /* [Performance] */                                                                             \
    .show_fps = 0,                                                                                  \
    .show_battery = BATTERY_OFF,                                                                    \
    .fps = 60,                                                                                      \
    .vsync = 1,                                                                                     \
    .shader_prewarm = 1,                                                                            \
    .loading_indicator = 1,                                                                         \
    .low_end = 0,                                                                                   \
    .shadows = 1,                                                                                   \
    .draw_grass = 1,                                                                               \
    .upscale_filter = 0,                                                                           \
    .effects = 1,                                                                                  \
    .full_textures = 0,                                                                            \
    .bloom = 1,                                                                                     \
    .adreno_fix = 0,                                                                                \
    .show_stats = 0,                                                                                \
    /* [Controls] */                                                                                \
    .face_buttons = FACE_POSITION,                                                                  \
    .stick_deadzone = {39, 39},                                                                     \
    .camera_key_speed = 165,                                                                        \
    .stick_camera_smoothing = 1,                                                                    \
    .menu_confirm = MENU_CONFIRM_ORIGINAL,                                                          \
    .background_input = 1,                                                                          \
    .kbm_prompts = 1,                                                                               \
    .prompt_icons = 0,                                                                               \
    .combo_window = COMBO_LENIENT,                                                                  \
    .chat_key = "/",                                                                                \
    .pause_key = "Pause",                                                                          \
    .menu_chord = 1,                                                                                \
    .title_back_exit = 1,                                                                           \
    .lock_on = 1,                                                                                   \
    .persistent_lock_on = 0,                                                                        \
    .phone_rumble = 1,                                                                              \
    /* [Touch] */                                                                                   \
    .touch_controls = TOUCH_AUTO,                                                                   \
    .touch_hud = HUD_OFF,                                                                           \
    .simple_touch_enabled = {0, 0, 0, 0},                                                            \
    .simple_touch_delay = {30, 30, 30, 30},                                                          \
    .simple_touch_distance = {2, 2, 2, 2},                                                           \
    .touch_combo_simultaneous = 1,                                                                   \
    .touch_auto_r = 0,                                                                              \
    .touch_floating = 0,                                                                            \
    .touch_camera = 1.0f,                                                                           \
    .touch_opacity = 0.8f,                                                                          \
    .touch_vibration = 1,                                                                           \
    .touch_show = TOUCH_SHOW_DEFAULT,                                                               \
    .touch_combo = {"", "", "", "", "", ""},                                                        \
    .touch_combo_pad = {0, 0, 0, 0, 0, 0},                                                          \
    .touch_combo_name = {"", "", "", "", "", ""},                                                   \
    /* [Mouse] */                                                                                   \
    .mouse_sensitivity = 1.0f,                                                                      \
    .mouse_sensitivity_y = 1.0f,                                                                    \
    .mouse_invert_y = 0,                                                                            \
    .mouse_smoothing = 0.0f,                                                                        \
    .mouse_capture = MOUSE_CAPTURE_CLICK,                                                           \
    .menu_mouse = 1,                                                                                \
    .mouse_input = 1,                                                                               \
    /* [Keybinds] */                                                                                \
    .binds = DEFAULT_BINDS,                                                                         \
    /* [Multiplayer] */                                                                             \
    .ldn_port = 39500,                                                                              \
    .ldn_join = "",                                                                                 \
    .ldn_server = "",                                                                               \
    .ldn_key = "",                                                                                  \
    .ldn_direct = 1,                                                                                \
    .ldn_friend_requests = 1,                                                                       \
    .ldn_friend_online_notices = 0,                                                                 \
    .ldn_friend_hub_notices = 0,                                                                    \
    .ryu_servers = "",                                                                              \
    .ryu_host = 0,                                                                                  \
    .ryu_port = 30456,                                                                              \
    .ryu_password = "",                                                                             \
    .room_server = "",                                                                              \
    .room_host = 0,                                                                                 \
    .room_port = 24872,                                                                             \
    .room_name = "MHGU",                                                                            \
    .room_password = "",                                                                                  \
    .sync_small_monsters = 1,                                                                       \
    .lag_compensation = 1,                                                                          \
    .share_urgent = 1,                                                                              \
    .share_deviant = 1,                                                                             \
    /* [Monster HP, Village Quests] */                                                              \
    .hp = {{1, 1, 1, 1}, 1.5f},                                                                     \
    .village_in_hub = 1,                                                                            \
    /* [Quest Rewards] */                                                                           \
    .quest_hold_send = 1,                                                                           \
    /* [Discord] */                                                                                 \
    .discord = 1,                                                                                   \
    .discord_hunter = 1,                                                                            \
    /* [Bonus Content] */                                                                           \
    .bonus_content = 1,                                                                             \
    /* [Audio] */                                                                                   \
    .volume = 100,                                                                                  \
    .mute_in_background = 0,                                                                        \
    .audio_output = AUDIO_OUT_STEREO,                                                               \
    .reverb = 1,                                                                                    \
    /* [Voice] */                                                                                   \
    .voice_mode = VOICE_OFF,                                                                        \
    .mic_volume = 100,                                                                              \
    .voice_volume = 70,                                                                             \
    .noise_suppression = 0,                                                                         \
    /* [Application] */                                                                             \
    .confirm_exit = 1,                                                                              \
    .pause_background = 1,                                                                          \
    .language = 0,                                                                                  \
    .button_icons = 0,                                                                              \
    .menu_theme = THEME_HUNTER,                                                                     \
    .menu_scale = 100,                                                                              \
    .updates = UPDATES_ASK,                                                                         \
    .save_location = "",                                                                            \
    .backups_on = 1,                                                                                \
    .save_backups = 10,                                                                             \
    .backup_location = "",                                                                          \
    .save_dir = "",                                                                                 \
    .game_dir = "",                                                                                 \
    .second_display = 0,                                                                            \
    .bottom_panels = BOTTOM_PANELS_DEFAULT,                                                         \
    .bottom_background = BOTTOM_BG_DARK,                                                            \
    .bottom_wallpaper = ""
Config g_config = {CONFIG_DEFAULT_VALUES};
Config config_defaults(void) { Config c = {CONFIG_DEFAULT_VALUES}; return c; }
uint32_t g_render_size[2] = {1920, 1080};
uint32_t g_render_host[2] = {1920, 1080};
float g_rscale[2] = {1.0f, 1.0f};
uint32_t g_gpu_pool_size = 0x35200000u;  // the game's GPU pool for render targets and textures (gen.py PATCHES)
float g_render_aspect = 16.0f / 9.0f;
float g_fov_scale = 1.0f;
uint32_t g_ui_size[2] = {1280, 720};
float g_ui_anchor_aspect = 16.0f / 9.0f;
uint32_t g_fsr_output[2];
float g_fsr_lod_bias;
const char *g_fsr4_fallback;

static const char DEFAULT_INI[] =
    "; MHGU Relink settings. Delete this file to reset to default settings, the file is regenerated.\n"
    "\n"
    "[Display]\n"
    "; Fullscreen, Windowed, Borderless\n"
    "Mode = Borderless\n"
    "\n"
    "; Resolution (WxH)\n"
#ifdef __ANDROID__
    "Resolution = Desktop\n"
#else
    "Resolution = 1920x1080\n"
#endif
    "\n"
    "; Rendering resolution (WxH)\n"
    "; Higher = sharper (for supersampling)\n"
    "; Default: Auto\n"
    "RenderResolution = Auto\n"
    "\n"
    "; With RenderResolution Auto: the 3D picture's resolution, in percent of the screen's (lower = faster, softer)\n"
    "; Between 25 and 100\n"
    "; Default: 100\n"
    "RenderScale = 100\n"
    "\n"
    "; Set to 16:9 to preserve the game's native aspect ratio\n"
    "; Default: Auto\n"
    "AspectRatio = Auto\n"
    "\n"
    "; Field of view\n"
    "; Between 0.5 and 2\n"
    "; Default: 1.0\n"
    "FOV = 1.0\n"
    "\n"
    "; At resolutions wider than 16:9, determines where the HUD goes\n"
    "; Center, Edges\n"
    "; Default: Center\n"
    "UIAnchor = Center\n"
    "\n"
    "; On a screen wider than 16:9, movies and the menus' backdrops fill it (a little is cut above and below) instead\n"
    "; of showing bars at the sides\n"
    "; Default: On\n"
    "FillScreen = On\n"
    "\n"
    "[Anti-aliasing]\n"
    "; Multi-Sample Anti Aliasing, cycle modes with F7 key\n"
    "; Off, 2x, 4x, 8x\n"
    "; Default: Off\n"
    "MSAA = Off\n"
    "\n"
    "; GU's default FXAA\n"
    "; Default: On\n"
#ifdef __ANDROID__  // (off on phones: a fifth of the frame rate on a Mali, and a green line at the screen's edges there)
    "FXAA = Off\n"
#else
    "FXAA = On\n"
#endif
    "\n"
    "; Which FXAA: Original is GU's own, 3_11 is FXAA 3.11, which keeps textures sharper\n"
    "; Original, 3_11\n"
    "; Default: Original\n"
    "FXAAMode = Original\n"
    "\n"
    "[Upscaler]\n"
    "; Temporal upscaling\n"
    "; Default: Off\n"
    "FSR = Off\n"
    "\n"
    "; Which upscaler to use (FSR3 is FSR 3.1)\n"
    "; FSR3, FSR4\n"
    "; Default: FSR3\n"
    "Upscaler = FSR3\n"
    "\n"
    "; FSR quality\n"
    "; NativeAA, Quality, Balanced, Performance, UltraPerformance\n"
    "; Default: NativeAA\n"
    "FSRQuality = NativeAA\n"
    "\n"
    "; FSR's sharpening filter strength\n"
    "; Between 0 to 1\n"
    "; Default: 0.8\n"
    "Sharpness = 0.8\n"
    "\n"
    "; FSR Object Motion, reduces smearing\n"
    "; Default: On\n"
    "ObjectMotion = On\n"
    "\n"
    "; Reactive anti-ghosting\n"
    "; Between 0 and 1\n"
    "; Default: 0.9\n"
    "Reactive = 0.9\n"
    "\n"
    "; Animated surface textures skip FSR's frame history to avoid smearing\n"
    "; Default: On\n"
    "AnimSurf = On\n"
    "\n"
    "[Graphics]\n"
    "; How far away people in the villages and the Hubs are still drawn: 1 is the game's distance, 2 twice as far,\n"
    "; 0.5 half as far, 0 no limit\n"
    "; Between 0 and 10\n"
    "; Default: 1.0\n"
    "DrawDistance = 1.0\n"
    "\n"
    "; Anisotropic filtering: keeps textures seen at a slant (the ground, walls, roads) sharp into the distance.\n"
    "; Off: as the game draws them\n"
    "; Off, 2x, 4x, 8x, 16x\n"
    "; Default: Off\n"
    "AnisotropicFiltering = Off\n"
    "\n"
    "; Renders the picture with 16 bits per colour instead of 8, so dark skies and soft glows show no colour bands.\n"
    "; Costs GPU time: about 1 ms a frame at 1600x1000, more at higher resolutions\n"
    "; Default: Off\n"
    "SmoothGradients = Off\n"
    "\n"
    "; Evens out the spacing between letters in the game's text: exact placement, even margins and kerning\n"
    "; (closer pairs such as \"Va\" and \"To\"). Off: the text as the game sets it\n"
    "; Default: On\n"
    "FixKerning = On\n"
    "\n"
    "; Evens out the lurch forward the village walk makes once every stride\n"
    "; Default: On\n"
    "FixWalkCycle = On\n"
    "\n"
    "; Draws letters slightly thicker and wider, as the original game does. Some players, including players with\n"
    "; dyslexia, find this easier to read. Off: letters at their true size, thinner and crisper\n"
    "; Default: " BOLD_TEXT_DEFAULT_INI "\n"
    "BoldText = " BOLD_TEXT_DEFAULT_INI "\n"
    "\n"
    "; Leaves optional graphics features off for drivers that crash on them. Try it if the game closes with\n"
    "; \"device lost\" (vkQueueSubmit failed: -4), as on some Intel graphics. Can cost a little speed\n"
    "; Default: Off\n"
    "CompatibilityMode = Off\n"
    "\n"
    "; HarmonyOS: no page write tracking. The renderer then hashes texture and buffer contents instead of trusting\n"
    "; a dirty-page list. With the tracking on, a movie's frame writes fault every 16 KB and the port died there.\n"
    "; Default: On\n"
    "NoWriteWatch = On\n"
    "\n"
    "[HDR]\n"
    "; 16-bit HDR output for HDR capable monitors/phones (NOT FOR HDR400 DISPLAYS). Smooth gradients and FSR do not work with HDR\n"
    "; Default: Off\n"
    "HDR = Off\n"
    "\n"
    "; The brightest your display can show, in nits (its specifications, or Windows HDR Calibration)\n"
    "; Between 80 and 10000\n"
    "; Default: 1000\n"
    "PeakBrightness = 1000\n"
    "\n"
    "; How bright the game's white is, in nits (203 is the HDR reference white)\n"
    "; Between 48 and 500\n"
    "; Default: 203\n"
    "GameBrightness = 203\n"
    "\n"
    "; How bright the HUD, menus, text and this settings menu are, in nits\n"
    "; Between 48 and 500\n"
    "; Default: 203\n"
    "UIBrightness = 203\n"
    "\n"
    "; Vanilla (the game's SDR picture, clipped), None (no tone mapping: clipped at the peak) or RenoDRT (highlights rolled\n"
    "; off smoothly towards the peak)\n"
    "; Default: RenoDRT\n"
    "ToneMapper = RenoDRT\n"
    "\n"
    "; Off (sRGB), 2.2 (what most SDR displays show: deeper shadows) or BT.1886 (2.4, a dark room)\n"
    "; Default: 2.2\n"
    "GammaCorrection = 2.2\n"
    "\n"
    "; Brightness of the whole picture before tone mapping, 1 = the game's\n"
    "; Between 0 and 2\n"
    "; Default: 0.65\n"
    "Exposure = 0.65\n"
    "\n"
    "; Colour grading, 50 = the game's: Highlights (brighter highlights above 50), Shadows (lighter shadows above 50),\n"
    "; Contrast, Saturation, HighlightSaturation (more colour in bright areas above 50, whiter below)\n"
    "; Between 0 and 100\n"
    "; Default: 50 (Highlights 60, HighlightSaturation 82)\n"
    "Highlights = 60\n"
    "Shadows = 50\n"
    "Contrast = 50\n"
    "Saturation = 50\n"
    "HighlightSaturation = 82\n"
    "\n"
    "; Lifts the darkest parts of the picture (a hazy, filmic look), 0 = none\n"
    "; Between 0 and 100\n"
    "; Default: 0\n"
    "Flare = 0\n"
    "\n"
    "; Strength of the game's bloom (the glow around bright lights), 100 = the game's\n"
    "; Between 0 and 100\n"
    "; Default: 100\n"
    "Bloom = 100\n"
    "\n"
    "; Everything the game renders (the 3D scene, depth of field, bloom) is 16-bit float, not only the post-processing,\n"
    "; so the sun, fire and sparks keep their brightness and glow. Turn it off if anything looks wrong with HDR. It costs\n"
    "; GPU time: off by default on Android. Not in the settings menu\n"
    "; Default: On (Off on Android)\n"
    "UnclampedScene = " HDR_SCENE_DEFAULT_INI "\n"
    "\n"
    "; The HDR signal: Auto (HDR10 where the display offers it, else scRGB), HDR10 (10-bit PQ) or scRGB (16-bit linear).\n"
    "; Not in the settings menu\n"
    "; Default: Auto\n"
    "HDRFormat = Auto\n"
    "\n"
    "; Shows an HDR analysis over the game: the picture's brightness in nits (maximum, average, minimum, the middle of\n"
    "; the screen), the colour gamut it uses and a waveform of its brightness across the screen, as the display gets it\n"
    "; Default: Off\n"
    "Analysis = Off\n"
    "\n"
    "[Performance]\n"
    "; Framerate cap\n"
    "; Between 30 and 240\n"
    "; Default: 60\n"
    "FPS = 60\n"
    "\n"
    "; VSync\n"
    "VSync = On\n"
    "\n"
    "; Translate all of the game's shaders in the background at startup, so fewer things are drawn black the first time\n"
    "; they appear. The first start does this in about 20 seconds while the logos play; it needs about 340 MB in the cache folder.\n"
    "; Default: On\n"
    "ShaderPrewarm = On\n"
    "\n"
    "; Off, On or Toaster. On, for a weak phone: no bloom or depth of field, cheaper and smaller textures, and the HUD stays\n"
    "; sharp over a smaller 3D picture. Toaster: all of that and more, for speed and the battery before looks: the HUD at\n"
    "; most 540 lines tall and lighter textures still. It does not change the resolution, the frame rate, Shadows, Bloom or\n"
    "; Reverb by itself: the menu's switch does that\n"
    "; Default: Off\n"
    "LowEnd = Off\n"
    "\n"
    "; The shadows of the hunters, monsters and scenery. Off: none, a little faster on a weak GPU\n"
    "; Default: On\n"
    "ShadowsOn = On\n"
    "\n"
    "; Draw the scenery grass. Off skips its draw, for speed on a weak phone\n"
    "; Default: On\n"
    "GrassOn = On\n"
    "\n"
    "; The glow around lights and the blur of what is far away (bloom and depth of field). Off: faster on a weak GPU\n"
    "; Default: On\n"
    "BloomOn = On\n"
    "\n"
    "; An Adreno GPU with a Vulkan 1.1 driver can show the 3D picture repeated in a grid below 720 lines without MSAA.\n"
    "; Auto keeps 2x MSAA there; Off leaves MSAA as set (faster, and some of those drivers look better without it)\n"
    "; Auto, Off\n"
    "AdrenoFix = Auto\n"
    "\n"
    "; Shows the frame rate, the frame time and the device's temperature in a corner of the screen\n"
    "; Default: Off\n"
    "ShowStats = Off\n"
    "\n"
    "; A \"Loading\" box in the bottom right corner while the game starts up and prepares its shaders. Not in the\n"
    "; settings menu: turn it off here if it stays on screen or gets in the way.\n"
    "; Default: On\n"
    "LoadingIndicator = On\n"
    "\n"
    "[Controls]\n"
    "; Controller face button layout. Set to \"Label\" to reverse A/B and X/Y on XBox controllers to match the button prompts (not recommended)\n"
    "; Position, Label\n"
    "; Default: Position\n"
    "FaceButtons = Position\n"
    "\n"
    "; How far the left stick (moving) has to be tilted before the game sees it, in percent of a full tilt. Lower lets\n"
    "; small tilts count. Too low and a stick that doesn't rest exactly in the middle moves the hunter by itself\n"
    "; Between 0 and 90\n"
    "; Default: 39 (the game's own)\n"
    "LeftStickDeadzone = 39\n"
    "\n"
    "; The same for the right stick (the camera)\n"
    "; Between 0 and 90\n"
    "; Default: 39 (the game's own)\n"
    "RightStickDeadzone = 39\n"
    "\n"
    "; How fast the camera turns while a camera key is held (the CameraLeft / Right / Up / Down game actions, F1 >\n"
    "; Controls > Game actions), in degrees a second. Up and down turn at 3/8 of it, as the right stick does\n"
    "; Between 10 and 720\n"
    "; Default: 165 (about the right stick at full tilt)\n"
    "CameraKeySpeed = 165\n"
    "\n"
    "; In a hunt the game eases the camera toward where the stick turns it, so turns speed up and slow down gently. Off: the\n"
    "; camera turns exactly with the stick, as mouse look does (it still eases when it resets behind you or follows a target)\n"
    "; Default: On\n"
    "StickCameraSmoothing = On\n"
    "\n"
    "; Confirm button in the settings menu (F1, or Minus + Plus on a controller). The game's own menus are unchanged.\n"
    "; Original, South (bottom button), East (right button)\n"
    "; Default: Original\n"
    "MenuConfirm = Original\n"
    "\n"
    "; Controller input is also registered if the window is out of focus\n"
    "; Default: On\n"
    "BackgroundInput = On\n"
    "\n"
    "; While you play with the keyboard and mouse, the game's button prompts, such as (A) or (ZL), show the key or mouse\n"
    "; button that does it instead. A controller always gets the game's own prompts\n"
    "; Default: On\n"
    "KeyboardPrompts = On\n"
    "\n"
    "; In-game controller button prompts: Switch (the game's own), Xbox or PlayStation\n"
    "; Default: Xbox on HarmonyOS (gamepad bridge exposes an Xbox One pad)\n"
#if defined(__OHOS__)
    "PromptIcons = Xbox\n"
#else
    "PromptIcons = Switch\n"
#endif
    "\n"
    "; How long the game waits for a second button after the first, for inputs like X+A. Lenient: as long as at 30 fps\n"
    "; (on the Switch) at any frame rate. Strict: a fixed number of frames, so the higher the frame rate, the closer\n"
    "; together both buttons have to be pressed\n"
    "; Lenient, Strict\n"
    "; Default: Lenient\n"
    "ComboInputWindow = Lenient\n"
    "\n"
    "; Plus and Minus pressed together (Start + Back on a controller, Enter + Backspace on a keyboard by default) open\n"
    "; the settings menu. Turn it off to keep that combination for the game or a cheat: F1 still opens the menu\n"
    "; Default: On\n"
    "MenuChord = On\n"
    "\n"
    "; B (the menus' Back) on the title screen's Main Menu asks to quit the game. Turn it off when a mod swaps the\n"
    "; menus' Confirm and Back, so that confirming there no longer asks\n"
    "; Default: On\n"
    "TitleBackExit = On\n"
    "\n"
    "; The key that opens a line of chat, anywhere (in a quest too): a key's name as the settings menu shows it, or\n"
    "; nothing for none\n"
    "; Default: /\n"
    "ChatKey = /\n"
    "\n"
    "; The game's rumble also on the phone's own vibrator (with or without a controller)\n"
    "; Default: On\n"
    "PhoneRumble = On\n"
    "\n"
    "; The lock-on, as in the newer games: the target icon or the right stick's click keep the camera on the monster,\n"
    "; and a bow's or a bowgun's shots go to it; a tap while locked takes the next large monster in the area.\n"
    "; Off: the icon turns the camera to it once, as in the original game\n"
    "; Default: On\n"
    "LockOn = On\n"
    "\n"
    "; Keep an enabled lock until it is manually cancelled; while aiming, track the selected monster's body.\n"
    "; Tap the target icon to switch monsters; hold it for half a second or click the right stick to toggle the lock.\n"
    "; Requires LockOn. Default: Off\n"
    "PersistentLockOn = Off\n"
    "\n"
    "[Mouse]\n"
    "; Mouse sensitivity\n"
    "; Default: 1.0\n"
    "MouseSensitivity = 1.0\n"
    "\n"
    "; Vertical sensitivity: times the mouse sensitivity for looking up and down\n"
    "; Default: 1.0\n"
    "MouseSensitivityY = 1.0\n"
    "\n"
    "; Invert the mouse's up and down (on top of the game's own invert option)\n"
    "; Default: Off\n"
    "MouseInvertY = Off\n"
    "\n"
    "; Mouse smoothing for the camera in a hunt: 0 turns exactly with the mouse, higher values let the turn trail it\n"
    "; Default: 0.0\n"
    "MouseSmoothing = 0.0\n"
    "\n"
    "; Click: a click in the window captures the mouse (Esc lets it go). Hunt: it is also captured by itself while the\n"
    "; hunt camera is yours, and free in menus and cutscenes\n"
    "; Default: Click\n"
    "MouseCapture = Click\n"
    "\n"
    "; The mouse in the game's menus: the pointer shows, the option under it is selected, a left click picks it and a\n"
    "; right click backs out (in towns too: left click talks). Off: as before version 0.17, the mouse only turns the\n"
    "; camera, no pointer shows up by itself, and the mouse buttons do what the Keybinds give them everywhere\n"
    "; Default: On\n"
    "MenuMouse = On\n"
    "\n"
    "; Off: the game takes nothing from the mouse - no camera, no clicks, no menu pointer - and a touch screen's taps\n"
    "; (a Steam Deck's) can't press anything either. The keyboard still works. For playing on a controller only\n"
    "; Default: On\n"
    "MouseInput = On\n"
    "\n"
    "[Touch]\n"
    "; The controls on the screen (a phone): Auto shows them while no controller is connected\n"
    "; Auto, On, Off\n"
    "; Default: Auto\n"
    "Controls = Auto\n"
    "\n"
    "; While they show, the HUD moves out of the thumbs' way: the status to the left edge, the item bar to the bottom\n"
    "; middle, the Hunter Arts and the target camera to the top right\n"
    "; Off: native HUD; On: native HUD moved\n"
    "MoveHUD = Off\n"
    "\n"
    "; With the weapon sheathed, slide the fixed or floating movement stick past its rim to hold native R\n"
    "; and run when the game allows running; it starts at 1.60x the radius and holds until 1.45x\n"
    "; With the weapon drawn it does not run, so R never becomes a guard or weapon action\n"
    "; Manual R, combos and a controller's R work as before\n"
    "; Default: Off\n"
    "AutoR = Off\n"
    "\n"
    "; Start the left stick where your finger lands; Off keeps the layout's fixed position\n"
    "; Default: Off\n"
    "FloatingStick = Off\n"
    "\n"
    "; Which virtual buttons are shown in the universal layout, in quests and menus\n"
    "ShowAttacks = On\n"
    "ShowDodge = On\n"
    "ShowGuard = On\n"
    "ShowSheathe = On\n"
    "ShowPlus = On\n"
    "ShowMinus = Off\n"
    "ShowDpad = On\n"
    "ShowL = Off\n"
    "ShowZL = Off\n"
    "ShowZR = Off\n"
    "ShowL3 = Off\n"
    "ShowR3 = Off\n"
    "ShowStick = On\n"
    "\n"
    "; Legacy ranged display settings retained for compatibility; the universal layout has no ranged layout\n"
    "ShowRanged = On\n"
    "ShowFire = On\n"
    "ShowSecond = On\n"
    "ShowAim = On\n"
    "ShowRangedSpecial = On\n"
    "ShowAmmo = On\n"
    "\n"
    "; Arrows beside the item bar. A swipe on the bar turns it too\n"
    "; Default: Off\n"
    "ShowItemArrows = Off\n"
    "\n"
    "; Buttons of your own, each pressing several of the game's together: A+X, ZL+R, L+Up...\n"
    "; A B X Y L R ZL ZR Plus Minus Up Down Left Right L3 R3, joined by +\n"
    "; ComboNPad: a controller's button that does the same: None, L3, R3, Minus, Guide, Misc, Paddle1 to Paddle4, Touchpad\n"
    "Combo1 =\n"
    "Combo1Pad = None\n"
    "Combo1Name =\n"
    "Combo2 =\n"
    "Combo2Pad = None\n"
    "Combo2Name =\n"
    "Combo3 =\n"
    "Combo3Pad = None\n"
    "Combo3Name =\n"
    "Combo4 =\n"
    "Combo4Pad = None\n"
    "Combo4Name =\n"
    "Combo5 =\n"
    "Combo5Pad = None\n"
    "Combo5Name =\n"
    "Combo6 =\n"
    "Combo6Pad = None\n"
    "Combo6Name =\n"
    "; ComboNName: a display name; empty uses the combined button names\n"
    "; The universal layout uses UniversalCombo1..6; other layout keys remain for compatibility\n"
    "; Custom templates save all six Universal combinations, controller bindings and display names\n"
#define DEFAULT_LAYOUT_COMBOS(name) \
    name "Combo1 =\n" name "Combo1Pad = None\n" name "Combo2 =\n" name "Combo2Pad = None\n" \
    name "Combo3 =\n" name "Combo3Pad = None\n" name "Combo4 =\n" name "Combo4Pad = None\n" \
    name "Combo5 =\n" name "Combo5Pad = None\n" name "Combo6 =\n" name "Combo6Pad = None\n"
    DEFAULT_LAYOUT_COMBOS("GreatSword")
    DEFAULT_LAYOUT_COMBOS("SwordShield")
    DEFAULT_LAYOUT_COMBOS("Hammer")
    DEFAULT_LAYOUT_COMBOS("Lance")
    DEFAULT_LAYOUT_COMBOS("HeavyBowgun")
    DEFAULT_LAYOUT_COMBOS("LightBowgun")
    DEFAULT_LAYOUT_COMBOS("LongSword")
    DEFAULT_LAYOUT_COMBOS("SwitchAxe")
    DEFAULT_LAYOUT_COMBOS("Gunlance")
    DEFAULT_LAYOUT_COMBOS("Bow")
    DEFAULT_LAYOUT_COMBOS("DualBlades")
    DEFAULT_LAYOUT_COMBOS("HuntingHorn")
    DEFAULT_LAYOUT_COMBOS("InsectGlaive")
    DEFAULT_LAYOUT_COMBOS("ChargeBlade")
    DEFAULT_LAYOUT_COMBOS("Prowler")
    DEFAULT_LAYOUT_COMBOS("Melee1")
    DEFAULT_LAYOUT_COMBOS("Melee2")
    DEFAULT_LAYOUT_COMBOS("Melee3")
    DEFAULT_LAYOUT_COMBOS("RangedLayout")
    DEFAULT_LAYOUT_COMBOS("Universal")
#undef DEFAULT_LAYOUT_COMBOS
    "\n"
    "; How far a drag turns the camera (1: about 90 degrees for a drag the screen's height)\n"
    "; Between 0.2 and 5\n"
    "; Default: 1.0\n"
    "CameraSpeed = 1.0\n"
    "\n"
    "; How solid the controls are drawn\n"
    "; Between 0.2 and 1\n"
    "; Default: 0.8\n"
    "Opacity = 0.8\n"
    "\n"
    "; A short vibration when a touch control is pressed\n"
    "; Default: On\n"
    "Vibration = On\n"
    "\n"
    "[Keybinds]\n"
    "; The keys or mouse buttons for each Switch button, for moving (the left stick) and for turning the item bar\n"
    "; (ItemLeft / ItemRight: one item per press, in a hunt, without holding L).\n"
    "; Up to two each, separated by a comma, or None.\n"
    "; Mouse buttons: Mouse Left, Mouse Right, Mouse Middle, Mouse 4, Mouse 5, Wheel Up, Wheel Down.\n"
    "; Esc, Insert, F1 and F7 to F12 are the recomp's own keys.\n"
    "MoveUp = W\n"
    "MoveDown = S\n"
    "MoveLeft = A\n"
    "MoveRight = D\n"
    "Walk = Left Shift\n"
    "A = Mouse Right\n"
    "B = Space\n"
    "X = Mouse Left\n"
    "Y = R, Mouse Middle\n"
    "L = Q\n"
    "R = E\n"
    "ZL = Tab\n"
    "ZR = T\n"
    "Plus = Return, Keypad Enter\n"
    "Minus = Backspace\n"
    "DpadUp = Up\n"
    "DpadDown = Down\n"
    "DpadLeft = Left\n"
    "DpadRight = Right\n"
    "LeftStickClick = Left Ctrl, Right Ctrl\n"
    "RightStickClick = Left Alt, Right Alt\n"
    "ItemLeft = Wheel Up\n"
    "ItemRight = Wheel Down\n"
    "\n"
    "[Multiplayer]\n"
    "; Which port to host/join hubs on (TCP and UDP). A change counts from the next hub you host or search for\n"
    "; Default: 39500\n"
    "Port = 39500\n"
    "\n"
    "; IP Address of the host to join. Use IP:Port if it doesn't match the port above.\n"
    "; Can be multiple IP addresses, comma-separated\n"
    "; Default:\n"
    "Join =\n"
    "\n"
    "; Hub server for playing over the internet without port forwarding: hubs you create are listed there, and\n"
    "; Search Hubs shows its hubs next to the LAN's. host or host:port (default port 39510).\n"
    "; Empty: use the default server. Off: no internet hubs.\n"
    "; Default:\n"
    "Server =\n"
    "\n"
    "; Matchmaking key: hubs are only seen by players with the same key, so friends who all enter the same key\n"
    "; only see each other's hubs. Empty: public, your hubs are seen by (and you see) everyone without a key.\n"
    "; Default:\n"
    "Key =\n"
    "\n"
    "; Direct = On: in an internet hub, your game and the host's send their packets straight to each other when both\n"
    "; routers let them (the hub server helps them find each other), for a lower ping; else they go through the hub\n"
    "; server. Direct means the other player's game sees your IP address (as on the Switch). Off: always through the hub\n"
    "; server, nobody sees your address. Both ends need it On for a direct connection.\n"
    "; Default: On\n"
    "Direct = On\n"
    "\n"
    "; FriendRequests = On: players can send you friend requests (you accept or reject them in the settings menu), and\n"
    "; the other players in your hub see your friend code to add you. A request you reject stays rejected until the\n"
    "; game restarts, unless you add that player yourself. Off: no requests and your code isn't shared in hubs; you can\n"
    "; still add friends by their code. Your friend code and friends list are kept in the save folder, not here.\n"
    "; Default: On\n"
    "FriendRequests = On\n"
    "\n"
    "; FriendOnlineNotices = On: a notice when one of your friends comes online.\n"
    "; Default: Off\n"
    "FriendOnlineNotices = Off\n"
    "\n"
    "; FriendHubNotices = On: a notice when one of your friends opens a hub. The Friends tab still shows who is hosting.\n"
    "; Default: Off\n"
    "FriendHubNotices = Off\n"
    "\n"
    "; Crossplay is automatic: RyuServers/RyuHost enable Ryujinx players, RoomServer/RoomHost enable suyu-family rooms.\n"
    "; Set both to share one hub; leave the addresses empty to stay on native/local hubs only. Use the same MHGU 1.4.0.\n"
    "\n"
    "; RyuLdn server addresses, host[:port], separated by commas. Default port: 30456. Leave empty when only running the built-in server. Use a server that allows your client.\n"
    "; Default: \n"
    "RyuServers =\n"
    "\n"
    "; Run a RyuLdn server on this device for Ryujinx players. Other players use this device address and RyuPort as their LDN server. Internet connections need port forwarding or a shared VPN.\n"
    "; Default: Off\n"
    "RyuHost = Off\n"
    "\n"
    "; TCP port for the built-in RyuLdn server. Between 1 and 65535.\n"
    "; Default: 30456\n"
    "RyuPort = 30456\n"
    "\n"
    "; RyuLdn lobby passphrase. Empty means public. For a private lobby use Ryujinx- followed by eight hexadecimal digits and use the same passphrase on every client.\n"
    "; Default: \n"
    "RyuPassword =\n"
    "\n"
    "; suyu-compatible room server address, host[:port] or [IPv6]:port. Default port: 24872. Empty uses no remote room; RoomHost can run one on this device.\n"
    "; Default: \n"
    "RoomServer =\n"
    "\n"
    "; Run a suyu-compatible room on this device for suyu, yuzu, Eden or Citron clients with multiplayer support. Other players use this device address and RoomPort. Internet connections need port forwarding or a shared VPN.\n"
    "; Default: Off\n"
    "RoomHost = Off\n"
    "\n"
    "; Port for the built-in room server. Between 1 and 65535.\n"
    "; Default: 24872\n"
    "RoomPort = 24872\n"
    "\n"
    "; Name used for the built-in room and when joining a room.\n"
    "; Default: MHGU\n"
    "RoomName = MHGU\n"
    "\n"
    "; Room password. Empty allows joining without a password. Every player must use the same password.\n"
    "; Default: \n"
    "RoomPassword =\n"
    "\n"
    "; Sync small monsters between players in multiplayer. Everyone in the hunt should use the same setting.\n"
    "; Default: On\n"
    "SyncSmallMonsters = On\n"
    "\n"
    "; Experimental. Your hits on large monsters (melee, bows and bowguns) count as you saw them land, even if your hunter\n"
    "; missed on the screen of the player running the monster. Works when that player has it on too, and has no effect\n"
    "; otherwise. Emulator players in a crossplay hub need the Lag Compensation Forge plugin for it.\n"
    "; Default: On\n"
    "LagCompensation = On\n"
    "\n"
    "; Clearing an Urgent quest posted by someone else also counts for you, if you have unlocked it yourself. The\n"
    "; original game only counts it for the hunter who posted it. This only changes your own save, the others in the\n"
    "; quest have their own setting.\n"
    "; Default: On\n"
    "ShareUrgentCredit = On\n"
    "\n"
    "; Clearing a Deviant (Special Permit) quest posted by someone else also counts for you, if you have\n"
    "; unlocked it yourself, so the next level unlocks as if you had posted it. The original game only counts\n"
    "; it for the hunter who posted it. This only changes your own save, the others in the quest have their\n"
    "; own setting.\n"
    "; Default: On\n"
    "ShareDeviantCredit = On\n"
    "\n"
    "[Monster HP]\n"
    "; Playercount-specific HP multipliers for monsters in Hub quests.\n"
    "; Only affects large monster health.\n"
    "; When joining a hub, the host's scaling settings are always used.\n"
    "; From 0.5 to 10.\n"
    "; Default: 1.0\n"
    "1Player = 1.0\n"
    "2Players = 1.0\n"
    "3Players = 1.0\n"
    "4Players = 1.0\n"
    "\n"
    "; (Optional: quest-specific HP multipliers go here. Comma-separated per playercount, 1 line per quest. Example:)\n"
    "; Quest10107 = 1.0, 1.0, 1.0, 1.0\n"
    "\n"
    "[Village Quests]\n"
    "; Press L/R in the Hub while selecting a quest to swap to the Village Quest list instead, letting you play Village quests in multiplayer.\n"
    "; Default: On\n"
    "VillageQuestsInHub = On\n"
    "\n"
    "; When playing a Village Quest from the Hub, first multiply the monster HP by this amount.\n"
    "; This amount is then scaled again by the [Monster HP] settings.\n"
    "; From 1 to 10.\n"
    "; Default: 1.5\n"
    "HubHP = 1.5\n"
    "\n"
    "[Quest Rewards]\n"
    "; At the end of a quest, press and hold A on the Reward Box (Send to the Item Box option) to rapidly send items one-by-one, similar to World/Rise/Wilds.\n"
    "; Default: On\n"
    "HoldASend = On\n"
    "\n"
    "[Discord]\n"
    "; Show what you're doing in the game on your Discord profile (Discord must be running on this computer):\n"
    "; where you are, the quest's monsters and how many hunters are with you\n"
    "; Default: On\n"
    "RichPresence = On\n"
    "\n"
    "; Show your hunter's name and Hunter Rank there too\n"
    "; Default: On\n"
    "ShowHunter = On\n"
    "\n"
    "[Bonus Content]\n"
    "; If enabled, the free online downloadable content (Event Quests, item packs, Palicoes) are automatically copied from the provided savegame inside the `bonus/` folder into your own savegame.\n"
    "; This only happens if your savegame hasn't received any downloadable content yet. A change counts the next time\n"
    "; the game opens the save file.\n"
    "; Default: On\n"
    "BonusContent = On\n"
    "\n"
    "[Audio]\n"
    "; Volume of the whole game\n"
    "; Between 0 (mute) and 100\n"
    "; Default: 100\n"
    "Volume = 100\n"
    "\n"
    "; Mute the game while its window is in the background (not focused)\n"
    "; Default: Off\n"
    "MuteInBackground = Off\n"
    "\n"
    "; Speakers: Stereo, or 5.1 (front left / right, center, subwoofer, rear left / right) for a surround system.\n"
    "; The game mixes its sound in 5.1 either way; Stereo folds it down to two channels.\n"
    "; Default: Stereo\n"
    "Output = Stereo\n"
    "\n"
    "; Playback device, by its name as the settings menu lists it (\"Speakers (Realtek(R) Audio)\"...): always that\n"
    "; device, no sound while it is unplugged. Empty or Default: the system's default device, followed when it changes.\n"
    "; Default: empty\n"
    "Device =\n"
    "\n"
    "; The echo of caves and rooms (the game's reverb). Off: the sound is dry, and a weak phone's processor does less\n"
    "; Default: On\n"
    "Reverb = On\n"
    "\n"
    "[Voice]\n"
    "; Talk to the other hunters in a hunt, if their game has voice chat on too\n"
    "; Off, Always (the microphone is open for the whole hunt), PushToTalk (it is open while you hold the voice key)\n"
    "; Default: Off\n"
    "VoiceChat = Off\n"
    "\n"
    "; How loud the other hunters hear you, in percent\n"
    "; Between 0 (silent) and 100\n"
    "; Default: 100\n"
    "MicVolume = 100\n"
    "\n"
    "; How loud you hear the other hunters, in percent. Doubled, as in MHXX: 50 is the game's own sound's level\n"
    "; Between 0 (silent) and 100\n"
    "; Default: 70\n"
    "VoiceVolume = 70\n"
    "\n"
    "; Turn down the room's echo and steady background noise on your microphone. It uses a little more of the processor\n"
    "; Default: Off\n"
    "NoiseSuppression = Off\n"
    "\n"
    "[Application]\n"
    "; The game stops while the app is in the background (a phone: another app or the home screen), so it uses no\n"
    "; battery there; it goes on where it was when you come back\n"
    "; Default: On\n"
    "PauseInBackground = On\n"
    "\n"
    "; Ask before the game window closes (closing does not save the game)\n"
    "; Default: On\n"
    "ConfirmExit = On\n"
    "\n"
    "; Language of the settings menu (F1, or Minus + Plus on a controller)\n"
    "; English, Spanish, Simplified Chinese\n"
    "; Default: English\n"
    "Language = English\n"
    "\n"
    "; Button icons in the settings menu\n"
    "; Xbox, Switch, PlayStation\n"
    "; Default: Xbox\n"
    "ButtonIcons = Xbox\n"
    "\n"
    "; Colours of the settings menu\n"
    "; Gold, Blue, Hunter\n"
    "; Default: Hunter\n"
    "Theme = Hunter\n"
    "\n"
    "; Size of the settings menu, in percent\n"
    "; Between 50 and 200\n"
    "; Default: 100\n"
    "MenuScale = 100\n"
    "\n"
    "; What mhgu-relink-updater does when it is started: check GitHub for a newer release and ask before installing it,\n"
    "; install it without asking, or only start the game. Starting mhgu-relink itself never checks or updates.\n"
    "; Ask, Auto, Off\n"
    "; Default: Ask\n"
    "Updates = Ask\n"
    "\n"
    "; PC only. The folder the save is kept in (the one that holds save_0), for example on another drive or in a synced\n"
    "; folder. Empty: the default Saves folder (%APPDATA%\\Saves on Windows, ~/.local/share/Saves on Linux).\n"
    "; Your save is not moved: copy save_0 there yourself. Takes effect at the next start\n"
    "SaveLocation =\n"
    "\n"
    "[Save Backups]\n"
    "; Each time the game saves, a copy of save_0's files goes in a folder named after the date and time.\n"
    "; To restore one, close the game and copy its files into save_0. Off: no backups (those made stay)\n"
    "; Default: On\n"
    "Backups = On\n"
    "\n"
    "; How many backups are kept: past this many, the oldest is deleted\n"
    "; Between 1 and 100\n"
    "; Default: 10\n"
    "BackupsKept = 10\n"
    "\n"
    "; PC only. The folder the save backups go in. Empty means: a backups folder in the save folder, beside save_0.\n"
    "; Takes effect at the next start\n"
    "BackupLocation =\n"
    "\n"
    "[Android]\n"
    "; Android only. A folder that holds save_0, for syncing with other devices. Empty: Saves/ in the selected files folder\n"
    "; folder. Set it with Save folder in the settings menu (Android tab): the app needs Android's \"All files access\"\n"
    "; to use a folder outside its own. Takes effect at the next start\n"
    "SaveFolder =\n"
    "\n"
    "; Android only. The folder holding the game's exefs and romfs folders, used where it is (for example on a USB drive or SD\n"
    "; card), so they don't have to fit in the app's own folder. Empty: the data folder in the app's own folder. Set it with\n"
    "; Game files folder in the settings menu (Android tab): the app needs Android's \"All files access\". Takes effect at the next start\n"
    "GameFolder =\n"
    "\n"
    "[Dual Screen]\n"
    "; MHXX's bottom screen on a second display (a dual-screen handheld, or another monitor on PC).\n"
    "; Default: Off\n"
    "SecondDisplay = Off\n"
    "\n"
    "; The bottom screen's panels, as MHXX's Panel Customize places them on its 4 x 3 grid: name@column,row, columns 0..3\n"
    "; from the left, rows 0..2 from the top. arts3v 2x3, arts3h 4x1, map 2x2, itembar 2x1, status 4x1, palico 4x1,\n"
    "; target 2x1, dpad 2x2.\n"
    "; Default: " BOTTOM_PANELS_DEFAULT "\n"
    "Panels = " BOTTOM_PANELS_DEFAULT "\n"
    "\n"
    "; What the bottom screen shows under its panels: Dark, Black, Wallpaper (a picture of your own: below)\n"
    "; Default: Dark\n"
    "Background = Dark\n"
    "\n"
    "; The wallpaper: a 24-bit BMP in the wallpapers folder, scaled to cover the screen. Empty: each BMP in turn, 30 s each\n"
    "; Default: (empty)\n"
    "Wallpaper =\n";

void config_path(char *buf, size_t size) {
    const char *e = getenv("MHGU_CONFIG");
    if (e && *e) { snprintf(buf, size, "%s", e); return; }
    // Started on its own the game runs in its folder (or MHGU_HOME: main.c), where mhgurecomp.ini lives. A
    // package install runs from its own (root owned) folder instead, so a settings change could not be saved
    // ("Cannot create a temporary settings file"): fall back to the user's config folder.
    if (access(".", W_OK) != 0) {
        const char *base = getenv("XDG_CONFIG_HOME");
        char dir[900];
        if (base && *base) {
            snprintf(dir, sizeof dir, "%s/MHGURecomp", base);
        } else if ((base = getenv("HOME")) && *base) {
            snprintf(dir, sizeof dir, "%s/.config/MHGURecomp", base);
        } else {
            snprintf(buf, size, "mhgurecomp.ini");
            return;
        }
        mkdir(dir, 0755);
        snprintf(buf, size, "%s/mhgurecomp.ini", dir);
        return;
    }
    snprintf(buf, size, "mhgurecomp.ini");
}

// lower case, spaces and '_' / '-' removed: "Borderless Window" == "borderlesswindow"
static void squash(char *s) {
    char *d = s;
    for (; *s; s++) if (!isspace((unsigned char)*s) && *s != '_' && *s != '-') *d++ = (char)tolower((unsigned char)*s);
    *d = 0;
}

static bool parse_size(const char *v, int *w, int *h) {
    int a, b;
    char x;
    if (sscanf(v, "%d %c %d", &a, &x, &b) != 3 || (x != 'x' && x != 'X' && x != '*')) return false;
    if (a < 320 || b < 180 || a > 16384 || b > 16384) return false;
    *w = a, *h = b;
    return true;
}

// [Monster HP] factors: "0.6", "0.6x", or a comma separated list of up to four (squashed: no spaces). The count read,
// 0 when one is not a number. One outside HP_SCALE_MIN..HP_SCALE_MAX is brought to the nearer end (older versions
// took 0.05-20, so a file may hold such a value).
static int parse_factors(const char *v, float f[4]) {
    int n = 0;
    while (*v && n < 4) {
        char *end;
        float x = strtof(v, &end);
        if (end == v || !isfinite(x)) return 0;
        f[n++] = hp_clamp(x, HP_SCALE_MIN);
        v = end + (*end == 'x');
        if (*v == ',') v++;
        else if (*v) return 0;
    }
    return *v ? 0 : n;
}

// A 3D camera's aspect (tools/gen.py PATCHES: the three callers of the perspective matrix that load a camera's). One
// made for the screen (16:9) gets the picture's shape. On a picture narrower than 16:9 (16:10), a model preview's camera
// (the Smithy's, made for its box in the HUD) has the shape of that box stretched to the taller picture: the renderer
// (nvn/vulkan/exec.c ui_preview_map) records the shapes of the preview boxes it drew, and a camera of one of those shapes
// gets the box's 16:9 shape instead, so the model is as big and as wide as at 16:9 (the renderer draws it in a box of
// that shape, g_preview_cam_present says it can). Any other camera keeps its aspect.
volatile float g_preview_box_aspect[4];
volatile uint64_t g_preview_box_present[4], g_preview_cam_present;
float camera_aspect(float a) {
    if (a > 1.77f && a < 1.786f) return g_render_aspect;
    if (g_render_aspect >= 16.0f / 9.0f - 0.01f) return a;
    for (int i = 0; i < 4; i++)
        if (g_preview_box_present[i] + 30 >= g_present_count && fabsf(a / g_preview_box_aspect[i] - 1.0f) < 0.001f) {
            g_preview_cam_present = g_present_count;
            return a * (16.0f / 9.0f) / g_render_aspect;
        }
    return a;
}

// The vertical field of view (radians) a camera of this aspect gets (tools/gen.py PATCHES: the three callers of the
// perspective matrix that load a camera's). One made for the screen (its 16:9 aspect replaced with g_render_aspect)
// gets the FOV factor and, on a picture narrower than 16:9 (16:10), the height that keeps 16:9's width (Vert+): more
// above and below instead of less to the sides. Other cameras keep their own.
float camera_fovy(float fovy, float aspect) {
    // (a small 3D picture's size is rounded to whole pixels: its shape can be 0.9% off the screen's - FSR Ultra
    // Performance at 1280x720 is 426x118 - and that camera is still the screen's; 0.5% covers the rounding)
    if (fabsf(aspect / g_render_aspect - 1.0f) > 0.005f && aspect != (float)g_render_size[0] / (float)g_render_size[1])
        return fovy;
    fovy *= config_live_fov();
    if (aspect < 16.0f / 9.0f) fovy = 2.0f * atanf(tanf(fovy * 0.5f) * (16.0f / 9.0f) / aspect);
    return fovy;
}

// Town NPCs (uLobbyNpc: villages, Hubs) fade in within a distance from the game's table (2500 units, 1800 for some)
// and out beyond it; tools/gen.py PATCHES hands its square here. [Graphics] DrawDistance scales it, 0 is no limit.
float npc_fade_dist2(float d2) {
    float m = config_live_draw_distance();
    return m > 0 ? d2 * m * m : FLT_MAX;
}

// A picture shape: "Auto" (0), "21:9" / "21/9", or a number (0.5 .. 10).
static bool parse_aspect(const char *v, float *out) {
    float n, d, a;
    char sep, *end;
    if (!strcasecmp(v, "auto")) { *out = 0; return true; }
    if (sscanf(v, "%f %c %f", &n, &sep, &d) == 3 && (sep == ':' || sep == '/') && n > 0 && d > 0) {
        a = n / d;
    } else {
        a = strtof(v, &end);
        if (end == v || *end) return false;
    }
    if (a < 0.5f || a > 10.0f) return false;
    *out = a;
    return true;
}

// ---- the settings of the file (config.h ConfigSetting): one row each, in the file's order
// config_validate's messages (settings_locale.h has them in Spanish; tests/test_settings_locale.py checks)
#define ERR_SIZE "Resolution must be Desktop/Auto or 320x180 to 16384x16384."
#define ERR_ASPECT "Aspect ratio must be Auto or between 0.5 and 10."
#define ERR_VIEW "FOV must be 0.5-2.0 and mouse sensitivity 0.1-10."
#define ERR_MISC "Invalid frame cap, anti-aliasing, controller, HUD or volume setting."
#define ERR_COMBO_NAME "Invalid combined button name (one line, no ';' or '#')."
#define ERR_TOGGLE "Invalid On/Off value."
#define ERR_FSR "Invalid FSR quality, provider, sharpness or reactive mask."
#define ERR_NET "Invalid port or Join address list (no newlines, ';' or '#')."
#define ERR_SERVER "Invalid hub server or matchmaking key (no newlines, ';' or '#')."
#define ERR_XP "Invalid crossplay port, server, room name or password (no newlines, ';' or '#')."
#define ERR_HP "HP factors must be 0.5-10."
#define ERR_VILLAGE "Invalid village HP or quest override count."
#define ERR_MOUSE "Mouse sensitivity must be 0.1-10 and smoothing 0-0.9."
#define ERR_CONFIRM "Invalid menu confirmation policy."
#define ERR_SCALE "Invalid interface scale."
#define ERR_ICONS "Invalid button icon layout."
#define ERR_LANGUAGE "Invalid menu language."
#define ERR_UPDATES "Invalid update setting."
#define ERR_DRAW "Draw distance must be 0-10 (0: no limit)."
#define ERR_HDR "Invalid HDR setting."
#define ERR_KEYS "Invalid keybind."
#define ERR_FOLDER "Invalid save folder (one line, no ';' or '#')."
#define ERR_BACKUPS "Backups to keep must be 1-100."
#define ERR_BACKUP_FOLDER "Invalid backup folder (one line, no ';' or '#')."
#define ERR_GAME_FOLDER "Invalid game files folder (one line, no ';' or '#')."
#define ERR_PANELS "Invalid bottom screen panel list (one line, no ';' or '#')."
#define ERR_WALLPAPER "Invalid wallpaper file name (one line, no ';' or '#')."
#define F(x) offsetof(Config, x)
#define ON_OFF(section, key, field, restart) {section, key, SET_BOOL, F(field), 0, 0, 0, NULL, NULL, restart, ERR_TOGGLE}
#define KEYS(key, bind) {"Keybinds", key, SET_KEYS, F(binds[bind]), 0, 0, 0, NULL, NULL, false, ERR_KEYS}
static const int anchor_values[] = {UI_CENTER, UI_21_9, UI_32_9, UI_EDGES}, msaa_values[] = {1, 2, 4, 8},
                 aniso_values[] = {1, 2, 4, 8, 16};
const ConfigSetting g_settings[] = {
    {"Display", "Mode", SET_CHOICE, F(display_mode), 0, 0, 0,
     "Windowed|window,Fullscreen|exclusive|exclusivefullscreen,Borderless|borderless*", NULL, true, ERR_SIZE},
    {"Display", "Resolution", SET_SIZE, F(width), F(height), 0, 0, "Desktop|auto", NULL, true, ERR_SIZE},
    {"Display", "RenderResolution", SET_SIZE, F(render_w), F(render_h), 0, 0, "Auto", NULL, true, ERR_SIZE},
    {"Display", "RenderScale", SET_INT, F(render_scale), 0, 10, 100, NULL, NULL, true, ERR_SIZE},
    {"Display", "HUDSize", SET_INT, F(hud_size), 0, 60, 100, NULL, NULL, false, ERR_SIZE},
    {"Display", "AspectRatio", SET_ASPECT, F(aspect_ratio), 0, 0.5f, 10.0f, NULL, NULL, true, ERR_ASPECT},
    {"Display", "FOV", SET_FLOAT, F(fov), 0, 0.5f, 2.0f, NULL, NULL, false, ERR_VIEW},
    {"Display", "UIAnchor", SET_CHOICE, F(ui_anchor), 0, 0, 0, "Center|1|16:9,21:9|2,32:9|3,Edges", anchor_values, true,
     ERR_MISC},
    ON_OFF("Display", "FillScreen", fill_screen, true),
    {"Anti-aliasing", "MSAA", SET_CHOICE, F(msaa), 0, 0, 0, "Off|none|0|1|1x,2x|2,4x|4,8x|8", msaa_values, false, ERR_MISC},
    ON_OFF("Anti-aliasing", "FXAA", fxaa, false),
    {"Anti-aliasing", "FXAAMode", SET_CHOICE, F(fxaa_mode), 0, 0, 0, "Original,3_11", NULL, false, ERR_MISC},
    ON_OFF("Upscaler", "FSR", fsr, true),
    {"Upscaler", "Upscaler", SET_CHOICE, F(fsr_upscaler), 0, 0, 0, "FSR3|fsr3.1|3,FSR4|4", NULL, true, ERR_FSR},
    {"Upscaler", "FSRQuality", SET_CHOICE, F(fsr_quality), 0, 0, 0,
     "NativeAA|native|aa,Quality,Balanced,Performance,UltraPerformance|ultraperf", NULL, true, ERR_FSR},
    {"Upscaler", "Sharpness", SET_FLOAT, F(fsr_sharpness), 0, 0.0f, 1.0f, NULL, NULL, false, ERR_FSR},
    ON_OFF("Upscaler", "ObjectMotion", fsr_objmotion, true),
    {"Upscaler", "Reactive", SET_FLOAT, F(fsr_reactive), 0, 0.0f, 1.0f, NULL, NULL, false, ERR_FSR},
    ON_OFF("Upscaler", "AnimSurf", fsr_animsurf, true),
    {"Graphics", "DrawDistance", SET_FLOAT, F(draw_distance), 0, 0.0f, 10.0f, NULL, NULL, false, ERR_DRAW},
    {"Graphics", "AnisotropicFiltering|Anisotropy|AF", SET_CHOICE, F(aniso), 0, 0, 0, "Off|none|0|1|1x,2x|2,4x|4,8x|8,16x|16",
     aniso_values, false, ERR_MISC},
    {"Performance", "StatsX", SET_FLOAT, F(stats_x), 0, 0.0f, 1.0f, NULL, NULL, false, ERR_MISC},
    {"Performance", "StatsY", SET_FLOAT, F(stats_y), 0, 0.0f, 1.0f, NULL, NULL, false, ERR_MISC},
    ON_OFF("Graphics", "SmoothGradients", smooth_gradients, false),
    ON_OFF("Graphics", "FixKerning", fix_kerning, false),
    ON_OFF("Graphics", "FixWalkCycle", fix_walk_cycle, true),
    ON_OFF("Graphics", "BoldText", bold_text, false),
    ON_OFF("Graphics", "CompatibilityMode", compat_mode, true),
    ON_OFF("Graphics", "NoWriteWatch", no_write_watch, true),
    ON_OFF("HDR", "HDR", hdr, false),
    {"HDR", "PeakBrightness", SET_FLOAT, F(hdr_peak), 0, 80.0f, 10000.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "GameBrightness", SET_FLOAT, F(hdr_game), 0, 48.0f, 500.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "UIBrightness", SET_FLOAT, F(hdr_ui), 0, 48.0f, 500.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "ToneMapper", SET_CHOICE, F(hdr_tonemap), 0, 0, 0, "Vanilla|sdr,None|off|untonemapped,RenoDRT|reno|neutwo", NULL, false, ERR_HDR},
    {"HDR", "GammaCorrection", SET_CHOICE, F(hdr_gamma), 0, 0, 0, "Off|srgb,2.2|22|gamma22,BT.1886|bt1886|2.4|24", NULL, false, ERR_HDR},
    {"HDR", "Exposure", SET_FLOAT, F(hdr_exposure), 0, 0.0f, 2.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Highlights", SET_FLOAT, F(hdr_highlights), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Shadows", SET_FLOAT, F(hdr_shadows), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Contrast", SET_FLOAT, F(hdr_contrast), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Saturation", SET_FLOAT, F(hdr_saturation), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "HighlightSaturation", SET_FLOAT, F(hdr_highlight_saturation), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Flare", SET_FLOAT, F(hdr_flare), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    {"HDR", "Bloom", SET_FLOAT, F(hdr_bloom), 0, 0.0f, 100.0f, NULL, NULL, false, ERR_HDR},
    ON_OFF("HDR", "UnclampedScene", hdr_scene, false),
    ON_OFF("HDR", "Analysis", hdr_analysis, false),
    {"HDR", "HDRFormat", SET_CHOICE, F(hdr_format), 0, 0, 0, "Auto,HDR10|pq,scRGB|fp16", NULL, false, ERR_HDR},
    {"Performance", "FPS|FrameRate", SET_INT, F(fps), 0, 30, 240, NULL, NULL, false, ERR_MISC},
    ON_OFF("Performance", "ShowFPS", show_fps, false),
    {"Performance", "ShowBattery", SET_CHOICE, F(show_battery), 0, 0, 0, "Off,WithFPS,ByItself", NULL, false, ERR_MISC},
    ON_OFF("Performance", "VSync", vsync, false),
    ON_OFF("Performance", "ShaderPrewarm", shader_prewarm, true),
    {"Performance", "LowEnd", SET_CHOICE, F(low_end), 0, 0, 0, "Off|false|no|0,On|true|yes|1,Toaster|tostadora|2,Brick|ladrillo|3", NULL, true,
     ERR_MISC},
    ON_OFF("Performance", "ShadowsOn", shadows, false),
    ON_OFF("Performance", "GrassOn", draw_grass, false),
    {"Graphics", "UpscaleFilter", SET_CHOICE, F(upscale_filter), 0, 0, 0, "Smooth|linear|0,Sharp|nearest|1", NULL, false, ERR_MISC},
    ON_OFF("Performance", "Effects", effects, false),
    ON_OFF("Graphics", "FullTextures", full_textures, true),
    ON_OFF("Performance", "BloomOn", bloom, false),
    {"Performance", "AdrenoFix", SET_CHOICE, F(adreno_fix), 0, 0, 0, "Auto,Off", NULL, true, ERR_MISC},
    ON_OFF("Performance", "ShowStats", show_stats, false),
    ON_OFF("Performance", "LoadingIndicator", loading_indicator, true),  // (ini only: not in the settings menu)
    {"Controls", "FaceButtons", SET_CHOICE, F(face_buttons), 0, 0, 0, "Position|positional|nintendo,Label|labels|xbox",
     NULL, false, ERR_MISC},
    {"Controls", "LeftStickDeadzone", SET_INT, F(stick_deadzone[0]), 0, 0, 90, NULL, NULL, false, ERR_MISC},
    {"Controls", "RightStickDeadzone", SET_INT, F(stick_deadzone[1]), 0, 0, 90, NULL, NULL, false, ERR_MISC},
    {"Controls", "CameraKeySpeed", SET_INT, F(camera_key_speed), 0, 10, 720, NULL, NULL, false, ERR_MISC},
    ON_OFF("Controls", "StickCameraSmoothing", stick_camera_smoothing, false),
    {"Controls", "MenuConfirm", SET_CHOICE, F(menu_confirm), 0, 0, 0, "Original,South,East", NULL, false, ERR_CONFIRM},
    ON_OFF("Controls", "BackgroundInput", background_input, false),
    ON_OFF("Controls", "KeyboardPrompts", kbm_prompts, false),
    {"Controls", "PromptIcons", SET_CHOICE, F(prompt_icons), 0, 0, 0, "Switch,Xbox,PlayStation", NULL, false, ERR_ICONS},
    ON_OFF("Controls", "MenuChord", menu_chord, false),
    ON_OFF("Controls", "TitleBackExit", title_back_exit, false),
    {"Controls", "ComboInputWindow", SET_CHOICE, F(combo_window), 0, 0, 0, "Lenient,Strict", NULL, false, ERR_MISC},
    {"Controls", "ChatKey", SET_TEXT, F(chat_key), sizeof g_config.chat_key, 0, 0, NULL, NULL, false, ERR_MISC},
    {"Controls", "PauseKey", SET_TEXT, F(pause_key), sizeof g_config.pause_key, 0, 0, NULL, NULL, false, ERR_MISC},
    {"Mouse", "MouseSensitivity", SET_FLOAT, F(mouse_sensitivity), 0, 0.1f, 10.0f, NULL, NULL, false, ERR_VIEW},
    {"Mouse", "MouseSensitivityY", SET_FLOAT, F(mouse_sensitivity_y), 0, 0.1f, 10.0f, NULL, NULL, false, ERR_MOUSE},
    ON_OFF("Mouse", "MouseInvertY", mouse_invert_y, false),
    {"Mouse", "MouseSmoothing", SET_FLOAT, F(mouse_smoothing), 0, 0.0f, 0.9f, NULL, NULL, false, ERR_MOUSE},
    {"Mouse", "MouseCapture", SET_CHOICE, F(mouse_capture), 0, 0, 0, "Click,Hunt", NULL, false, ERR_MISC},
    ON_OFF("Mouse", "MenuMouse", menu_mouse, false),
    ON_OFF("Mouse", "MouseInput", mouse_input, false),
    ON_OFF("Controls", "PhoneRumble", phone_rumble, false),
    ON_OFF("Controls", "LockOn", lock_on, false),
    ON_OFF("Controls", "PersistentLockOn", persistent_lock_on, false),
    {"Touch", "Controls", SET_CHOICE, F(touch_controls), 0, 0, 0, "Auto,On,Off", NULL, false, ERR_MISC},
    {"Touch", "MoveHUD", SET_CHOICE, F(touch_hud), 0, 0, 0, "Off,On", NULL, false, ERR_MISC},
    ON_OFF("Touch", "SimpleHeavy", simple_touch_enabled[0], false),
    ON_OFF("Touch", "SimpleLight", simple_touch_enabled[1], false),
    ON_OFF("Touch", "SimpleBow", simple_touch_enabled[2], false),
    ON_OFF("Touch", "SimpleProwlerRanged", simple_touch_enabled[3], false),
    ON_OFF("Touch", "ComboSimultaneous", touch_combo_simultaneous, false),
    {"Touch", "SimpleHeavyDelay", SET_INT, F(simple_touch_delay[0]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleLightDelay", SET_INT, F(simple_touch_delay[1]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleBowDelay", SET_INT, F(simple_touch_delay[2]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleProwlerRangedDelay", SET_INT, F(simple_touch_delay[3]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleHeavyDistance", SET_INT, F(simple_touch_distance[0]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleLightDistance", SET_INT, F(simple_touch_distance[1]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleBowDistance", SET_INT, F(simple_touch_distance[2]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleProwlerRangedDistance", SET_INT, F(simple_touch_distance[3]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    ON_OFF("Touch", "AutoR", touch_auto_r, false),
    ON_OFF("Touch", "FloatingStick", touch_floating, false),
    ON_OFF("Touch", "ShowAttacks", touch_show[TB_ATTACKS], false),
    ON_OFF("Touch", "ShowDodge", touch_show[TB_DODGE], false),
    ON_OFF("Touch", "ShowGuard", touch_show[TB_GUARD], false),
    ON_OFF("Touch", "ShowSheathe", touch_show[TB_SHEATHE], false),
    ON_OFF("Touch", "ShowPlus", touch_show[TB_PLUS], false),
    ON_OFF("Touch", "ShowMinus", touch_show[TB_MINUS], false),
    ON_OFF("Touch", "ShowDpad", touch_show[TB_DPAD], false),
    ON_OFF("Touch", "ShowL", touch_show[TB_L], false),
    ON_OFF("Touch", "ShowZL", touch_show[TB_ZL], false),
    ON_OFF("Touch", "ShowZR", touch_show[TB_ZR], false),
    ON_OFF("Touch", "ShowMenuZL", touch_show[TB_MENU_ZL], false),
    ON_OFF("Touch", "ShowMenuZR", touch_show[TB_MENU_ZR], false),
    ON_OFF("Touch", "ShowL3", touch_show[TB_L3], false),
    ON_OFF("Touch", "ShowR3", touch_show[TB_R3], false),
    ON_OFF("Touch", "ShowStick", touch_show[TB_STICK], false),
    ON_OFF("Touch", "ShowRanged", touch_show[TB_RANGED], false),
    ON_OFF("Touch", "ShowFire", touch_show[TB_FIRE], false),
    ON_OFF("Touch", "ShowSecond", touch_show[TB_SECOND], false),
    ON_OFF("Touch", "ShowAim", touch_show[TB_AIM], false),
    ON_OFF("Touch", "ShowRangedSpecial", touch_show[TB_RSPECIAL], false),
    ON_OFF("Touch", "ShowAmmo", touch_show[TB_AMMO], false),
    ON_OFF("Touch", "ShowItemArrows", touch_show[TB_ITEM_ARROWS], false),
#define COMBO(n) {"Touch", "Combo" #n, SET_TEXT, F(touch_combo[n - 1]), sizeof g_config.touch_combo[0], 0, 0, NULL, NULL, false, ERR_MISC}, \
    {"Touch", "Combo" #n "Pad", SET_CHOICE, F(touch_combo_pad[n - 1]), 0, 0, 0, \
     "None,L3,R3,Minus,Guide,Misc,Paddle1,Paddle2,Paddle3,Paddle4,Touchpad", NULL, false, ERR_MISC}, \
    {"Touch", "Combo" #n "Name", SET_TEXT, F(touch_combo_name[n - 1]), sizeof g_config.touch_combo_name[0], 0, 0, NULL, NULL, false, ERR_COMBO_NAME}
    COMBO(1), COMBO(2), COMBO(3), COMBO(4), COMBO(5), COMBO(6),
#define WEAPON_COMBO(profile, name, n) {"Touch", name "Combo" #n, SET_TEXT, F(touch_weapon_combo[profile][n - 1]), sizeof g_config.touch_weapon_combo[0][0], 0, 0, NULL, NULL, false, ERR_MISC}, \
    {"Touch", name "Combo" #n "Pad", SET_CHOICE, F(touch_weapon_combo_pad[profile][n - 1]), 0, 0, 0, \
     "None,L3,R3,Minus,Guide,Misc,Paddle1,Paddle2,Paddle3,Paddle4,Touchpad", NULL, false, ERR_MISC}
#define WEAPON_COMBOS(profile, name) WEAPON_COMBO(profile, name, 1), WEAPON_COMBO(profile, name, 2), \
    WEAPON_COMBO(profile, name, 3), WEAPON_COMBO(profile, name, 4), WEAPON_COMBO(profile, name, 5), WEAPON_COMBO(profile, name, 6)
    WEAPON_COMBOS(0, "GreatSword"), WEAPON_COMBOS(1, "SwordShield"), WEAPON_COMBOS(2, "Hammer"),
    WEAPON_COMBOS(3, "Lance"), WEAPON_COMBOS(4, "HeavyBowgun"), WEAPON_COMBOS(5, "LightBowgun"),
    WEAPON_COMBOS(6, "LongSword"), WEAPON_COMBOS(7, "SwitchAxe"), WEAPON_COMBOS(8, "Gunlance"),
    WEAPON_COMBOS(9, "Bow"), WEAPON_COMBOS(10, "DualBlades"), WEAPON_COMBOS(11, "HuntingHorn"),
    WEAPON_COMBOS(12, "InsectGlaive"), WEAPON_COMBOS(13, "ChargeBlade"), WEAPON_COMBOS(14, "Prowler"),
    WEAPON_COMBOS(15, "Melee1"), WEAPON_COMBOS(16, "Melee2"), WEAPON_COMBOS(17, "Melee3"),
    WEAPON_COMBOS(18, "RangedLayout"),
    WEAPON_COMBOS(TOUCH_UNIVERSAL_PROFILE, "Universal"),
#undef WEAPON_COMBOS
#undef WEAPON_COMBO
    {"Touch", "CameraSpeed", SET_FLOAT, F(touch_camera), 0, 0.2f, 5.0f, NULL, NULL, false, ERR_VIEW},
    {"Touch", "Opacity", SET_FLOAT, F(touch_opacity), 0, 0.2f, 1.0f, NULL, NULL, false, ERR_VIEW},
    ON_OFF("Touch", "Vibration", touch_vibration, false),
    KEYS("MoveUp", BIND_MOVE_UP), KEYS("MoveDown", BIND_MOVE_DOWN), KEYS("MoveLeft", BIND_MOVE_LEFT),
    KEYS("MoveRight", BIND_MOVE_RIGHT), KEYS("Walk", BIND_WALK), KEYS("A", BIND_A), KEYS("B", BIND_B), KEYS("X", BIND_X),
    KEYS("Y", BIND_Y), KEYS("L", BIND_L), KEYS("R", BIND_R), KEYS("ZL", BIND_ZL), KEYS("ZR", BIND_ZR),
    KEYS("Plus", BIND_PLUS), KEYS("Minus", BIND_MINUS), KEYS("DpadUp", BIND_DPAD_UP), KEYS("DpadDown", BIND_DPAD_DOWN),
    KEYS("DpadLeft", BIND_DPAD_LEFT), KEYS("DpadRight", BIND_DPAD_RIGHT), KEYS("LeftStickClick", BIND_LSTICK),
    KEYS("RightStickClick", BIND_RSTICK), KEYS("ItemLeft", BIND_ITEM_LEFT), KEYS("ItemRight", BIND_ITEM_RIGHT),
    {"Multiplayer", "Port", SET_INT, F(ldn_port), 0, 1, 65535, NULL, NULL, false, ERR_NET},
    {"Android", "SaveFolder", SET_TEXT, F(save_dir), sizeof g_config.save_dir, 0, 0, NULL, NULL, true, ERR_FOLDER},
    {"Android", "GameFolder", SET_TEXT, F(game_dir), sizeof g_config.game_dir, 0, 0, NULL, NULL, true, ERR_GAME_FOLDER},
#ifdef MHGU_DUAL_SCREEN
    ON_OFF("Dual Screen", "SecondDisplay", second_display, false),
    {"Dual Screen", "Panels", SET_TEXT, F(bottom_panels), sizeof g_config.bottom_panels, 0, 0, NULL, NULL, false, ERR_PANELS},
    {"Dual Screen", "Background", SET_CHOICE, F(bottom_background), 0, 0, 0, "Wallpaper,Dark,Black", NULL, false, ERR_MISC},
    {"Dual Screen", "Wallpaper", SET_TEXT, F(bottom_wallpaper), sizeof g_config.bottom_wallpaper, 0, 0, NULL, NULL, false, ERR_WALLPAPER},
#endif
    {"Multiplayer", "Join", SET_TEXT, F(ldn_join), sizeof g_config.ldn_join, 0, 0, NULL, NULL, false, ERR_NET},
    {"Multiplayer", "Server", SET_TEXT, F(ldn_server), sizeof g_config.ldn_server, 0, 0, NULL, NULL, false, ERR_SERVER},
    {"Multiplayer", "Key", SET_TEXT, F(ldn_key), sizeof g_config.ldn_key, 0, 0, NULL, NULL, false, ERR_SERVER},
    ON_OFF("Multiplayer", "Direct", ldn_direct, false),
    ON_OFF("Multiplayer", "FriendRequests", ldn_friend_requests, false),
    ON_OFF("Multiplayer", "FriendOnlineNotices", ldn_friend_online_notices, false),
    ON_OFF("Multiplayer", "FriendHubNotices", ldn_friend_hub_notices, false),
    {"Multiplayer", "RyuServers", SET_TEXT, F(ryu_servers), sizeof g_config.ryu_servers, 0, 0, NULL, NULL, false, ERR_XP},
    ON_OFF("Multiplayer", "RyuHost", ryu_host, false),
    {"Multiplayer", "RyuPort", SET_INT, F(ryu_port), 0, 1, 65535, NULL, NULL, false, ERR_XP},
    {"Multiplayer", "RyuPassword", SET_TEXT, F(ryu_password), sizeof g_config.ryu_password, 0, 0, NULL, NULL, false, ERR_XP},
    {"Multiplayer", "RoomServer", SET_TEXT, F(room_server), sizeof g_config.room_server, 0, 0, NULL, NULL, false, ERR_XP},
    ON_OFF("Multiplayer", "RoomHost", room_host, false),
    {"Multiplayer", "RoomPort", SET_INT, F(room_port), 0, 1, 65535, NULL, NULL, false, ERR_XP},
    {"Multiplayer", "RoomName", SET_TEXT, F(room_name), sizeof g_config.room_name, 0, 0, NULL, NULL, false, ERR_XP},
    {"Multiplayer", "RoomPassword", SET_TEXT, F(room_password), sizeof g_config.room_password, 0, 0, NULL, NULL, false, ERR_XP},
    ON_OFF("Multiplayer", "SyncSmallMonsters", sync_small_monsters, false),
    ON_OFF("Multiplayer", "LagCompensation", lag_compensation, false),
    ON_OFF("Multiplayer", "ShareUrgentCredit", share_urgent, false),
    ON_OFF("Multiplayer", "ShareDeviantCredit", share_deviant, false),
    {"Monster HP", "1Player|1Players", SET_FACTOR, F(hp.scale[0]), 0, HP_SCALE_MIN, HP_SCALE_MAX, NULL, NULL, false, ERR_HP},
    {"Monster HP", "2Players|2Player", SET_FACTOR, F(hp.scale[1]), 0, HP_SCALE_MIN, HP_SCALE_MAX, NULL, NULL, false, ERR_HP},
    {"Monster HP", "3Players|3Player", SET_FACTOR, F(hp.scale[2]), 0, HP_SCALE_MIN, HP_SCALE_MAX, NULL, NULL, false, ERR_HP},
    {"Monster HP", "4Players|4Player", SET_FACTOR, F(hp.scale[3]), 0, HP_SCALE_MIN, HP_SCALE_MAX, NULL, NULL, false, ERR_HP},
    ON_OFF("Village Quests", "VillageQuestsInHub", village_in_hub, false),
    ON_OFF("Quest Rewards", "HoldASend", quest_hold_send, false),
    {"Village Quests", "HubHP", SET_FACTOR, F(hp.village), 0, HP_VILLAGE_MIN, HP_SCALE_MAX, NULL, NULL, false, ERR_VILLAGE},
    ON_OFF("Discord", "RichPresence", discord, false),
    ON_OFF("Discord", "ShowHunter", discord_hunter, false),
    ON_OFF("Bonus Content", "BonusContent", bonus_content, false),
    {"Audio", "Volume", SET_INT, F(volume), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    ON_OFF("Audio", "MuteInBackground", mute_in_background, false),
    {"Audio", "Output", SET_CHOICE, F(audio_output), 0, 0, 0, "Stereo|2.0,5.1|surround|5.1surround", NULL, false, ERR_MISC},
    {"Audio", "Device", SET_TEXT, F(audio_device), sizeof g_config.audio_device, 0, 0, NULL, NULL, false, ERR_MISC},
    ON_OFF("Audio", "Reverb", reverb, false),
    {"Voice", "VoiceChat", SET_CHOICE, F(voice_mode), 0, 0, 0, "Off,Always,PushToTalk|ptt|push",
     NULL, false, ERR_MISC},
    {"Voice", "MicVolume", SET_INT, F(mic_volume), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Voice", "VoiceVolume", SET_INT, F(voice_volume), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Voice", "NoiseSuppression", SET_BOOL, F(noise_suppression), 0, 0, 0, NULL, NULL, false, ERR_MISC},
    ON_OFF("Application", "PauseInBackground", pause_background, false),
    ON_OFF("Application", "ConfirmExit", confirm_exit, false),
    {"Application", "Language", SET_CHOICE, F(language), 0, 0, 0,
     "English|en,Spanish|es,Simplified Chinese|zh-CN|zh-Hans|Chinese|zh|中文", NULL, false, ERR_LANGUAGE},
    {"Application", "ButtonIcons", SET_CHOICE, F(button_icons), 0, 0, 0, "Xbox,Switch,PlayStation", NULL, false, ERR_ICONS},
    {"Application", "Theme", SET_CHOICE, F(menu_theme), 0, 0, 0, "Gold,Blue,Hunter", NULL, false, ERR_MISC},
    {"Application", "MenuScale", SET_INT, F(menu_scale), 0, 50, 200, NULL, NULL, false, ERR_SCALE},
    {"Application", "Updates", SET_CHOICE, F(updates), 0, 0, 0, "Ask,Auto|automatic,Off|never", NULL, false, ERR_UPDATES},
    {"Application", "SaveLocation", SET_TEXT, F(save_location), sizeof g_config.save_location, 0, 0, NULL, NULL, true, ERR_FOLDER},
    ON_OFF("Save Backups", "Backups", backups_on, false),
    {"Save Backups", "BackupsKept", SET_INT, F(save_backups), 0, 1, 100, NULL, NULL, false, ERR_BACKUPS},
    {"Save Backups", "BackupLocation", SET_TEXT, F(backup_location), sizeof g_config.backup_location, 0, 0, NULL, NULL, true, ERR_BACKUP_FOLDER},
};
#undef ON_OFF
#undef KEYS
const int g_nsettings = (int)(sizeof g_settings / sizeof g_settings[0]);

const ConfigSetting *config_bind_setting(int bind) {
    for (int i = 0; i < g_nsettings; i++)
        if (g_settings[i].kind == SET_KEYS && g_settings[i].field == F(binds[bind])) return &g_settings[i];
    return NULL;
}
#undef F

// [Keybinds] names: SDL's for a key, but its own for the ones whose name has a ',' (the list's separator) or a
// ';' / '#' (a comment in the file), and for the mouse buttons and wheel
static const struct { int code; const char *name; } key_names[] = {
    {SDL_SCANCODE_COMMA, "Comma"}, {SDL_SCANCODE_KP_COMMA, "Keypad Comma"}, {SDL_SCANCODE_SEMICOLON, "Semicolon"},
    {SDL_SCANCODE_KP_HASH, "Keypad Hash"}, {KEY_MOUSE + SDL_BUTTON_LEFT, "Mouse Left"},
    {KEY_MOUSE + SDL_BUTTON_RIGHT, "Mouse Right"}, {KEY_MOUSE + SDL_BUTTON_MIDDLE, "Mouse Middle"},
    {KEY_MOUSE + SDL_BUTTON_X1, "Mouse 4"}, {KEY_MOUSE + SDL_BUTTON_X2, "Mouse 5"}, {KEY_WHEEL_UP, "Wheel Up"},
    {KEY_WHEEL_DOWN, "Wheel Down"},
};
const char *config_key_name(int code) {
    for (size_t i = 0; i < sizeof key_names / sizeof *key_names; i++)
        if (key_names[i].code == code) return key_names[i].name;
    const char *n = code > 0 && code < SDL_SCANCODE_COUNT ? SDL_GetScancodeName((SDL_Scancode)code) : "";
    return n && !strpbrk(n, ",;#") ? n : "";
}
int config_key_code(const char *name) {
    if (!*name) return 0;
    for (size_t i = 0; i < sizeof key_names / sizeof *key_names; i++)
        if (!strcasecmp(key_names[i].name, name)) return key_names[i].code;
    SDL_Scancode sc = SDL_GetScancodeFromName(name);
    return sc != SDL_SCANCODE_UNKNOWN && *config_key_name((int)sc) ? (int)sc : 0;
}
// One of a [Keybinds] row's keys: a key or button with a name, not one the recomp keeps for itself (keymap.h)
static bool bind_key_valid(int code) { return !code || (*config_key_name(code) && !key_reserved(code)); }

// Is name (squashed) one of the '|'-separated spellings in list (from list, up to its end or a ',')? With *index, the
// number of the ','-separated item it matched.
static bool spelled(const char *list, const char *name, int *index) {
    int item = 0;
    for (const char *p = list; *p;) {
        size_t n = strcspn(p, "|,");
        char one[64];
        snprintf(one, sizeof one, "%.*s", (int)n, p);
        squash(one);
        size_t len = strlen(one);
        bool prefix = len && one[len - 1] == '*';
        if (prefix ? !strncmp(name, one, len - 1) : !strcmp(name, one)) {
            if (index) *index = item;
            return true;
        }
        p += n;
        if (*p == ',') item++;
        if (*p) p++;
    }
    return false;
}

const ConfigSetting *config_setting(const char *key) {
    char k[64];
    snprintf(k, sizeof k, "%s", key);
    squash(k);
    for (int i = 0; i < g_nsettings; i++)
        if (spelled(g_settings[i].key, k, NULL)) return &g_settings[i];
    return NULL;
}

// The first spelling of a choice (as the file writes it)
static void choice_name(const char *list, int index, char *buf, size_t size) {
    const char *p = list;
    for (int i = 0; i < index && p; i++) if ((p = strchr(p, ','))) p++;
    if (!p) p = list;
    snprintf(buf, size, "%.*s", (int)strcspn(p, "|,"), p);
}

static int *field_int(const Config *c, size_t at) { return (int *)((char *)c + at); }
static float *field_float(const ConfigSetting *s, const Config *c) { return (float *)((char *)c + s->field); }
static int choice_value(const ConfigSetting *s, int index) { return s->values ? s->values[index] : index; }
static int nchoices(const ConfigSetting *s) {
    int n = 1;
    for (const char *p = s->choices; *p; p++) n += *p == ',';
    return n;
}

static bool parse_bool(const char *v, int *out) {
    if (!strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true") || !strcmp(v, "yes")) *out = 1;
    else if (!strcmp(v, "off") || !strcmp(v, "0") || !strcmp(v, "false") || !strcmp(v, "no")) *out = 0;
    else return false;
    return true;
}

bool config_parse_keys(const char *value, int keys[BIND_KEYS]) {  // names separated by ',' ("Return, Keypad Enter"), or None
    char v[256];
    snprintf(v, sizeof v, "%s", value);
    squash(v);
    int got[BIND_KEYS] = {0}, n = 0;
    if (strcmp(v, "none") && *v)
        for (const char *p = value;; p++) {
            size_t len = strcspn(p, ",");
            char one[64];
            snprintf(one, sizeof one, "%.*s", (int)len, p);
            char *a = one, *b = one + strlen(one);
            while (isspace((unsigned char)*a)) a++;
            while (b > a && isspace((unsigned char)b[-1])) *--b = 0;
            int code = config_key_code(a);
            if (!code || !bind_key_valid(code) || n == BIND_KEYS) return false;
            if (!n || got[0] != code) got[n++] = code;
            p += len;
            if (!*p) break;
        }
    memcpy(keys, got, sizeof got);
    return true;
}

bool config_parse(const ConfigSetting *s, const char *value, Config *c) {
    char v[256], *end;
    snprintf(v, sizeof v, "%s", value);
    squash(v);
    int index;
    float f[4];
    switch (s->kind) {
    case SET_BOOL: return parse_bool(v, field_int(c, s->field));
    case SET_INT: {
        double d = strtod(value, &end);
        if (end == value || end[strspn(end, " \t\r\n")] || !(d >= s->min && d <= s->max)) return false;
        *field_int(c, s->field) = (int)d;
        return true;
    }
    case SET_FLOAT: {
        float x = strtof(value, &end);
        if (end == value || end[strspn(end, " \t\r\n")] || !(x >= s->min && x <= s->max)) return false;
        *field_float(s, c) = x;
        return true;
    }
    case SET_FACTOR:
        if (parse_factors(v, f) != 1) return false;
        *field_float(s, c) = hp_clamp(f[0], s->min);  // (HubHP: from 1)
        return true;
    case SET_CHOICE:
        if (!spelled(s->choices, v, &index)) return false;
        *field_int(c, s->field) = choice_value(s, index);
        return true;
    case SET_SIZE:
        if (spelled(s->choices, v, NULL)) {
            *field_int(c, s->field) = *field_int(c, s->field2) = 0;
            return true;
        }
        return parse_size(v, field_int(c, s->field), field_int(c, s->field2));
    case SET_ASPECT: return parse_aspect(v, field_float(s, c));
    case SET_TEXT:  // (as written: host names keep their dashes)
        if (s->field >= offsetof(Config, touch_combo_name) &&
            s->field < offsetof(Config, touch_combo_name) + sizeof c->touch_combo_name)
            SDL_utf8strlcpy((char *)c + s->field, value, s->field2);
        else snprintf((char *)c + s->field, s->field2, "%s", value);
        return true;
    case SET_KEYS: return config_parse_keys(value, field_int(c, s->field));
    }
    return false;
}

void config_format_keys(const int keys[BIND_KEYS], char *buf, size_t size) {
    size_t n = 0;
    if (size) *buf = 0;
    for (int i = 0; i < BIND_KEYS; i++)
        if (keys[i] && n < size) n += (size_t)snprintf(buf + n, size - n, "%s%s", n ? ", " : "", config_key_name(keys[i]));
    if (!n) snprintf(buf, size, "None");
}

void config_format(const ConfigSetting *s, const Config *c, char *buf, size_t size) {
    int iv = s->kind == SET_FLOAT || s->kind == SET_FACTOR || s->kind == SET_ASPECT || s->kind == SET_TEXT
                 ? 0 : *field_int(c, s->field);
    float fv = s->kind == SET_FLOAT || s->kind == SET_FACTOR || s->kind == SET_ASPECT ? *field_float(s, c) : 0;
    switch (s->kind) {
    case SET_BOOL: snprintf(buf, size, "%s", iv ? "On" : "Off"); break;
    case SET_INT: snprintf(buf, size, "%d", iv); break;
    case SET_FLOAT:
    case SET_FACTOR: snprintf(buf, size, "%g", (double)fv); break;
    case SET_CHOICE:
        for (int i = 0, n = nchoices(s); i < n; i++)
            if (choice_value(s, i) == iv) { choice_name(s->choices, i, buf, size); return; }
        choice_name(s->choices, 0, buf, size);
        break;
    case SET_SIZE:
        if (iv) snprintf(buf, size, "%dx%d", iv, *field_int(c, s->field2));
        else choice_name(s->choices, 0, buf, size);
        break;
    case SET_ASPECT:
        if (fv == 0) snprintf(buf, size, "Auto");
        else snprintf(buf, size, "%g", (double)fv);
        break;
    case SET_TEXT: snprintf(buf, size, "%s", (const char *)c + s->field); break;
    case SET_KEYS: config_format_keys(field_int(c, s->field), buf, size); break;
    }
}

bool config_valid(const ConfigSetting *s, const Config *c) {
    switch (s->kind) {
    case SET_BOOL: {
        int v = *field_int(c, s->field);
        return v == 0 || v == 1;
    }
    case SET_INT: {
        int v = *field_int(c, s->field);
        return v >= s->min && v <= s->max;
    }
    case SET_FLOAT:
    case SET_FACTOR: {
        float v = *field_float(s, c);
        return isfinite(v) && v >= s->min && v <= s->max;
    }
    case SET_CHOICE:
        for (int i = 0, n = nchoices(s); i < n; i++)
            if (choice_value(s, i) == *field_int(c, s->field)) return true;
        return false;
    case SET_SIZE: {
        int w = *field_int(c, s->field), h = *field_int(c, s->field2);
        return (!w && !h) || (w >= 320 && w <= 16384 && h >= 180 && h <= 16384);
    }
    case SET_ASPECT: {
        float v = *field_float(s, c);
        return isfinite(v) && (v == 0 || (v >= s->min && v <= s->max));
    }
    case SET_TEXT: {  // (one line, and no comment character: the file would read it back cut short)
        const char *t = (const char *)c + s->field;
        return memchr(t, 0, s->field2) && !strpbrk(t, "\r\n;#");
    }
    case SET_KEYS: {
        const int *k = field_int(c, s->field);
        for (int i = 0; i < BIND_KEYS; i++)
            if (!bind_key_valid(k[i])) return false;
        return true;
    }
    }
    return false;
}

bool config_equal(const ConfigSetting *s, const Config *a, const Config *b) {
    switch (s->kind) {
    case SET_FLOAT:
    case SET_FACTOR:
    case SET_ASPECT: return *field_float(s, a) == *field_float(s, b);
    case SET_SIZE:
        return *field_int(a, s->field) == *field_int(b, s->field) &&
               *field_int(a, s->field2) == *field_int(b, s->field2);
    case SET_TEXT: return !strcmp((const char *)a + s->field, (const char *)b + s->field);
    case SET_KEYS: return !memcmp(field_int(a, s->field), field_int(b, s->field), sizeof(int) * BIND_KEYS);
    default: return *field_int(a, s->field) == *field_int(b, s->field);
    }
}

bool config_restart_key(const char *key) {
    const ConfigSetting *s = config_setting(key);
    return s && s->restart;
}

bool config_range(const char *key, float *min, float *max) {
    const ConfigSetting *s = config_setting(key);
    if (!s || (s->kind != SET_INT && s->kind != SET_FLOAT && s->kind != SET_FACTOR && s->kind != SET_ASPECT)) return false;
    *min = s->min, *max = s->max;
    return true;
}

// What DEFAULT_INI says of a setting: the comment lines above its key (keys right below one another, 1Player..4Players,
// share them). A line wrapped in the file is joined to the one before (that one long, not ending a sentence);
// "Default: x" goes last, left out when x is empty.
bool config_help(const char *key, char *buf, size_t size) {
    const char *p = DEFAULT_INI, *block = NULL;  // block: the comment lines that go with the next key
    bool after_key = false;
    size_t klen = strlen(key);
    while (*p) {
        const char *end = strchr(p, '\n');
        if (!end) end = p + strlen(p);
        if (*p == ';') {
            if (!block || after_key) block = p;
            after_key = false;
        } else if (p == end || *p == '[') {
            block = NULL, after_key = false;
        } else {
            after_key = true;
            if (block && (size_t)(end - p) > klen && !strncmp(p, key, klen) && (p[klen] == ' ' || p[klen] == '=')) break;
        }
        p = *end ? end + 1 : end;
    }
    if (!*p || !block || !size) return false;
    size_t n = 0;
    char dflt[128] = "", prev[256] = "";
    *buf = 0;
    for (const char *l = block; *l == ';';) {
        const char *end = strchr(l, '\n');
        char line[256];
        snprintf(line, sizeof line, "%.*s", (int)(end - l - 1), l + 1);
        const char *t = line + (*line == ' ');
        if (!strncmp(t, "Default:", 8)) {
            snprintf(dflt, sizeof dflt, "%s", t + 8 + (t[8] == ' '));
        } else {
            size_t pl = strlen(prev);
            bool list = strchr(t, ',') != NULL;  // (the values it takes, "Off, 2x, 4x": a line of its own)
            for (const char *c = t; *c && list; c++) list = *c != ' ' || c[-1] == ',';
            bool join = pl >= 80 && !strchr(".!?:)", prev[pl - 1]) && strncmp(t, "Between ", 8) && !list;
            if (n) n += (size_t)snprintf(buf + n, n < size ? size - n : 0, "%s", join ? " " : "\n");
            n += (size_t)snprintf(buf + n, n < size ? size - n : 0, "%s", t);
            snprintf(prev, sizeof prev, "%s", line);
        }
        l = end + 1;
    }
    if (*dflt) n += (size_t)snprintf(buf + n, n < size ? size - n : 0, "%sDefault: %s", n ? "\n" : "", dflt);
    return n > 0;
}

static int desktop_w, desktop_h;
static bool render_auto = true;
static bool g_shadows_set, g_bloom_set;  // (the file says Shadows / Bloom: an older one doesn't, and LowEnd then takes them off)
static bool touch_weapon_combo_seen[TOUCH_LAYOUT_PROFILES][TOUCH_COMBOS];
static bool touch_weapon_combo_pad_seen[TOUCH_LAYOUT_PROFILES][TOUCH_COMBOS];
static const char *const TOUCH_LAYOUT_NAMES[TOUCH_LAYOUT_PROFILES] = {
    "greatsword", "swordshield", "hammer", "lance", "heavybowgun", "lightbowgun", "longsword", "switchaxe",
    "gunlance", "bow", "dualblades", "huntinghorn", "insectglaive", "chargeblade", "prowler", "melee1", "melee2",
    "melee3", "rangedlayout", "universal"
};

static int touch_combo_profile(const char *key, int *index, bool *pad) {
    for (int profile = 0; profile < TOUCH_LAYOUT_PROFILES; profile++) {
        size_t n = strlen(TOUCH_LAYOUT_NAMES[profile]);
        const char *combo = key + n;
        if (!strncmp(key, TOUCH_LAYOUT_NAMES[profile], n) && !strncmp(combo, "combo", 5) &&
            combo[5] >= '1' && combo[5] <= '6' && (!combo[6] || !strcmp(combo + 6, "pad"))) {
            *index = combo[5] - '1';
            *pad = combo[6] != 0;
            return profile;
        }
    }
    return -1;
}

static void set_key(const char *key, char *val, int line) {
    char k[64], v[256];
    snprintf(k, sizeof k, "%s", key);
    snprintf(v, sizeof v, "%s", val);
    squash(k);
    squash(v);
    int combo_index;
    bool combo_pad;
    int profile = touch_combo_profile(k, &combo_index, &combo_pad);
    if (profile >= 0) {
        if (combo_pad) touch_weapon_combo_pad_seen[profile][combo_index] = true;
        else touch_weapon_combo_seen[profile][combo_index] = true;
    }
    if (!strncmp(k, "quest", 5) && isdigit((unsigned char)k[5])) {  // [Monster HP] Quest<number> = factors
        HpScale *h = &g_config.hp;
        char *end;
        unsigned long q = strtoul(k + 5, &end, 10);
        float f[4];
        int n = parse_factors(v, f);
        if (*end || !q || (n != 1 && n != 4)) {
            LOG("[config] line %d: \"%s\" is not a value %s takes; using the default\n", line, val, key);
            return;
        }
        int i = 0;
        while (i < h->quests && h->quest[i].quest != q) i++;
        if (i == HP_QUESTS_MAX) { LOG("[config] line %d: more than %d quests set apart\n", line, HP_QUESTS_MAX); return; }
        h->quest[i].quest = (uint32_t)q;
        for (int j = 0; j < 4; j++) h->quest[i].scale[j] = f[n == 4 ? j : 0];
        if (i == h->quests) h->quests++;
        return;
    }
    const ConfigSetting *s = config_setting(key);
    if (!s) { LOG("[config] line %d: unknown setting \"%s\" (ignored)\n", line, key); return; }
    if (s->field == offsetof(Config, shadows)) g_shadows_set = true;
    if (s->field == offsetof(Config, bloom)) g_bloom_set = true;
    if (!config_parse(s, val, &g_config))
        LOG("[config] line %d: \"%s\" is not a value %s takes; using the default\n", line, val, key);
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// The largest size inside w x h matching the given aspect ratio, even numbers.
static void fit_aspect(int w, int h, float aspect, int *rw, int *rh) {
    if (aspect <= 0.0f) aspect = 16.0f / 9.0f;
    if ((float)w / (float)h > aspect)
        w = (int)((float)h * aspect + 0.5f);
    else
        h = (int)((float)w / aspect + 0.5f);
    *rw = w & ~1, *rh = h & ~1;
}

// Sections of DEFAULT_INI the file lacks (written by an older build) are added with their defaults at its end; the
// player's own settings stay as they are.
static void append_missing_sections(const char *path, const char *seen) {
    FILE *o = NULL;
    for (const char *p = strstr(DEFAULT_INI, "\n["); p;) {
        const char *start = p + 1, *end = strstr(start, "\n["), *close = strchr(start, ']');
        p = end;
        char name[64], key[70];
        snprintf(name, sizeof name, "%.*s", (int)(close - start - 1), start + 1);
        for (char *q = name; *q; q++) *q = (char)tolower((unsigned char)*q);
        snprintf(key, sizeof key, "|%s|", name);
        if (strstr(seen, key)) continue;
        if (!o && !(o = fopen(path, "a"))) return;
        fprintf(o, "\n%.*s", (int)(end ? end - start : (long)strlen(start)), start);
        LOG("[config] added the [%s] section to %s\n", name, path);
    }
    if (o) fclose(o);
}

#ifdef __ANDROID__
// [HDR] UnclampedScene's default became Off on Android (HDR_SCENE_DEFAULT). An ini written before says On right under
// the old "; Default: On" line: the template wrote that pair, not the player (it is not in the settings menu), so it is
// turned to the new default once. A changed value or comment is left alone; the new comment never matches again.
static void migrate_hdr_scene(const char *path) {
    static const char old_cmt[] = "; Default: On", old_val[] = "UnclampedScene = On";
    static char buf[256 * 1024];
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    bool whole = feof(f);
    fclose(f);
    if (!whole) return;
    buf[n] = 0;
    char *v = strstr(buf, old_val), *after = v ? v + sizeof old_val - 1 : NULL;
    if (!v || v == buf || v[-1] != '\n' || (*after && *after != '\r' && *after != '\n')) return;
    char *e = v - 1;  // (the end of the line before)
    if (e > buf && e[-1] == '\r') e--;
    char *c = e - (sizeof old_cmt - 1);
    if (c < buf || strncmp(c, old_cmt, sizeof old_cmt - 1) || (c > buf && c[-1] != '\n')) return;
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *o = fopen(tmp, "wb");
    if (!o) return;
    bool ok = fwrite(buf, 1, (size_t)(c - buf), o) == (size_t)(c - buf);
    ok = ok && fputs("; Default: On (Off on Android)", o) >= 0 && fwrite(e, 1, (size_t)(v - e), o) == (size_t)(v - e);
    ok = ok && fputs("UnclampedScene = Off", o) >= 0 && fputs(after, o) >= 0;
    if (fclose(o) || !ok || rename(tmp, path)) { remove(tmp); return; }
    LOG("[config] UnclampedScene: now Off by default on Android (it costs GPU time), %s updated\n", path);
}
#endif

void config_load(void) {
    memset(touch_weapon_combo_seen, 0, sizeof touch_weapon_combo_seen);
    memset(touch_weapon_combo_pad_seen, 0, sizeof touch_weapon_combo_pad_seen);
    char path[1100];
    config_path(path, sizeof path);
#ifdef __ANDROID__
    migrate_hdr_scene(path);
#endif
    FILE *f = fopen(path, "r");
    if (!f) {
        FILE *o = fopen(path, "w");
        const char *ini = DEFAULT_INI, *lang = NULL, *language_name = NULL;
        int detected_language = 0;
#ifdef __ANDROID__
        // (a phone set to Spanish or Chinese: the settings menu in that language from the start)
        int nloc = 0;
        SDL_Locale **loc = SDL_GetPreferredLocales(&nloc);
        bool spanish = loc && nloc > 0 && loc[0]->language && !SDL_strncasecmp(loc[0]->language, "es", 2);
        bool chinese = loc && nloc > 0 && loc[0]->language && !SDL_strncasecmp(loc[0]->language, "zh", 2);
        SDL_free(loc);
        if (spanish) language_name = "Spanish", detected_language = 1;
        else if (chinese) language_name = "Simplified Chinese", detected_language = 2;
        if (language_name) lang = strstr(ini, "Language = English\n");
#endif
        if (o && lang) {
            fwrite(ini, 1, (size_t)(lang - ini), o);
            fprintf(o, "Language = %s\n", language_name);
            fputs(lang + strlen("Language = English\n"), o);
            fclose(o);
            g_config.language = detected_language;
            LOG("[config] wrote the default settings to %s (localized to the system language)\n", path);
        } else if (o) {
            fputs(ini, o);
            fclose(o);
            LOG("[config] wrote the default settings to %s\n", path);
        } else {
            LOG("[config] %s is missing and could not be written; using the defaults\n", path);
        }
    } else {
        char buf[512], seen[512] = "|";
        int line = 0;
        bool own = false;  // in a section another module reads itself ([Actions*], runtime/actions.c)
        while (fgets(buf, sizeof buf, f)) {
            line++;
            char *s = trim(buf);
            if (*s == '[') own = !strncasecmp(s + 1, "Actions", 7) && (s[8] == ']' || s[8] == '.');
            if (own) continue;
            if (*s == '[' && strchr(s, ']') && strlen(seen) + strlen(s) + 2 < sizeof seen) {
                for (char *q = s + 1; *q != ']'; q++) {
                    size_t n = strlen(seen);
                    seen[n] = (char)tolower((unsigned char)*q), seen[n + 1] = 0;
                }
                strcat(seen, "|");
            }
            if (!*s || *s == ';' || *s == '#' || *s == '[') continue;
            char *eq = strchr(s, '=');
            if (!eq) { LOG("[config] line %d: no '=' (ignored)\n", line); continue; }
            *eq = 0;
            char *val = trim(eq + 1), *cmt = strpbrk(val, ";#");
            if (cmt) *cmt = 0;
            set_key(trim(s), trim(val), line);
        }
        fclose(f);
        append_missing_sections(path, seen);
    }

    for (int profile = 0; profile < TOUCH_LAYOUT_PROFILES; profile++)
        for (int i = 0; i < TOUCH_COMBOS; i++) {
            if (!touch_weapon_combo_seen[profile][i])
                memcpy(g_config.touch_weapon_combo[profile][i], g_config.touch_combo[i], sizeof g_config.touch_combo[i]);
            if (!touch_weapon_combo_pad_seen[profile][i])
                g_config.touch_weapon_combo_pad[profile][i] = g_config.touch_combo_pad[i];
        }

    // (a file of an older version, with LowEnd on and no Shadows: off, as the menu's Low-end mode now sets them)
    if (f && !g_shadows_set && g_config.low_end) g_config.shadows = 0;
    if (f && !g_bloom_set && g_config.low_end) g_config.bloom = 0;  // (LowEnd alone left the bloom out up to 0.1.6)
    // Keep Auto/Desktop and file values, rather than persisting temporary environment overrides.
    render_auto = !g_config.render_w;
    config_store_loaded(&g_config);
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    desktop_w = dm ? dm->w : 1920, desktop_h = dm ? dm->h : 1080;
#if defined(__ANDROID__) || defined(__OHOS__)
    // (the game is always landscape, but a phone that is locked or still upright says otherwise: the 3D picture and the
    // HUD would be laid out for that shape, narrow, with black at the sides, until the next start)
    if (desktop_h > desktop_w) {
        int upright = desktop_w;
        desktop_w = desktop_h, desktop_h = upright;
    }
#endif
    if (!g_config.width) g_config.width = desktop_w, g_config.height = desktop_h;

    const char *e = getenv("MHGU_WINDOW");
    int w, h;
    if (e && parse_size(e, &w, &h)) g_config.display_mode = DISPLAY_WINDOWED, g_config.width = w, g_config.height = h;
    if (getenv("MHGU_HIDDEN")) g_config.display_mode = DISPLAY_WINDOWED;
    if ((e = getenv("MHGU_MSAA"))) g_config.msaa = atoi(e) >= 8 ? 8 : atoi(e) >= 4 ? 4 : atoi(e) >= 2 ? 2 : 1;
    if ((e = getenv("MHGU_FXAA"))) g_config.fxaa = atoi(e) != 0;
    if ((e = getenv("MHGU_AF"))) g_config.aniso = atoi(e) >= 16 ? 16 : atoi(e) >= 8 ? 8 : atoi(e) >= 4 ? 4 : atoi(e) >= 2 ? 2 : 1;
    if ((e = getenv("MHGU_RT16"))) g_config.smooth_gradients = atoi(e) != 0;
    if ((e = getenv("MHGU_FIX_KERNING"))) g_config.fix_kerning = atoi(e) != 0;
    if ((e = getenv("MHGU_FIX_WALK")) && *e) g_config.fix_walk_cycle = atoi(e) != 0;
    if ((e = getenv("MHGU_BOLD_TEXT"))) g_config.bold_text = atoi(e) != 0;
    if ((e = getenv("MHGU_COMPAT")) && *e) g_config.compat_mode = atoi(e) != 0;
    if ((e = getenv("MHGU_HDR"))) g_config.hdr = atoi(e) != 0;
    if ((e = getenv("MHGU_BACKGROUND_INPUT"))) g_config.background_input = atoi(e) != 0;
    if ((e = getenv("MHGU_PAD_POSITIONAL"))) g_config.face_buttons = atoi(e) ? FACE_POSITION : FACE_LABEL;
    if ((e = getenv("MHGU_LDN_PORT")) && atoi(e) > 0) g_config.ldn_port = atoi(e);
    if ((e = getenv("MHGU_SYNC_ZAKO"))) g_config.sync_small_monsters = atoi(e) != 0;
    if ((e = getenv("MHGU_LAGCOMP"))) g_config.lag_compensation = atoi(e) != 0;
    if ((e = getenv("MHGU_LDN_JOIN"))) snprintf(g_config.ldn_join, sizeof g_config.ldn_join, "%s", e);
    if ((e = getenv("MHGU_LDN_SERVER"))) snprintf(g_config.ldn_server, sizeof g_config.ldn_server, "%s", e);
    if ((e = getenv("MHGU_LDN_KEY"))) snprintf(g_config.ldn_key, sizeof g_config.ldn_key, "%s", e);
    if ((e = getenv("MHGU_LDN_DIRECT"))) g_config.ldn_direct = atoi(e) != 0;
    static const struct { const char *env, *key; } crossplay_env[] = {
        {"MHGU_RYU_SERVERS", "RyuServers"},
        {"MHGU_RYU_HOST", "RyuHost"}, {"MHGU_RYU_PORT", "RyuPort"},
        {"MHGU_RYU_PASSWORD", "RyuPassword"}, {"MHGU_ROOM_SERVER", "RoomServer"},
        {"MHGU_ROOM_HOST", "RoomHost"}, {"MHGU_ROOM_PORT", "RoomPort"},
        {"MHGU_ROOM_NAME", "RoomName"}, {"MHGU_ROOM_PASSWORD", "RoomPassword"}
    };
    for (unsigned i = 0; i < sizeof crossplay_env / sizeof *crossplay_env; ++i) {
        const ConfigSetting *setting = config_setting(crossplay_env[i].key);
        const char *value = getenv(crossplay_env[i].env);
        if (!value) continue;
        if (setting->kind == SET_BOOL && (!strcmp(value, "0") || !strcmp(value, "1")))
            value = *value == '0' ? "Off" : "On";
        if (setting->kind == SET_TEXT && strlen(value) >= setting->field2) continue;
        Config candidate = g_config;
        if (config_parse(setting, value, &candidate) && config_valid(setting, &candidate)) g_config = candidate;
    }
    if ((e = getenv("MHGU_ASPECT"))) parse_aspect(e, &g_config.aspect_ratio);
    if ((e = getenv("MHGU_FOV")) && strtof(e, NULL) >= 0.5f && strtof(e, NULL) <= 2.0f) g_config.fov = strtof(e, NULL);
    if ((e = getenv("MHGU_UI_ANCHOR"))) config_parse(config_setting("UIAnchor"), e, &g_config);
    e = getenv("MHGU_RENDER");
    if (e && parse_size(e, &w, &h)) render_auto = false, g_config.render_w = w, g_config.render_h = h;
    // (test runs, the device's own settings left as they are: MHGU_LOWEND=0|1|2 (Toaster), MHGU_SCALE=<percent>,
    // MHGU_SHADOWS=0|1, MHGU_BLOOM=0|1, MHGU_FPS_LIMIT=<fps>; not saved)
    if ((e = getenv("MHGU_LOWEND"))) g_config.low_end = atoi(e) < 0 ? 0 : atoi(e) > 3 ? 3 : atoi(e);
    if ((e = getenv("MHGU_BLOOM"))) g_config.bloom = atoi(e) != 0, config_live_test(&g_config);
    if ((e = getenv("MHGU_FPS_LIMIT")) && atoi(e) >= 30 && atoi(e) <= 240) g_config.fps = atoi(e), config_live_test(&g_config);
    if ((e = getenv("MHGU_SCALE")) && atoi(e) >= 10 && atoi(e) <= 100) g_config.render_scale = atoi(e);
    if ((e = getenv("MHGU_SHADOWS"))) g_config.shadows = atoi(e) != 0, config_live_test(&g_config);
    if ((e = getenv("MHGU_FSR"))) g_config.fsr = atoi(e) != 0;  // (test runs: MHGU_FSR=0|1, MHGU_FSR_QUALITY=quality...)
    if (g_config.low_end) g_config.fsr = 0, g_config.fxaa = 0, g_config.msaa = 1;  // (none of them on a weak GPU)
    if ((e = getenv("MHGU_FSR_UPSCALER"))) g_config.fsr_upscaler = !strcmp(e, "4") || !strcasecmp(e, "fsr4") ? FSR_UP_4 : FSR_UP_3;
    if ((e = getenv("MHGU_UPSCALER"))) config_parse(config_setting("Upscaler"), e, &g_config);
    if ((e = getenv("MHGU_FSR_QUALITY"))) config_parse(config_setting("FSRQuality"), e, &g_config);
    if ((e = getenv("MHGU_FSR_OBJMOTION"))) g_config.fsr_objmotion = atoi(e) != 0;
    if ((e = getenv("MHGU_FSR_ANIMSURF"))) g_config.fsr_animsurf = atoi(e) != 0;
    if ((e = getenv("MHGU_FSR_SHARPNESS")) && strtof(e, NULL) >= 0.0f && strtof(e, NULL) <= 1.0f) g_config.fsr_sharpness = strtof(e, NULL);
    if ((e = getenv("MHGU_FSR_REACTIVE")) && strtof(e, NULL) >= 0.0f && strtof(e, NULL) <= 1.0f) g_config.fsr_reactive = strtof(e, NULL);
    if (g_config.hdr && g_config.fsr) {  // (FSR's input stays 8-bit: the picture would be SDR-bright, nvn/vulkan/hdr.c)
        LOG("[config] HDR is on: FSR off\n");
        g_config.fsr = 0;
    }

    int tw = g_config.width, th = g_config.height;  // (Borderless shows the image at the desktop size)
#ifdef __OHOS__
    /* HarmonyOS has no desktop to share: the XComponent fills the panel, so Borderless IS the screen.
       Clamping to Resolution (1920x1080) laid the picture out for 16:9 inside a 19.5:9 panel: black bars
       at the sides and a HUD that stopped short of the edges. The picture's shape follows the panel now
       (wider than 16:9 shows more to the sides; exec.c and the HUD follow the aspect). */
    if (g_config.display_mode == DISPLAY_BORDERLESS) tw = desktop_w, th = desktop_h;
#else
    if (g_config.display_mode == DISPLAY_BORDERLESS) tw = tw < desktop_w ? tw : desktop_w, th = th < desktop_h ? th : desktop_h;
#endif
    // The picture's shape: the window's or AspectRatio's. The game lays its HUD out for 16:9; on a narrower picture it keeps
    // that shape, smaller, its parts at the top and bottom edges (nvn/vulkan/exec.c). Android: down to 5:4, a console's 4:3
    // screen filled. Wider than 16:9 shows more to the sides, narrower more above and below (camera_fovy, gen.py PATCHES).
    float aspect = g_config.aspect_ratio > 0 ? g_config.aspect_ratio : (float)tw / (float)th;
#ifdef __ANDROID__
    const float narrowest = 1.25f;
#else
    const float narrowest = 1.6f;
#endif
    if (aspect < narrowest - 0.005f) {
        if (g_config.aspect_ratio > 0)
            LOG("[config] AspectRatio %.3f is narrower than the HUD allows: using %.2f\n", aspect, narrowest);
        aspect = narrowest;
    }
    if (fabsf(aspect - 16.0f / 9.0f) < 0.01f) aspect = 16.0f / 9.0f;  // (1366x768 and the like)
    if (render_auto && g_config.fsr && g_config.display_mode == DISPLAY_BORDERLESS && (tw < desktop_w || th < desktop_h)) {
        // FSR, Borderless: it upscales straight to the size the picture is shown at (the screen, in the picture's shape)
        // instead of to Resolution, which the window would then stretch again (blurring what FSR rebuilt)
        fit_aspect(desktop_w, desktop_h, aspect, &w, &h);
        LOG("[config] FSR, Borderless: upscaling to %dx%d (the screen, in the picture's shape) instead of Resolution %dx%d\n",
            w, h, tw, th);
    } else if (render_auto) {
        // RenderScale: a smaller 3D picture (phones), stretched to the screen; not with FSR (FSRQuality sets that)
        int s = g_config.fsr ? 100 : g_config.render_scale;
#ifndef __ANDROID__  // (a PC screen is not a phone's: Low-end mode asks for lines, not a percentage of a 4K panel)
        if (g_config.low_end) {
            int lines = g_config.low_end >= LOW_END_BRICK ? 360 : g_config.low_end == LOW_END_TOASTER ? 540 : 720;
            int low = g_config.low_end >= LOW_END_BRICK ? 15 : g_config.low_end == LOW_END_TOASTER ? 25 : 33;
            int pct = (int)((float)lines * 100.0f / (float)th + 0.5f);
            pct = pct < low ? low : pct > 100 ? 100 : pct;
            if (pct < s) s = pct;
        }
#endif
        int least = 32000 / tw + 1 > 18000 / th + 1 ? 32000 / tw + 1 : 18000 / th + 1;  // (320x180)
        if (s < 100 && s < least) {
            s = least < 100 ? least : 100;
            LOG("[config] RenderScale %d%% would be below 320x180: using %d%%\n", g_config.render_scale, s);
        }
        fit_aspect(tw * s / 100, th * s / 100, aspect, &w, &h);
        if (s < 100) LOG("[config] RenderScale %d%%: the 3D picture at %dx%d (screen %dx%d)\n", s, w, h, tw, th);
        if (g_config.low_end && !g_config.fsr && s < 100) {
            // (LowEnd: the HUD stays sharp over the smaller 3D picture, fsr.c vk_fsr_init: at the screen's size up to
            // 720 lines or twice the 3D's, whichever is more. At a 2712x1220 screen's whole size it drew 9 times the
            // pixels of the 3D at 33%, and a phone with an Adreno 710 was slower with LowEnd than without)
            // (Toaster: at most TOASTER_HUD_LINES, for the HUD, the game's last draw and the window's copy)
            int ow, oh, cap = g_config.low_end >= LOW_END_BRICK ? BRICK_HUD_LINES
                           : g_config.low_end == LOW_END_TOASTER ? TOASTER_HUD_LINES : h * 2 > 720 ? h * 2 : 720;
            if (th > cap) fit_aspect(tw * cap / th, cap, aspect, &ow, &oh);
            else fit_aspect(tw, th, aspect, &ow, &oh);
            g_fsr_output[0] = (uint32_t)ow, g_fsr_output[1] = (uint32_t)oh;
        }
    } else {
        fit_aspect(g_config.render_w, g_config.render_h, aspect, &w, &h);
        if (w != g_config.render_w || h != g_config.render_h)
            LOG("[config] RenderResolution %dx%d is not the picture's shape (%.3f): using %dx%d\n", g_config.render_w,
                g_config.render_h, aspect, w, h);
    }
    if (render_auto && g_config.fsr && g_config.render_scale < 100)
        LOG("[config] RenderScale %d%% not used: FSR is on (FSRQuality sets the 3D size)\n", g_config.render_scale);
    if (g_config.fsr) {  // FSR: that size is its output; the game renders smaller (runtime/nvn/vulkan/fsr.c)
        static const float ratio[] = {1.0f, 1.5f, 1.7f, 2.0f, 3.0f};
        static const char *const names[] = {"NativeAA", "Quality", "Balanced", "Performance", "UltraPerformance"};
        g_fsr_output[0] = (uint32_t)w, g_fsr_output[1] = (uint32_t)h;
        float r = ratio[g_config.fsr_quality];
        fit_aspect((int)(w / r + 0.5f), (int)(h / r + 0.5f), aspect, &w, &h);
        if (g_config.msaa > 1) LOG("[config] FSR is on: MSAA off (FSR does the anti-aliasing)\n");
        if (g_config.fxaa) LOG("[config] FSR is on: FXAA off (FSR does the anti-aliasing)\n");
        g_config.msaa = 1, g_config.fxaa = 0;
        // textures are sampled for the output size (AMD's recommendation: log2(render / output)); MHGU_FSR_LODBIAS
        // overrides (A/B)
        g_fsr_lod_bias = log2f((float)w / (float)g_fsr_output[0]);
        if ((e = getenv("MHGU_FSR_LODBIAS"))) g_fsr_lod_bias = strtof(e, NULL);
        LOG("[config] FSR %s %s (x%.1f): the 3D picture at %dx%d, upscaled to %ux%u, sharpness %.2f, texture LOD bias "
            "%.2f\n", g_config.fsr_upscaler == FSR_UP_4 ? "4 (3.1 if it cannot start)" : "3.1", names[g_config.fsr_quality], r, w, h, g_fsr_output[0], g_fsr_output[1], g_config.fsr_sharpness,
            g_fsr_lod_bias);
    }
    // Resolution scaling: a 3D picture more than 1080 lines high (the Switch's docked picture) is rendered by the game
    // 1080 lines high, in the same shape (g_render_size: what its code, its cameras and its memory see), and the
    // renderer makes its screen-sized render targets that much larger (textures.c tex_scalable; exec.c scales
    // viewports, scissors, copies and shader texel coordinates). The game's GPU pool then holds what it holds on the
    // Switch at any size: rendering at the size itself, its targets took ~59 bytes a pixel of it, which capped the size.
    // Not with FSR (its stand-ins and inputs are made for the game rendering at its input size: that keeps the old way)
    // nor with MHGU_NO_RSCALE=1 (A/B tests).
    bool rscale = !g_config.fsr && h > 1080 && !getenv("MHGU_NO_RSCALE");
    if (!rscale) {  // The game's 2.5 GB heap fits its GPU pool (below) grown by ~665 MB at most (4800x2700 played;
        // 5120x2880, +774: "out of command memory" before the town). Larger render sizes never worked: their targets
        // alone are more than the pool. Keep the shape, lower the size to what fits with 640 MB.
        const uint64_t max_px = 1920ull * 1080ull + (640ull << 20) / 64;
        uint64_t px = (uint64_t)w * (uint64_t)h;
        if (px > max_px) {
            double s = sqrt((double)max_px / (double)px);
            int ow = w, oh = h;
            fit_aspect((int)(w * s), (int)(h * s), aspect, &w, &h);
            while ((uint64_t)w * (uint64_t)h > max_px) fit_aspect(w - 8, h - 8, aspect, &w, &h);
            LOG("[config] 3D resolution %dx%d is more than the game's memory holds: using %dx%d\n", ow, oh, w, h);
            if (g_config.fsr && !getenv("MHGU_FSR_LODBIAS")) g_fsr_lod_bias = log2f((float)w / (float)g_fsr_output[0]);
        }
    } else if (w > 16384 || h > 16384) {  // (the largest image GPUs make)
        int ow = w, oh = h;
        fit_aspect(w < 16384 ? w : 16384, h < 16384 ? h : 16384, aspect, &w, &h);
        LOG("[config] 3D resolution %dx%d is larger than the GPU's images: using %dx%d\n", ow, oh, w, h);
    }
    int gw = w, gh = h;
    if (rscale) fit_aspect(w, 1080, aspect, &gw, &gh);
    g_config.render_w = w, g_config.render_h = h;
    g_render_host[0] = (uint32_t)w, g_render_host[1] = (uint32_t)h;
    g_render_size[0] = (uint32_t)gw;
    g_render_size[1] = (uint32_t)gh;
    g_rscale[0] = (float)w / (float)gw, g_rscale[1] = (float)h / (float)gh;
    if (rscale) LOG("[config] resolution scaling: the game renders %dx%d, its picture is made %dx%d (x%.3f)\n", gw, gh, w, h,
                    g_rscale[1]);
    {   // The game's screen-sized targets come out of its 848 MB GPU pool: ~59 bytes a pixel (measured at 720p to
        // 4320x2430). Above the Switch's 1920x1080 the pool grows by that much (64 a pixel), so what's left for
        // textures stays as on the Switch; at 4320x2430 the pool was otherwise too full for a boss demo's 5.6 MB
        // texture, and the game copied it to address 0 over its own code. (With resolution scaling only a picture wider
        // than 16:9 is more pixels than that.)
        uint64_t px = (uint64_t)gw * (uint64_t)gh, base = 1920ull * 1080ull;
        uint64_t size = 0x35200000ull + (px > base ? ((px - base) * 64 + 0xfffff) & ~0xfffffull : 0);
        g_gpu_pool_size = (uint32_t)size;
        if (px > base) LOG("[config] GPU memory pool %u MB (848 + %u for the render size)\n", (unsigned)(size >> 20),
                           (unsigned)((size - 0x35200000ull) >> 20));
    }
    g_render_aspect = aspect;
    g_fov_scale = g_config.fov;

    // The HUD's width: 16:9 (Center), 21:9, 32:9 or the picture's (Edges), at most the picture's; the game's 2D canvas
    // gets that width (gen.py PATCHES), exec.c places the HUD's parts in it.
    float ui = g_config.ui_anchor == UI_EDGES  ? aspect
             : g_config.ui_anchor == UI_32_9 ? 32.0f / 9.0f
             : g_config.ui_anchor == UI_21_9 ? 21.0f / 9.0f
                                             : 16.0f / 9.0f;
    g_ui_anchor_aspect = ui < aspect ? ui : aspect;
    g_ui_size[1] = 720;
    g_ui_size[0] = (uint32_t)(720.0f * g_ui_anchor_aspect + 0.5f) & ~1u;
    if (g_ui_size[0] < 1280) g_ui_size[0] = 1280;

    config_runtime_init(&g_config);

    static const char *const modes[] = {"windowed", "fullscreen", "borderless"};
    LOG("[config] %s: %s %dx%d, 3D %dx%d (shape %.3f, FOV x%.2f, HUD %.3f wide), %d fps, vsync %s, MSAA %dx, FXAA %s, "
        "face buttons by %s, controller %s in the background\n", path, modes[g_config.display_mode], g_config.width,
        g_config.height, g_config.render_w, g_config.render_h, g_render_aspect, g_fov_scale, g_ui_anchor_aspect,
        g_config.fps, g_config.vsync ? "on" : "off",
        g_config.msaa, g_config.fxaa ? "on" : "off", g_config.face_buttons == FACE_LABEL ? "label" : "position",
        g_config.background_input ? "on" : "off");
    const HpScale *hp = &g_config.hp;
    LOG("[config] monster HP in Hub quests: x%.2f / %.2f / %.2f / %.2f for 1-4 hunters, %d quest(s) set apart\n",
        hp->scale[0], hp->scale[1], hp->scale[2], hp->scale[3], hp->quests);
    LOG("[config] Village quests at the Hub counter: %s (their HP x%.2f first)\n", g_config.village_in_hub ? "on" : "off",
        hp->village);
}
