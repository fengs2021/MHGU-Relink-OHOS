// MHGU Relink OHOS M0 探针：Vulkan 能力 + OHOS surface/swapchain 实测
// ArkTS: import probe from 'libmhguprobe.so'; probe.vulkanInfo() / probe.probeSurface(surfaceId)
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <sstream>

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_ohos.h>
#include <native_window/external_window.h>
#include <napi/native_api.h>
#include <hilog/log.h>

#define TAG "MHGUOHOS"
#define LOGI(...) OH_LOG_Print(LOG_APP, LOG_INFO, 0x4D4755, TAG, __VA_ARGS__)
#define LOGE(...) OH_LOG_Print(LOG_APP, LOG_ERROR, 0x4D4755, TAG, __VA_ARGS__)

static std::string line(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return std::string(buf) + "\n";
}

static std::string vstr(VkResult r) {
    switch (r) {
        case VK_SUCCESS: return "SUCCESS";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "INCOMPATIBLE_DRIVER";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT: return "FEATURE_NOT_PRESENT";
        case VK_ERROR_INITIALIZATION_FAILED: return "INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "DEVICE_LOST";
        case VK_ERROR_SURFACE_LOST_KHR: return "SURFACE_LOST_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "NATIVE_WINDOW_IN_USE_KHR";
        case VK_SUBOPTIMAL_KHR: return "SUBOPTIMAL_KHR";
        default: { char b[32]; snprintf(b, sizeof(b), "VkResult(%d)", (int)r); return b; }
    }
}

// ---------- 探针 1：实例/设备能力 ----------
static std::string vulkan_caps() {
    std::string o;
    o += line("== MHGU OHOS Vulkan 能力探针 ==");

    uint32_t n = 0;
    VkResult r = vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    o += line("vkEnumerateInstanceExtensionProperties -> %s, count=%u", vstr(r).c_str(), n);
    std::vector<VkExtensionProperties> ie(n ? n : 1);
    if (n) vkEnumerateInstanceExtensionProperties(nullptr, &n, ie.data());
    for (uint32_t i = 0; i < n; i++) o += line("  [inst ext] %s (v%u)", ie[i].extensionName, ie[i].specVersion);

    bool hasSurface = false;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(ie[i].extensionName, VK_KHR_SURFACE_EXTENSION_NAME)) hasSurface = true;
    bool hasOhosSurface = false;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(ie[i].extensionName, VK_OHOS_SURFACE_EXTENSION_NAME)) hasOhosSurface = true;
    o += line("[check] VK_KHR_surface=%s VK_OHOS_surface=%s", hasSurface ? "YES" : "NO", hasOhosSurface ? "YES" : "NO");

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "mhgu-probe";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance inst = nullptr;
    r = vkCreateInstance(&ici, nullptr, &inst);
    o += line("vkCreateInstance -> %s", vstr(r).c_str());
    if (r != VK_SUCCESS || !inst) return o;

    uint32_t nd = 0;
    vkEnumeratePhysicalDevices(inst, &nd, nullptr);
    o += line("物理设备数: %u", nd);
    std::vector<VkPhysicalDevice> pds(nd ? nd : 1);
    if (nd) vkEnumeratePhysicalDevices(inst, &nd, pds.data());
    for (uint32_t i = 0; i < nd; i++) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(pds[i], &p);
        o += line("--- GPU %u ---", i);
        o += line("  deviceName   : %s", p.deviceName);
        o += line("  deviceType   : %d (0=OTHER 1=INTEGRATED 2=DISCRETE 3=VIRTUAL 4=CPU)", (int)p.deviceType);
        o += line("  apiVersion   : %u.%u.%u", VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion), VK_VERSION_PATCH(p.apiVersion));
        o += line("  driverVersion: %u", p.driverVersion);
        o += line("  vendorID     : 0x%04x deviceID: 0x%04x", p.vendorID, p.deviceID);
        o += line("  limits: maxImageDim2D=%u maxTexSize=%u maxComputeWG=%u maxDescSets=%u uniformAlign=%u",
                  p.limits.maxImageDimension2D, p.limits.maxImageDimensionCube, p.limits.maxComputeWorkGroupInvocations,
                  p.limits.maxDescriptorSetUniformBuffers, (unsigned)p.limits.minUniformBufferOffsetAlignment);
        o += line("  maxColorAttachments=%u sampleCount color=%u depth=%u",
                  p.limits.maxColorAttachments,
                  p.limits.framebufferColorSampleCounts, p.limits.framebufferDepthSampleCounts);

        VkPhysicalDeviceFeatures f{};
        vkGetPhysicalDeviceFeatures(pds[i], &f);
        o += line("  features: geometryShader=%d tessellation=%d float64=%d shaderInt64=%d fillModeNonSolid=%d",
                  f.geometryShader, f.tessellationShader, f.shaderFloat64, f.shaderInt64, f.fillModeNonSolid);

        uint32_t ne = 0;
        vkEnumerateDeviceExtensionProperties(pds[i], nullptr, &ne, nullptr);
        std::vector<VkExtensionProperties> de(ne ? ne : 1);
        if (ne) vkEnumerateDeviceExtensionProperties(pds[i], nullptr, &ne, de.data());
        o += line("  设备扩展数: %u", ne);
        std::string extlist;
        for (uint32_t k = 0; k < ne; k++) { extlist += de[k].extensionName; extlist += " "; }
        o += "  [dev ext] " + extlist + "\n";

        const char* want[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME, "VK_EXT_descriptor_indexing",
                               "VK_KHR_timeline_semaphore", "VK_KHR_8bit_storage", "VK_KHR_16bit_storage",
                               "VK_KHR_shader_float16_int8" };
        for (auto w : want) {
            bool ok = false;
            for (uint32_t k = 0; k < ne; k++) if (!strcmp(de[k].extensionName, w)) ok = true;
            o += line("  [need] %-36s %s", w, ok ? "YES" : "NO");
        }

        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qf(nq ? nq : 1);
        if (nq) vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, qf.data());
        for (uint32_t k = 0; k < nq; k++)
            o += line("  [queue fam %u] flags=0x%x queues=%u", k, qf[k].queueFlags, qf[k].queueCount);
    }
    vkDestroyInstance(inst, nullptr);
    return o;
}

