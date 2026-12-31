#pragma once
#include <functional>

// Vulkan device of the port: vulkan-1.dll at run time (no import library), one graphics queue, memory through VMA
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include "third_party/vulkan/vulkan.h"

#ifndef GL_FRONT
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#endif
#ifndef GL_CCW
#define GL_CCW 0x0901
#endif

#define VKF_GLOBAL(X) X(vkCreateInstance) X(vkEnumerateInstanceVersion)
#define VKF_INST(X) X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceFeatures) X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceFormatProperties) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkCreateWin32SurfaceKHR) X(vkDestroySurfaceKHR) \
    X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR)
#define VKF_DEV(X) X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit) X(vkCreateFence) X(vkResetFences) X(vkGetFenceStatus) X(vkWaitForFences) X(vkCreateSemaphore) \
    X(vkCreateCommandPool) X(vkResetCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler) \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) \
    X(vkCreateGraphicsPipelines) X(vkCreateComputePipelines) X(vkGetPipelineCacheData) X(vkDestroyPipelineCache) X(vkCmdDispatch) X(vkCreateQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults) X(vkDestroyDescriptorPool) X(vkCmdPushConstants) X(vkCmdCopyBuffer) X(vkDestroyPipeline) X(vkCreatePipelineCache) X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateDescriptorPool) X(vkResetDescriptorPool) \
    X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCmdPipelineBarrier) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) \
    X(vkCmdBindDescriptorSets) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdSetBlendConstants) X(vkCmdSetStencilCompareMask) X(vkCmdSetStencilWriteMask) X(vkCmdSetStencilReference) \
    X(vkCmdDraw) X(vkCmdDrawIndexed) X(vkCmdClearAttachments) X(vkCmdClearColorImage) X(vkCmdClearDepthStencilImage) X(vkCmdCopyImage) X(vkCmdBlitImage) X(vkCmdResolveImage) \
    X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)
#define X(n) static PFN_##n n = nullptr;
VKF_GLOBAL(X) VKF_INST(X) VKF_DEV(X)
#undef X
static PFN_vkGetInstanceProcAddr vk_gipa = nullptr;
static PFN_vkCreateRenderPass2KHR vk_pass2 = nullptr;   // depth resolve of antialiased targets; null = not available

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_VULKAN_VERSION 1001000
#define VMA_IMPLEMENTATION
#include "third_party/vulkan/vk_mem_alloc.h"

static VkInstance vk_inst = VK_NULL_HANDLE;
static VkPhysicalDevice vk_gpu = VK_NULL_HANDLE;
static VkDevice vk_dev = VK_NULL_HANDLE;
static VkQueue vk_queue = VK_NULL_HANDLE;
static uint32_t vk_family = 0;
static VmaAllocator vk_vma = nullptr;
static VkPipelineCache vk_pcache = VK_NULL_HANDLE;
static VkFormat vk_depth_fmt = VK_FORMAT_D24_UNORM_S8_UINT;
static VkDeviceSize vk_ubo_align = 256;
static const VkDeviceSize vk_row_align = 1, vk_copy_align = 16;
static const bool vk_local = false;   // buffers without data of their own go to memory only the card sees; here VMA already finds one both see
static void vk_buffer_local(VkDeviceSize, VkBuffer*, VmaAllocation*) {}
static VkSampleCountFlags vk_samples = 1;
static float vk_max_aniso = 1.0f;
static int vk_max_tex = 4096;
static bool vk_clamp = false;
static double vk_tick = 1.0;   // nanoseconds per timestamp unit
static uint32_t vk_max_sbuf = 1u << 27;
static std::string vk_vendor, vk_name, vk_version;

static void vk_close() {
    if (vk_dev) { vkDeviceWaitIdle(vk_dev); if (vk_vma) vmaDestroyAllocator(vk_vma); vkDestroyDevice(vk_dev, nullptr); }
    if (vk_inst) vkDestroyInstance(vk_inst, nullptr);
    vk_vma = nullptr; vk_dev = VK_NULL_HANDLE; vk_inst = VK_NULL_HANDLE;
}
static bool vk_fail(const char* why) { printf("vk: %s\n", why); vk_close(); return false; }

static void (*vk_more)(std::vector<std::string>& in, std::vector<std::string>& de) = nullptr;   // extensions that DLSS asks for (dlss.h)

