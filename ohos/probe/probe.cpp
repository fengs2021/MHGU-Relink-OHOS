// M0 能力探针：在 HarmonyOS 设备上枚举 Vulkan 能力并通过 hilog/printf 打出来。
// ArkTS 侧：import probe from 'libmhguprobe.so'; probe.vulkanInfo()
#include <stdio.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_ohos.h>
#include <native_window/external_window.h>
#include <napi/native_api.h>
#include <hilog/log.h>

#define TAG "MHGUOHOS"
#define LOGI(fmt, ...) OH_LOG_Print(LOG_APP, LOG_INFO, 0x0000, TAG, fmt, ##__VA_ARGS__)
#define LOGE(fmt, ...) OH_LOG_Print(LOG_APP, LOG_ERROR, 0x0000, TAG, fmt, ##__VA_ARGS__)

static void dump_instance_extensions(void) {
    uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    VkExtensionProperties *exts = new VkExtensionProperties[n ? n : 1];
    vkEnumerateInstanceExtensionProperties(nullptr, &n, exts);
    LOGI("instance extensions: %{public}u", n);
    for (uint32_t i = 0; i < n; i++) LOGI("  iext %{public}s", exts[i].extensionName);
    delete[] exts;
}

static void dump_device(void) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "mhgu-probe";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    VkInstance inst = nullptr;
    VkResult r = vkCreateInstance(&ci, nullptr, &inst);
    LOGI("vkCreateInstance -> %{public}d", (int)r);
    if (r != VK_SUCCESS) return;

    uint32_t nd = 0;
    vkEnumeratePhysicalDevices(inst, &nd, nullptr);
    LOGI("physical devices: %{public}u", nd);
    VkPhysicalDevice *pds = new VkPhysicalDevice[nd ? nd : 1];
    vkEnumeratePhysicalDevices(inst, &nd, pds);
    for (uint32_t i = 0; i < nd; i++) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(pds[i], &p);
        LOGI("gpu %{public}u: %{public}s api=%{public}u.%{public}u.%{public}u driver=%{public}u",
             i, p.deviceName, VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion),
             VK_VERSION_PATCH(p.apiVersion), p.driverVersion);
        LOGI("  maxImageDimension2D=%{public}u maxComputeWorkGroup=%{public}u",
             p.limits.maxImageDimension2D, p.limits.maxComputeWorkGroupInvocations);
        uint32_t ne = 0;
        vkEnumerateDeviceExtensionProperties(pds[i], nullptr, &ne, nullptr);
        VkExtensionProperties *de = new VkExtensionProperties[ne ? ne : 1];
        vkEnumerateDeviceExtensionProperties(pds[i], nullptr, &ne, de);
        LOGI("  device extensions: %{public}u", ne);
        for (uint32_t k = 0; k < ne; k++) LOGI("    ext %{public}s", de[k].extensionName);
        delete[] de;
        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, nullptr);
        VkQueueFamilyProperties *qf = new VkQueueFamilyProperties[nq ? nq : 1];
        vkGetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, qf);
        for (uint32_t k = 0; k < nq; k++)
            LOGI("  qfam %{public}u flags=0x%{public}x queues=%{public}u", k, qf[k].queueFlags, qf[k].queueCount);
        delete[] qf;
    }
    delete[] pds;
    vkDestroyInstance(inst, nullptr);
}

static napi_value vulkan_info(napi_env env, napi_callback_info) {
    dump_instance_extensions();
    dump_device();
    napi_value out = nullptr;
    napi_create_int32(env, 0, &out);
    return out;
}

static napi_value Init(napi_env env, napi_value exports) {
    napi_property_descriptor d[] = {
        {"vulkanInfo", nullptr, vulkan_info, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(d) / sizeof(d[0]), d);
    return exports;
}

static napi_module mod = {1, 0, nullptr, Init, "mhguprobe", nullptr, {0}};
extern "C" __attribute__((constructor)) void mhguprobe_register(void) { napi_module_register(&mod); }