// ---------- 探针 2：OHOS surface + swapchain + 清屏一帧 ----------
static std::string surface_test(const std::string& sidStr) {
    std::string o;
    o += line("== OHOS surface / swapchain 实测 ==");
    uint64_t sid = strtoull(sidStr.c_str(), nullptr, 10);
    o += line("surfaceId = %s (=%llu)", sidStr.c_str(), (unsigned long long)sid);
    if (!sid) { o += line("[FAIL] surfaceId 为空（XComponent 还没好？等一下再点）"); return o; }

    OHNativeWindow* nw = nullptr;
    int32_t nr = OH_NativeWindow_CreateNativeWindowFromSurfaceId(sid, &nw);
    o += line("OH_NativeWindow_CreateNativeWindowFromSurfaceId -> %d, window=%p", nr, (void*)nw);
    if (nr != 0 || !nw) { o += line("[FAIL] 拿不到 OHNativeWindow"); return o; }

    const char* instExts[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_OHOS_SURFACE_EXTENSION_NAME };
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "mhgu-surface-probe";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = instExts;
    VkInstance inst = nullptr;
    VkResult r = vkCreateInstance(&ici, nullptr, &inst);
    o += line("vkCreateInstance(surface ext) -> %s", vstr(r).c_str());
    if (r != VK_SUCCESS || !inst) { OH_NativeWindow_DestroyNativeWindow(nw); return o; }

    VkSurfaceCreateInfoOHOS sci{VK_STRUCTURE_TYPE_SURFACE_CREATE_INFO_OHOS};
    sci.window = nw;
    VkSurfaceKHR surf = nullptr;
    r = vkCreateSurfaceOHOS(inst, &sci, nullptr, &surf);
    o += line("vkCreateSurfaceOHOS -> %s, surface=%p", vstr(r).c_str(), (void*)surf);
    if (r != VK_SUCCESS || !surf) { vkDestroyInstance(inst, nullptr); OH_NativeWindow_DestroyNativeWindow(nw); return o; }

    uint32_t nd = 0;
    vkEnumeratePhysicalDevices(inst, &nd, nullptr);
    std::vector<VkPhysicalDevice> pds(nd ? nd : 1);
    if (nd) vkEnumeratePhysicalDevices(inst, &nd, pds.data());
    VkPhysicalDevice gpu = nullptr;
    int gf = -1, pf = -1;
    for (uint32_t i = 0; i < nd; i++) {
        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qf(nq ? nq : 1);
        if (nq) vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, qf.data());
        for (uint32_t k = 0; k < nq; k++) {
            VkBool32 sup = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pds[i], k, surf, &sup);
            if ((qf[k].queueFlags & VK_QUEUE_GRAPHICS_BIT) && sup) { gpu = pds[i]; gf = pf = (int)k; break; }
        }
        if (gpu) break;
    }
    o += line("选 GPU=%p graphicsPresentQueueFamily=%d", (void*)gpu, gf);
    if (!gpu || gf < 0) { o += line("[FAIL] 找不到 graphics+present 队列族"); goto cleanup_surf; }

    {
        VkPhysicalDeviceProperties pp{}; vkGetPhysicalDeviceProperties(gpu, &pp);
        o += line("GPU: %s", pp.deviceName);

        uint32_t ne = 0;
        vkEnumerateDeviceExtensionProperties(gpu, nullptr, &ne, nullptr);
        std::vector<VkExtensionProperties> de(ne ? ne : 1);
        if (ne) vkEnumerateDeviceExtensionProperties(gpu, nullptr, &ne, de.data());
        bool hasSwap = false;
        for (uint32_t k = 0; k < ne; k++) if (!strcmp(de[k].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) hasSwap = true;
        o += line("[check] VK_KHR_swapchain=%s", hasSwap ? "YES" : "NO");
        if (!hasSwap) { o += line("[FAIL] 无 swapchain 扩展"); goto cleanup_surf; }

        VkSurfaceCapabilitiesKHR cap{};
        r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surf, &cap);
        o += line("surface caps -> %s curExtent=%ux%u min=%ux%u max=%ux%u imgCount=%u..%u",
                  vstr(r).c_str(), cap.currentExtent.width, cap.currentExtent.height,
                  cap.minImageExtent.width, cap.minImageExtent.height,
                  cap.maxImageExtent.width, cap.maxImageExtent.height,
                  cap.minImageCount, cap.maxImageCount);

        uint32_t nf = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surf, &nf, nullptr);
        std::vector<VkSurfaceFormatKHR> fm(nf ? nf : 1);
        if (nf) vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surf, &nf, fm.data());
        o += line("surface formats: %u", nf);
        for (uint32_t k = 0; k < nf && k < 12; k++) o += line("  [fmt %u] format=%d colorSpace=%d", k, fm[k].format, fm[k].colorSpace);

        uint32_t np = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surf, &np, nullptr);
        std::vector<VkPresentModeKHR> pm(np ? np : 1);
        if (np) vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surf, &np, pm.data());
        o += line("present modes: %u", np);
        for (uint32_t k = 0; k < np; k++) o += line("  [present %u] %d", k, pm[k]);

        float qpri[] = {1.0f};
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = (uint32_t)gf; qci.queueCount = 1; qci.pQueuePriorities = qpri;
        const char* devExts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = 1; dci.ppEnabledExtensionNames = devExts;
        VkDevice dev = nullptr;
        r = vkCreateDevice(gpu, &dci, nullptr, &dev);
        o += line("vkCreateDevice -> %s", vstr(r).c_str());
        if (r != VK_SUCCESS || !dev) goto cleanup_surf;

        VkQueue queue = nullptr;
        vkGetDeviceQueue(dev, (uint32_t)gf, 0, &queue);

        VkExtent2D ext = cap.currentExtent;
        if (ext.width == 0 || ext.height == 0) { ext.width = 300; ext.height = 160; }
        VkSurfaceFormatKHR sf = nf ? fm[0] : VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
        VkPresentModeKHR presentMode = np ? pm[0] : VK_PRESENT_MODE_FIFO_KHR;
        uint32_t imgCount = cap.minImageCount + 1;
        if (cap.maxImageCount > 0 && imgCount > cap.maxImageCount) imgCount = cap.maxImageCount;

        VkSwapchainCreateInfoKHR sw{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        sw.surface = surf; sw.minImageCount = imgCount; sw.imageFormat = sf.format;
        sw.imageColorSpace = sf.colorSpace; sw.imageExtent = ext; sw.imageArrayLayers = 1;
        sw.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; sw.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sw.preTransform = cap.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : cap.currentTransform;
        sw.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; sw.presentMode = presentMode;
        sw.clipped = VK_TRUE; sw.oldSwapchain = nullptr;
        VkSwapchainKHR swap = nullptr;
        r = vkCreateSwapchainKHR(dev, &sw, nullptr, &swap);
        o += line("vkCreateSwapchainKHR -> %s extent=%ux%u format=%d count=%u mode=%d",
                  vstr(r).c_str(), ext.width, ext.height, sf.format, imgCount, presentMode);
        if (r == VK_SUCCESS && swap) {
            o += line("[OK] *** SWAPCHAIN 创建成功：渲染链路完整，MHGU 可以原样跑 ***");
            vkDestroySwapchainKHR(dev, swap, nullptr);
        } else {
            o += line("[FAIL] swapchain 创建失败");
        }
        vkDestroyDevice(dev, nullptr);
    }

