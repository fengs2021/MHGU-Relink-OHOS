/*
 * Minimal SDL3 video driver for HarmonyOS (OHOS).
 * Provides a window bound to an OHNativeWindow supplied by NAPI, and an
 * OHOS Vulkan surface (vkCreateSurfaceOHOS) for the recompiled runtime.
 * Input events are pumped from a small queue filled by NAPI (setTouch/setKey).
 */
#include "SDL_internal.h"
#include "../SDL_sysvideo.h"
#include "../SDL_pixels_c.h"
#include "../../events/SDL_events_c.h"
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_ohos.h>
#include <native_window/external_window.h>
#include <dlfcn.h>

#define OHOS_VID_DRIVER_NAME "ohos"

typedef struct SDL_WindowData {
    OHNativeWindow *native_window;
    int w, h;
} SDL_WindowData;

/* Set by NAPI before SDL_Init: OHNativeWindow from XComponent surface id. */
static OHNativeWindow *g_ohos_window = NULL;
static SDL_Window *g_sdl_window = NULL;
static int g_ohos_w = 0, g_ohos_h = 0;
void SDL_OHOS_SetWindow(void *nw, int w, int h) {
    /* Only refresh the property when the pointer actually changed: the runtime's surface
       recovery keys off this pointer, and an identical re-set would look like a new window
       and trigger a full surface+swapchain rebuild every frame. */
    bool changed = ((void *)g_ohos_window != nw);
    g_ohos_window = (OHNativeWindow *)nw;
    g_ohos_w = w; g_ohos_h = h;
    if (changed && g_sdl_window)
        SDL_SetPointerProperty(SDL_GetWindowProperties(g_sdl_window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, g_ohos_window);
}

static bool OHOS_VideoInit(SDL_VideoDevice *_this) {
    fprintf(stderr, "[ohosdrv] VideoInit enter\n");
    SDL_DisplayMode mode;
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = g_ohos_w > 0 ? g_ohos_w : 1280;
    mode.h = g_ohos_h > 0 ? g_ohos_h : 720;
    SDL_DisplayID did = SDL_AddBasicVideoDisplay(&mode);
    fprintf(stderr, "[ohosdrv] AddBasicDisplay -> %u\n", (unsigned)did);
    if (did == 0) return false;
    return true;
}
static void OHOS_VideoQuit(SDL_VideoDevice *_this) { (void)_this; }

static void OHOS_PumpEvents(SDL_VideoDevice *_this) { (void)_this; }

static bool OHOS_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props) {
    (void)_this; (void)create_props;
    SDL_WindowData *data = (SDL_WindowData *)SDL_calloc(1, sizeof(*data));
    if (!data) return false;
    data->native_window = g_ohos_window;
    data->w = window->pending.w; data->h = window->pending.h;
    window->x = 0; window->y = 0;
    window->internal = data;
    g_sdl_window = window;
    /* Expose the OHNativeWindow under the Android property so the runtime's
       window lookup finds it (same pointer slot, OHOS type). */
    if (g_ohos_window)
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, g_ohos_window);
    SDL_SetMouseFocus(window);
    SDL_SetKeyboardFocus(window);
    return true;
}
static void OHOS_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window) {
    (void)_this;
    if (window->internal) { SDL_free(window->internal); window->internal = NULL; }
}
static void OHOS_SetWindowSize(SDL_VideoDevice *_this, SDL_Window *window) {
    (void)_this;
    SDL_WindowData *data = window->internal;
    if (data) { data->w = window->pending.w; data->h = window->pending.h; }
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, window->pending.w, window->pending.h);
}

/* ---- Vulkan ---- */
static bool OHOS_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path) {
    (void)_this; (void)path;
    /* OHOS provides libvulkan.so system-wide; volk in the runtime loads its proc addresses. */
    return true;
}
static void OHOS_Vulkan_UnloadLibrary(SDL_VideoDevice *_this) { (void)_this; }
static char const * const *OHOS_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count) {
    (void)_this;
    static const char *const exts[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_OHOS_SURFACE_EXTENSION_NAME };
    if (count) *count = 2;
    return exts;
}
static bool OHOS_Vulkan_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance,
                                      const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface) {
    (void)_this;
    SDL_WindowData *data = window->internal;
    if (!data || !data->native_window) return SDL_SetError("OHOS: no native window for surface");
    /* vkGetInstanceProcAddr is statically linked from libvulkan.so (DT_NEEDED).
       The recompiled runtime uses volk, so SDL's own loader has no proc address. */
    PFN_vkGetInstanceProcAddr get_proc = &vkGetInstanceProcAddr;
    PFN_vkCreateSurfaceOHOS vkCreateSurfaceOHOS_fn =
        get_proc ? (PFN_vkCreateSurfaceOHOS)get_proc(instance, "vkCreateSurfaceOHOS") : NULL;
    if (!vkCreateSurfaceOHOS_fn) return SDL_SetError("OHOS: vkCreateSurfaceOHOS not found");
    VkSurfaceCreateInfoOHOS ci;
    SDL_zero(ci);
    ci.sType = VK_STRUCTURE_TYPE_SURFACE_CREATE_INFO_OHOS;
    ci.window = data->native_window;
    VkResult r = vkCreateSurfaceOHOS_fn(instance, &ci, allocator, surface);
    if (r != VK_SUCCESS) return SDL_SetError("vkCreateSurfaceOHOS: %d", (int)r);
    return true;
}
static void OHOS_Vulkan_DestroySurface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface,
                                       const struct VkAllocationCallbacks *allocator) {
    (void)_this;
    PFN_vkGetInstanceProcAddr get_proc = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    PFN_vkDestroySurfaceKHR fn = get_proc ? (PFN_vkDestroySurfaceKHR)get_proc(instance, "vkDestroySurfaceKHR") : NULL;
    if (fn) fn(instance, surface, allocator);
}

static void OHOS_DeleteDevice(SDL_VideoDevice *device) {
    if (device->internal) SDL_free(device->internal);
    SDL_free(device);
}
static SDL_VideoDevice *OHOS_CreateDevice(void) {
    fprintf(stderr, "[ohosdrv] CreateDevice enter\n");
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));
    fprintf(stderr, "[ohosdrv] calloc -> %p\n", (void*)device);
    if (!device) return NULL;
    device->VideoInit = OHOS_VideoInit;
    device->VideoQuit = OHOS_VideoQuit;
    device->CreateSDLWindow = OHOS_CreateWindow;
    device->DestroyWindow = OHOS_DestroyWindow;
    device->SetWindowSize = OHOS_SetWindowSize;
    device->PumpEvents = OHOS_PumpEvents;
    device->Vulkan_LoadLibrary = OHOS_Vulkan_LoadLibrary;
    device->Vulkan_UnloadLibrary = OHOS_Vulkan_UnloadLibrary;
    device->Vulkan_GetInstanceExtensions = OHOS_Vulkan_GetInstanceExtensions;
    device->Vulkan_CreateSurface = OHOS_Vulkan_CreateSurface;
    device->Vulkan_DestroySurface = OHOS_Vulkan_DestroySurface;
    device->free = OHOS_DeleteDevice;
    return device;
}
VideoBootStrap OHOS_bootstrap = { OHOS_VID_DRIVER_NAME, "SDL OHOS video driver", OHOS_CreateDevice, NULL, false };
