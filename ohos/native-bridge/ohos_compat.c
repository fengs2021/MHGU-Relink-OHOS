/* OHOS shims for the Android-only pieces the runtime's __ANDROID__ branches reference.
   SDL3's own Android platform APIs are NOT shimmed here: SDL3's dynapi layer defines them on
   every platform (returning NULL/empty off-Android), and redefining them is a duplicate-symbol
   error. MHGU_HOME / MHGU_DATA_DIR environment variables carry the sandbox paths instead. */
#include <stdbool.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

/* ---- Android libc ---- */
int __android_log_write(int prio, const char *tag, const char *text) {
    (void)prio;
    fprintf(stderr, "[%s] %s\n", tag ? tag : "log", text ? text : "");
    return 0;
}

/* ---- adrenotools (custom GPU drivers are Android-only) ---- */
void *adrenotools_open_libvulkan(int mode, int feature, const char *library_path, void **hook_handle,
                                 const char *search_dir, const char *driver_name, const void *metrics_start,
                                 const void *metrics_end) {
    (void)mode; (void)feature; (void)library_path; (void)hook_handle;
    (void)search_dir; (void)driver_name; (void)metrics_start; (void)metrics_end;
    return NULL;  /* always the system's Vulkan loader */
}

/* ---- platform/android_gpu.c (not compiled on OHOS: it needs Vulkan's Android WSI
   extension headers). The shims keep the system Vulkan loader and SDL's own surface path. ---- */
bool gpu_driver_custom(void) { return false; }
const char *gpu_driver_name(void) { return ""; }
void gpu_driver_good(void) {}
void gpu_driver_check(void) {}
PFN_vkGetInstanceProcAddr gpu_driver_loader(void) {
    static PFN_vkGetInstanceProcAddr p;
    if (!p) p = (PFN_vkGetInstanceProcAddr)dlsym(RTLD_DEFAULT, "vkGetInstanceProcAddr");
    return p;
}
bool gpu_driver_surface(SDL_Window *win, VkInstance inst, VkSurfaceKHR *out) {
    return SDL_Vulkan_CreateSurface(win, inst, NULL, out);
}

/* ---- platform/android.c functions that ohos.c's activated __ANDROID__ branches call.
       The app sandbox is already prepared by core_entry (chdir, MHGU_HOME, HOME, XDG_*),
       so these are deliberate no-ops. ---- */
void android_first_start(void) {}
void android_load_env(void) {}
void android_unpack_assets(void) {}
void android_mark_crash(void) {}
void android_error_box(const char *msg) { fprintf(stderr, "[box] %s\n", msg ? msg : ""); }
const char *android_home(void) { const char *h = getenv("MHGU_HOME"); return (h && *h) ? h : "."; }
void android_wake_lock(int on) { (void)on; }
int android_get_battery_temp(void) { return INT_MIN + 1; }

/* ---- platform.h's plat_pread: the page-write-tracking dance only matters when Vulkan's
       write tracking is on (it is off: "[vk] no page write tracking (-1)"); plain pread. ---- */
#include <sys/types.h>
ssize_t plat_pread(int fd, void *buf, size_t n, off_t off) { return pread(fd, buf, n, off); }

/* ---- ANativeWindow no-ops (android/native_window.h): only referenced by the dual-screen
       code, which is compiled out (MHGU_DUAL_SCREEN is off), and by gpu_driver_surface's
       types. ---- */
#include "android/native_window.h"
void ANativeWindow_acquire(ANativeWindow *window) { (void)window; }
void ANativeWindow_release(ANativeWindow *window) { (void)window; }
int ANativeWindow_lock(ANativeWindow *window, ANativeWindow_Buffer *outBuffer, ARect *inOutDirtyBounds) {
    (void)window; (void)outBuffer; (void)inOutDirtyBounds;
    return -1;
}
int ANativeWindow_unlockAndPost(ANativeWindow *window) { (void)window; return -1; }
int ANativeWindow_setBuffersGeometry(ANativeWindow *window, int32_t width, int32_t height, int32_t format) {
    (void)window; (void)width; (void)height; (void)format;
    return -1;
}
int32_t ANativeWindow_getWidth(ANativeWindow *window) { (void)window; return 0; }
int32_t ANativeWindow_getHeight(ANativeWindow *window) { (void)window; return 0; }
ANativeWindow *ANativeWindow_fromSurface(void *env, void *surface) { (void)env; (void)surface; return NULL; }