static bool vk_open(HWND) {
    HMODULE dll = LoadLibraryA("vulkan-1.dll");
    vk_gipa = dll ? (PFN_vkGetInstanceProcAddr)(void*)GetProcAddress(dll, "vkGetInstanceProcAddr") : nullptr;
    if (!vk_gipa) return vk_fail("este equipo no tiene Vulkan (vulkan-1.dll)");
#define X(n) n = (PFN_##n)vk_gipa(nullptr, #n);
    VKF_GLOBAL(X)
#undef X
    uint32_t ver = 0;
    if (!vkCreateInstance || !vkEnumerateInstanceVersion || vkEnumerateInstanceVersion(&ver) != VK_SUCCESS || ver < VK_API_VERSION_1_1) return vk_fail("hace falta Vulkan 1.1");
    VkApplicationInfo ap{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ap.pApplicationName = "TTTRecomp"; ap.apiVersion = ver >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : ver >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;
    std::vector<const char*> ie = {"VK_KHR_surface", "VK_KHR_win32_surface"}; std::vector<std::string> ngi, ngd; if (vk_more) vk_more(ngi, ngd);
    if (auto eie = (PFN_vkEnumerateInstanceExtensionProperties)vk_gipa(nullptr, "vkEnumerateInstanceExtensionProperties")) {
        uint32_t c = 0; eie(nullptr, &c, nullptr); std::vector<VkExtensionProperties> x(c); eie(nullptr, &c, x.data());
        for (auto& s : ngi) { bool in = false, dup = false; for (auto& e : x) in |= s == e.extensionName; for (auto q : ie) dup |= s == q; if (in && !dup) ie.push_back(s.c_str()); }
    }
    const char* dbg = getenv("TTT_VK_DEBUG"); const char* ly[] = {"VK_LAYER_KHRONOS_validation"};
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ii.pApplicationInfo = &ap; ii.enabledExtensionCount = (uint32_t)ie.size(); ii.ppEnabledExtensionNames = ie.data();
    if (dbg && *dbg == '1') { ii.enabledLayerCount = 1; ii.ppEnabledLayerNames = ly; }
    if (vkCreateInstance(&ii, nullptr, &vk_inst) != VK_SUCCESS) return vk_fail("no se pudo iniciar Vulkan");
#define X(n) n = (PFN_##n)vk_gipa(vk_inst, #n); if (!n) return vk_fail("falta " #n);
    VKF_INST(X)
#undef X
    uint32_t n = 0; vkEnumeratePhysicalDevices(vk_inst, &n, nullptr);
    std::vector<VkPhysicalDevice> gp(n); vkEnumeratePhysicalDevices(vk_inst, &n, gp.data());
    const char* want = getenv("TTT_VK_GPU"); int wi = want && *want ? atoi(want) : -1, best = -1, bs = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(gp[i], &p);
        int s = p.apiVersion < VK_API_VERSION_1_1 ? -1 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if ((int)i == wi && s >= 0) s = 9;
        printf("vk: tarjeta %u %s, Vulkan %u.%u\n", i, p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion));
        if (s > bs) { bs = s; best = (int)i; }
    }
    if (best < 0) return vk_fail("ninguna tarjeta compatible");
    vk_gpu = gp[best];
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(vk_gpu, &p);
    vkGetPhysicalDeviceQueueFamilyProperties(vk_gpu, &n, nullptr);
    std::vector<VkQueueFamilyProperties> qf(n); vkGetPhysicalDeviceQueueFamilyProperties(vk_gpu, &n, qf.data());
    vk_family = n;
    for (uint32_t i = 0; i < n; i++) if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) { vk_family = i; break; }
    if (vk_family == n) return vk_fail("la tarjeta no dibuja");
    VkPhysicalDeviceFeatures fe, on{}; vkGetPhysicalDeviceFeatures(vk_gpu, &fe);
    on.samplerAnisotropy = fe.samplerAnisotropy; on.depthClamp = fe.depthClamp; on.dualSrcBlend = fe.dualSrcBlend; if (!fe.dualSrcBlend) printf("vk: la tarjeta no mezcla con dos salidas\n"); on.shaderSampledImageArrayDynamicIndexing = fe.shaderSampledImageArrayDynamicIndexing; vk_clamp = fe.depthClamp;
    float pr = 1.0f; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex = vk_family; qi.queueCount = 1; qi.pQueuePriorities = &pr;
    std::vector<const char*> de = {"VK_KHR_swapchain"};
    vkEnumerateDeviceExtensionProperties(vk_gpu, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> ex(n); vkEnumerateDeviceExtensionProperties(vk_gpu, nullptr, &n, ex.data());
    auto has = [&](const char* s) { for (auto& e : ex) if (!strcmp(e.extensionName, s)) return true; return false; };
    bool dres = has("VK_KHR_create_renderpass2") && has("VK_KHR_depth_stencil_resolve");
    if (dres) { de.push_back("VK_KHR_create_renderpass2"); de.push_back("VK_KHR_depth_stencil_resolve"); }
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.enabledExtensionCount = (uint32_t)de.size(); di.ppEnabledExtensionNames = de.data(); di.pEnabledFeatures = &on;
    // what the upscalers may use of a newer card; if it does not go through, the device is made with the basics
    const uint32_t av = std::min(ap.apiVersion, p.apiVersion); auto gf2 = (PFN_vkGetPhysicalDeviceFeatures2)vk_gipa(vk_inst, "vkGetPhysicalDeviceFeatures2"); bool made = false;
    if (av >= VK_API_VERSION_1_2 && gf2) {
        VkPhysicalDeviceCooperativeMatrixFeaturesKHR cm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR}; VkPhysicalDeviceShaderFloat8FeaturesEXT f8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT};
        VkPhysicalDeviceSubgroupSizeControlFeatures sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES}; VkPhysicalDeviceSynchronization2Features s2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
        VkPhysicalDeviceVulkan13Features v3{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; VkPhysicalDeviceVulkan12Features v2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; VkPhysicalDeviceVulkan11Features v1{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; void* ch = nullptr; auto add = [&](auto& x) { x.pNext = ch; ch = &x; };
        std::vector<const char*> d2 = de;
        for (const char* x : {"VK_KHR_get_memory_requirements2", "VK_KHR_dedicated_allocation"}) if (has(x)) d2.push_back(x);   // the FSR of AMD asks for them by their old names
        if (has("VK_KHR_cooperative_matrix")) { d2.push_back("VK_KHR_cooperative_matrix"); add(cm); }
        if (has("VK_EXT_shader_float8")) { d2.push_back("VK_EXT_shader_float8"); add(f8); }
        VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR dv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR};
        for (const char* x : {"VK_KHR_compute_shader_derivatives", "VK_NV_compute_shader_derivatives"}) if (has(x)) { d2.push_back(x); add(dv); break; }
        for (auto& s : ngd) { bool dup = s == "VK_EXT_buffer_device_address"; for (auto q : d2) dup |= s == q; if (!dup && has(s.c_str())) d2.push_back(s.c_str()); }   // that one is already in as part of Vulkan 1.2
        if (av >= VK_API_VERSION_1_3) add(v3);
        else { if (has("VK_EXT_subgroup_size_control")) { d2.push_back("VK_EXT_subgroup_size_control"); add(sg); } if (has("VK_KHR_synchronization2")) { d2.push_back("VK_KHR_synchronization2"); add(s2); } }
        add(v2); add(v1); f2.pNext = ch; gf2(vk_gpu, &f2);
        cm.cooperativeMatrixRobustBufferAccess = VK_FALSE; v1.protectedMemory = VK_FALSE; v1.multiview = v1.multiviewGeometryShader = v1.multiviewTessellationShader = VK_FALSE; v2.bufferDeviceAddressCaptureReplay = v2.bufferDeviceAddressMultiDevice = VK_FALSE; v3.robustImageAccess = v3.privateData = VK_FALSE;
        VkPhysicalDeviceFeatures b = f2.features; f2.features = on;
        f2.features.shaderInt16 = b.shaderInt16; f2.features.shaderInt64 = b.shaderInt64; f2.features.shaderStorageImageExtendedFormats = b.shaderStorageImageExtendedFormats;
        f2.features.shaderStorageImageReadWithoutFormat = b.shaderStorageImageReadWithoutFormat; f2.features.shaderStorageImageWriteWithoutFormat = b.shaderStorageImageWriteWithoutFormat;
        f2.features.shaderStorageImageArrayDynamicIndexing = b.shaderStorageImageArrayDynamicIndexing; f2.features.shaderStorageBufferArrayDynamicIndexing = b.shaderStorageBufferArrayDynamicIndexing; f2.features.shaderUniformBufferArrayDynamicIndexing = b.shaderUniformBufferArrayDynamicIndexing;
        VkDeviceCreateInfo d3 = di; d3.pNext = &f2; d3.pEnabledFeatures = nullptr; d3.enabledExtensionCount = (uint32_t)d2.size(); d3.ppEnabledExtensionNames = d2.data();
        made = vkCreateDevice(vk_gpu, &d3, nullptr, &vk_dev) == VK_SUCCESS; if (!made) { vk_dev = VK_NULL_HANDLE; printf("vk: sin las funciones extra de la tarjeta\n"); }
    }
    if (!made && vkCreateDevice(vk_gpu, &di, nullptr, &vk_dev) != VK_SUCCESS) return vk_fail("la tarjeta no acepta los requisitos del port");
