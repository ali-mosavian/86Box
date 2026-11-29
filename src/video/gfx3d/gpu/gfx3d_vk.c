/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the Vulkan device of the Vulkan backend.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/plat_dynld.h>
#include "gfx3d_vk.h"

#if defined(_WIN32)
#    define GFX3D_VK_LIBRARY "vulkan-1.dll"
#elif defined(__APPLE__)
#    define GFX3D_VK_LIBRARY "libvulkan.1.dylib"
#else
#    define GFX3D_VK_LIBRARY "libvulkan.so.1"
#endif

#ifndef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
#    define VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME    "VK_KHR_portability_enumeration"
#    define VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR 0x00000001
#endif
#define GFX3D_VK_PORTABILITY_SUBSET "VK_KHR_portability_subset"

#ifdef ENABLE_GFX3D_LOG
int gfx3d_do_log = ENABLE_GFX3D_LOG;

static void
gfx3d_log(const char *fmt, ...)
{
    va_list ap;

    if (gfx3d_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define gfx3d_log(fmt, ...)
#endif

/* Whether the named extension is in the list. */
static int
has_extension(const VkExtensionProperties *list, uint32_t count, const char *name)
{
    for (uint32_t i = 0; i < count; i++)
        if (!strcmp(list[i].extensionName, name))
            return 1;
    return 0;
}

static int
create_instance(gfx3d_vk_t *vk)
{
    PFN_vkCreateInstance                       create_instance;
    PFN_vkEnumerateInstanceExtensionProperties enumerate;
    VkExtensionProperties                     *available = NULL;
    const char                                *extensions[1];
    VkApplicationInfo                          app;
    VkInstanceCreateInfo                       info;
    uint32_t                                   count   = 0;
    uint32_t                                   enabled = 0;
    VkResult                                   result;

    create_instance = (PFN_vkCreateInstance) vk->GetInstanceProcAddr(NULL, "vkCreateInstance");
    enumerate       = (PFN_vkEnumerateInstanceExtensionProperties) vk->GetInstanceProcAddr(NULL, "vkEnumerateInstanceExtensionProperties");
    if (!create_instance || !enumerate)
        return 0;
    if ((enumerate(NULL, &count, NULL) == VK_SUCCESS) && count) {
        available = (VkExtensionProperties *) calloc(count, sizeof(VkExtensionProperties));
        if (available && (enumerate(NULL, &count, available) != VK_SUCCESS))
            count = 0;
    }

    memset(&app, 0, sizeof(app));
    app.sType       = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pEngineName = "86Box gfx3d";
    app.apiVersion  = VK_API_VERSION_1_0;

    memset(&info, 0, sizeof(info));
    info.sType            = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    /* MoltenVK lists its devices only to instances that take portability devices */
    if (available && has_extension(available, count, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions[enabled++] = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    info.enabledExtensionCount   = enabled;
    info.ppEnabledExtensionNames = extensions;
    result                       = create_instance(&info, NULL, &vk->instance);
    free(available);
    if (result != VK_SUCCESS) {
        gfx3d_log("gfx3d: vkCreateInstance failed (%d)\n", result);
        return 0;
    }
    vk->DestroyInstance = (PFN_vkDestroyInstance) vk->GetInstanceProcAddr(vk->instance, "vkDestroyInstance");
    return vk->DestroyInstance != NULL;
}

/* Rank of a device type: a discrete GPU first, then an integrated one, then any other. */
static int
device_rank(VkPhysicalDeviceType type)
{
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return 3;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return 2;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return 0;
        default:
            return 1;
    }
}

/* Whether the device has every feature wanted; the struct holds VkBool32 members only. */
static int
has_features(const VkPhysicalDeviceFeatures *have, const VkPhysicalDeviceFeatures *want)
{
    const VkBool32 *h = (const VkBool32 *) have;
    const VkBool32 *w = (const VkBool32 *) want;

    for (size_t i = 0; i < (sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32)); i++)
        if (w[i] && !h[i])
            return 0;
    return 1;
}

static int
choose_device(gfx3d_vk_t *vk)
{
    PFN_vkEnumeratePhysicalDevices               enumerate  = (PFN_vkEnumeratePhysicalDevices) vk->GetInstanceProcAddr(vk->instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties            properties = (PFN_vkGetPhysicalDeviceProperties) vk->GetInstanceProcAddr(vk->instance, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families   = (PFN_vkGetPhysicalDeviceQueueFamilyProperties) vk->GetInstanceProcAddr(vk->instance,
                                                                                                                                     "vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkGetPhysicalDeviceMemoryProperties      memory     = (PFN_vkGetPhysicalDeviceMemoryProperties) vk->GetInstanceProcAddr(vk->instance,
                                                                                                                                "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkGetPhysicalDeviceFeatures              features   = (PFN_vkGetPhysicalDeviceFeatures) vk->GetInstanceProcAddr(vk->instance, "vkGetPhysicalDeviceFeatures");
    VkPhysicalDevice                            *devices    = NULL;
    uint32_t                                     count      = 0;
    int                                          best       = -1;

    if (!enumerate || !properties || !families || !memory || !features)
        return 0;
    if ((enumerate(vk->instance, &count, NULL) != VK_SUCCESS) || !count)
        return 0;
    devices = (VkPhysicalDevice *) calloc(count, sizeof(VkPhysicalDevice));
    if (!devices || (enumerate(vk->instance, &count, devices) != VK_SUCCESS)) {
        free(devices);
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        VkQueueFamilyProperties    queues[16];
        VkPhysicalDeviceProperties props;
        VkPhysicalDeviceFeatures   has;
        uint32_t                   nqueues = 16;

        properties(devices[i], &props);
        features(devices[i], &has);
        if (!has_features(&has, &vk->features)) {
            gfx3d_log("gfx3d: Vulkan device %s lacks a feature\n", props.deviceName);
            continue;
        }
        families(devices[i], &nqueues, queues);
        for (uint32_t q = 0; q < nqueues; q++)
            if ((queues[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (device_rank(props.deviceType) > best)) {
                best             = device_rank(props.deviceType);
                vk->physical     = devices[i];
                vk->queue_family = q;
                vk->limits       = props.limits;
                gfx3d_log("gfx3d: Vulkan device %s\n", props.deviceName);
                break;
            }
    }
    free(devices);
    if (best < 0)
        return 0;
    memory(vk->physical, &vk->memory);
    return 1;
}

static int
create_device(gfx3d_vk_t *vk)
{
    PFN_vkCreateDevice                       create_device = (PFN_vkCreateDevice) vk->GetInstanceProcAddr(vk->instance, "vkCreateDevice");
    PFN_vkGetDeviceProcAddr                  get_device    = (PFN_vkGetDeviceProcAddr) vk->GetInstanceProcAddr(vk->instance, "vkGetDeviceProcAddr");
    PFN_vkEnumerateDeviceExtensionProperties enumerate     = (PFN_vkEnumerateDeviceExtensionProperties) vk->GetInstanceProcAddr(vk->instance,
                                                                                                                                "vkEnumerateDeviceExtensionProperties");
    VkExtensionProperties                   *available     = NULL;
    const char                              *extensions[1];
    const float                              priority = 1.0f;
    VkDeviceQueueCreateInfo                  queue;
    VkDeviceCreateInfo                       info;
    uint32_t                                 count   = 0;
    uint32_t                                 enabled = 0;
    VkResult                                 result;

    if (!create_device || !get_device || !enumerate)
        return 0;
    if ((enumerate(vk->physical, NULL, &count, NULL) == VK_SUCCESS) && count) {
        available = (VkExtensionProperties *) calloc(count, sizeof(VkExtensionProperties));
        if (available && (enumerate(vk->physical, NULL, &count, available) != VK_SUCCESS))
            count = 0;
    }
    /* a portability device must be told that the backend accepts its subset */
    if (available && has_extension(available, count, GFX3D_VK_PORTABILITY_SUBSET))
        extensions[enabled++] = GFX3D_VK_PORTABILITY_SUBSET;
    free(available);

    memset(&queue, 0, sizeof(queue));
    queue.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue.queueFamilyIndex = vk->queue_family;
    queue.queueCount       = 1;
    queue.pQueuePriorities = &priority;

    memset(&info, 0, sizeof(info));
    info.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount    = 1;
    info.pQueueCreateInfos       = &queue;
    info.enabledExtensionCount   = enabled;
    info.ppEnabledExtensionNames = extensions;
    info.pEnabledFeatures        = &vk->features;
    result                       = create_device(vk->physical, &info, NULL, &vk->device);
    if (result != VK_SUCCESS) {
        gfx3d_log("gfx3d: vkCreateDevice failed (%d)\n", result);
        return 0;
    }

#define GFX3D_VK_LOAD(name)                                              \
    vk->name = (PFN_vk##name) get_device(vk->device, "vk" #name);        \
    if (!vk->name) {                                                     \
        gfx3d_log("gfx3d: Vulkan entry point vk%s is missing\n", #name); \
        return 0;                                                        \
    }
    GFX3D_VK_DEVICE_FUNCTIONS(GFX3D_VK_LOAD)
#undef GFX3D_VK_LOAD

    vk->GetDeviceQueue(vk->device, vk->queue_family, 0, &vk->queue);
    return 1;
}

static int
create_pool(gfx3d_vk_t *vk)
{
    VkCommandPoolCreateInfo info;

    memset(&info, 0, sizeof(info));
    info.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    info.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    info.queueFamilyIndex = vk->queue_family;
    return vk->CreateCommandPool(vk->device, &info, NULL, &vk->pool) == VK_SUCCESS;
}

int
gfx3d_vk_open(gfx3d_vk_t *vk, const VkPhysicalDeviceFeatures *features)
{
    dllimp_t imports[] = {
        { "vkGetInstanceProcAddr", &vk->GetInstanceProcAddr },
        { NULL,                    NULL                     }
    };

    memset(vk, 0, sizeof(gfx3d_vk_t));
    vk->features = *features;
    vk->library = dynld_module(GFX3D_VK_LIBRARY, imports);
    if (!vk->library) {
        gfx3d_log("gfx3d: no Vulkan loader (%s)\n", GFX3D_VK_LIBRARY);
        return 0;
    }
    if (create_instance(vk) && choose_device(vk) && create_device(vk) && create_pool(vk))
        return 1;
    gfx3d_vk_close(vk);
    return 0;
}

void
gfx3d_vk_close(gfx3d_vk_t *vk)
{
    if (vk->device) {
        if (vk->DeviceWaitIdle)
            vk->DeviceWaitIdle(vk->device);
        if (vk->pool)
            vk->DestroyCommandPool(vk->device, vk->pool, NULL);
        if (vk->DestroyDevice)
            vk->DestroyDevice(vk->device, NULL);
    }
    if (vk->instance && vk->DestroyInstance)
        vk->DestroyInstance(vk->instance, NULL);
    dynld_close(vk->library);
    memset(vk, 0, sizeof(gfx3d_vk_t));
}

/* A memory type of the bits with the properties; -1 when there is none. */
static int
memory_type(const gfx3d_vk_t *vk, uint32_t bits, VkMemoryPropertyFlags flags)
{
    for (uint32_t i = 0; i < vk->memory.memoryTypeCount; i++)
        if ((bits & (1u << i)) && ((vk->memory.memoryTypes[i].propertyFlags & flags) == flags))
            return (int) i;
    return -1;
}

static int
allocate_type(gfx3d_vk_t *vk, const VkMemoryRequirements *req, int type, VkDeviceMemory *memory)
{
    VkMemoryAllocateInfo info;

    memset(&info, 0, sizeof(info));
    info.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    info.allocationSize  = req->size;
    info.memoryTypeIndex = (uint32_t) type;
    return vk->AllocateMemory(vk->device, &info, NULL, memory) == VK_SUCCESS;
}

static int
allocate(gfx3d_vk_t *vk, const VkMemoryRequirements *req, VkMemoryPropertyFlags flags, VkDeviceMemory *memory)
{
    const int type = memory_type(vk, req->memoryTypeBits, flags);

    return (type >= 0) && allocate_type(vk, req, type, memory);
}

/* The memory type for a use: the first that has the properties of the first set in its list that one has. */
static int
memory_for(const gfx3d_vk_t *vk, uint32_t bits, gfx3d_vk_use_t use)
{
    static const VkMemoryPropertyFlags device[]   = { VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0 };
    static const VkMemoryPropertyFlags upload[]   = { VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0 };
    static const VkMemoryPropertyFlags readback[] = { VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0 };
    const VkMemoryPropertyFlags       *wanted     = (use == GFX3D_VK_DEVICE) ? device : ((use == GFX3D_VK_UPLOAD) ? upload : readback);

    for (; *wanted; wanted++) {
        const int type = memory_type(vk, bits, *wanted);

        if (type >= 0)
            return type;
    }
    return -1;
}

int
gfx3d_vk_buffer(gfx3d_vk_t *vk, gfx3d_vk_buffer_t *buffer, VkDeviceSize size, VkBufferUsageFlags usage, gfx3d_vk_use_t use)
{
    VkBufferCreateInfo   info;
    VkMemoryRequirements req;
    int                  type;

    memset(buffer, 0, sizeof(gfx3d_vk_buffer_t));
    memset(&info, 0, sizeof(info));
    info.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size        = size;
    info.usage       = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vk->CreateBuffer(vk->device, &info, NULL, &buffer->buffer) != VK_SUCCESS)
        return 0;
    vk->GetBufferMemoryRequirements(vk->device, buffer->buffer, &req);
    type = memory_for(vk, req.memoryTypeBits, use);
    if ((type < 0) || !allocate_type(vk, &req, type, &buffer->memory) || (vk->BindBufferMemory(vk->device, buffer->buffer, buffer->memory, 0) != VK_SUCCESS)
        || ((use != GFX3D_VK_DEVICE) && (vk->MapMemory(vk->device, buffer->memory, 0, VK_WHOLE_SIZE, 0, &buffer->mapped) != VK_SUCCESS))) {
        gfx3d_vk_buffer_free(vk, buffer);
        return 0;
    }
    buffer->size  = size;
    buffer->flags = vk->memory.memoryTypes[type].propertyFlags;
    return 1;
}

void
gfx3d_vk_buffer_invalidate(gfx3d_vk_t *vk, const gfx3d_vk_buffer_t *buffer)
{
    VkMappedMemoryRange range;

    if (!buffer->mapped || (buffer->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
        return;
    memset(&range, 0, sizeof(range));
    range.sType  = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = buffer->memory;
    range.size   = VK_WHOLE_SIZE;
    vk->InvalidateMappedMemoryRanges(vk->device, 1, &range);
}

void
gfx3d_vk_buffer_free(gfx3d_vk_t *vk, gfx3d_vk_buffer_t *buffer)
{
    if (buffer->buffer)
        vk->DestroyBuffer(vk->device, buffer->buffer, NULL);
    if (buffer->memory)
        vk->FreeMemory(vk->device, buffer->memory, NULL);
    memset(buffer, 0, sizeof(gfx3d_vk_buffer_t));
}

int
gfx3d_vk_image(gfx3d_vk_t *vk, gfx3d_vk_image_t *image, VkFormat format, uint32_t width, uint32_t height,
               VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
    VkImageCreateInfo     info;
    VkImageViewCreateInfo view;
    VkMemoryRequirements  req;

    memset(image, 0, sizeof(gfx3d_vk_image_t));
    memset(&info, 0, sizeof(info));
    info.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType     = VK_IMAGE_TYPE_2D;
    info.format        = format;
    info.extent.width  = width;
    info.extent.height = height;
    info.extent.depth  = 1;
    info.mipLevels     = 1;
    info.arrayLayers   = 1;
    info.samples       = VK_SAMPLE_COUNT_1_BIT;
    info.tiling        = VK_IMAGE_TILING_OPTIMAL;
    info.usage         = usage;
    info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk->CreateImage(vk->device, &info, NULL, &image->image) != VK_SUCCESS)
        return 0;
    vk->GetImageMemoryRequirements(vk->device, image->image, &req);
    if (!allocate(vk, &req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &image->memory)
        || (vk->BindImageMemory(vk->device, image->image, image->memory, 0) != VK_SUCCESS)) {
        gfx3d_vk_image_free(vk, image);
        return 0;
    }
    memset(&view, 0, sizeof(view));
    view.sType                       = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image                       = image->image;
    view.viewType                    = VK_IMAGE_VIEW_TYPE_2D;
    view.format                      = format;
    view.subresourceRange.aspectMask = aspect;
    view.subresourceRange.levelCount = 1;
    view.subresourceRange.layerCount = 1;
    if (vk->CreateImageView(vk->device, &view, NULL, &image->view) != VK_SUCCESS) {
        gfx3d_vk_image_free(vk, image);
        return 0;
    }
    return 1;
}

void
gfx3d_vk_image_free(gfx3d_vk_t *vk, gfx3d_vk_image_t *image)
{
    if (image->view)
        vk->DestroyImageView(vk->device, image->view, NULL);
    if (image->image)
        vk->DestroyImage(vk->device, image->image, NULL);
    if (image->memory)
        vk->FreeMemory(vk->device, image->memory, NULL);
    memset(image, 0, sizeof(gfx3d_vk_image_t));
}

VkShaderModule
gfx3d_vk_shader(gfx3d_vk_t *vk, const void *code, size_t size)
{
    VkShaderModuleCreateInfo info;
    VkShaderModule           module = VK_NULL_HANDLE;

    memset(&info, 0, sizeof(info));
    info.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = size;
    info.pCode    = (const uint32_t *) code;
    if (vk->CreateShaderModule(vk->device, &info, NULL, &module) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return module;
}