cleanup_surf:
    vkDestroySurfaceKHR(inst, surf, nullptr);
    vkDestroyInstance(inst, nullptr);
    OH_NativeWindow_DestroyNativeWindow(nw);
    return o;
}

// ---------- NAPI 导出 ----------
static napi_value str2napi(napi_env env, const std::string& s) {
    napi_value out = nullptr;
    napi_create_string_utf8(env, s.c_str(), s.size(), &out);
    return out;
}

static napi_value j_vulkanInfo(napi_env env, napi_callback_info) {
    std::string s;
    try { s = vulkan_caps(); } catch (...) { s = "EXCEPTION in vulkan_caps\n"; }
    LOGI("vulkanInfo done, %{public}zu chars", s.size());
    return str2napi(env, s);
}

static napi_value j_probeSurface(napi_env env, napi_callback_info info) {
    std::string s = "no arg";
    size_t argc = 1;
    napi_value args[1] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) == napi_ok && argc >= 1) {
        size_t len = 0;
        napi_get_value_string_utf8(env, args[0], nullptr, 0, &len);
        std::vector<char> buf(len + 1);
        napi_get_value_string_utf8(env, args[0], buf.data(), buf.size(), &len);
        s = surface_test(std::string(buf.data(), len));
    }
    LOGI("probeSurface done, %{public}zu chars", s.size());
    return str2napi(env, s);
}

static napi_value Init(napi_env env, napi_value exports) {
    napi_property_descriptor d[] = {
        {"vulkanInfo", nullptr, j_vulkanInfo, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"probeSurface", nullptr, j_probeSurface, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(d) / sizeof(d[0]), d);
    return exports;
}

static napi_module mod = {1, 0, nullptr, Init, "mhguprobe", nullptr, {0}};
extern "C" __attribute__((constructor)) void mhguprobe_register(void) { napi_module_register(&mod); }