#define X(n) n = (PFN_##n)vkGetDeviceProcAddr(vk_dev, #n); if (!n) return vk_fail("falta " #n);
    VKF_DEV(X)
#undef X
    if (dres) vk_pass2 = (PFN_vkCreateRenderPass2KHR)vkGetDeviceProcAddr(vk_dev, "vkCreateRenderPass2KHR");
    vkGetDeviceQueue(vk_dev, vk_family, 0, &vk_queue);
    VmaVulkanFunctions vf{}; vf.vkGetInstanceProcAddr = vk_gipa; vf.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo vi{}; vi.physicalDevice = vk_gpu; vi.device = vk_dev; vi.instance = vk_inst; vi.vulkanApiVersion = VK_API_VERSION_1_1; vi.pVulkanFunctions = &vf;
    if (vmaCreateAllocator(&vi, &vk_vma) != VK_SUCCESS) return vk_fail("sin gestor de memoria");
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; vkCreatePipelineCache(vk_dev, &ci, nullptr, &vk_pcache);
    VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(vk_gpu, VK_FORMAT_D24_UNORM_S8_UINT, &fp);
    vk_depth_fmt = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) && (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;
    vk_ubo_align = std::max<VkDeviceSize>(p.limits.minUniformBufferOffsetAlignment, 16);
    vk_samples = p.limits.framebufferColorSampleCounts & p.limits.framebufferDepthSampleCounts & p.limits.framebufferStencilSampleCounts & p.limits.sampledImageColorSampleCounts;
    vk_max_aniso = fe.samplerAnisotropy ? p.limits.maxSamplerAnisotropy : 1.0f; vk_max_tex = (int)p.limits.maxImageDimension2D; vk_max_sbuf = p.limits.maxStorageBufferRange; vk_tick = p.limits.timestampPeriod;
    vk_vendor = p.vendorID == 0x10DE ? "NVIDIA Corporation" : p.vendorID == 0x1002 ? "ATI Technologies Inc." : p.vendorID == 0x8086 ? "Intel" : "Vulkan";
    vk_name = p.deviceName;
    char v[96]; snprintf(v, sizeof(v), "3.3 sobre Vulkan %u.%u, controlador 0x%X", VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), p.driverVersion); vk_version = v;
    printf("vk: %s | %s | %s, profundidad %s\n", vk_vendor.c_str(), vk_name.c_str(), v, vk_depth_fmt == VK_FORMAT_D24_UNORM_S8_UINT ? "24" : "32");
    return true;
}

static void vk_buffer_make(VkDeviceSize n, VkBufferUsageFlags u, bool write, VkBuffer* b, VmaAllocation* m, uint8_t** map) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = n; bi.usage = u;
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | (write ? VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
    ai.requiredFlags = write ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : 0;
    VmaAllocationInfo in{}; *b = VK_NULL_HANDLE; *m = nullptr;
    VkResult r = vmaCreateBuffer(vk_vma, &bi, &ai, b, m, &in);
    *map = r == VK_SUCCESS ? (uint8_t*)in.pMappedData : nullptr;
    if (r != VK_SUCCESS) { static int k = 0; if (k++ < 5) printf("vk: sin memoria para %llu KB (%d)\n", (unsigned long long)n / 1024, (int)r); }
}
