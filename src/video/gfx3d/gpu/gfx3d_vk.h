/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: a Vulkan device of its own for the Vulkan
 *          backend, with the loader opened at run time so that the
 *          emulator runs unchanged on hosts without Vulkan.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_VK_H
#define VIDEO_GFX3D_VK_H

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

/* The entry points the backend calls, loaded once the device exists. */
#define GFX3D_VK_DEVICE_FUNCTIONS(X) \
    X(AllocateCommandBuffers)        \
    X(AllocateDescriptorSets)        \
    X(AllocateMemory)                \
    X(BeginCommandBuffer)            \
    X(BindBufferMemory)              \
    X(BindImageMemory)               \
    X(CmdBeginRenderPass)            \
    X(CmdBindDescriptorSets)         \
    X(CmdBindPipeline)               \
    X(CmdBindVertexBuffers)          \
    X(CmdClearAttachments)           \
    X(CmdClearColorImage)            \
    X(CmdCopyBufferToImage)          \
    X(CmdCopyImageToBuffer)          \
    X(CmdDraw)                       \
    X(CmdEndRenderPass)              \
    X(CmdPipelineBarrier)            \
    X(CmdSetScissor)                 \
    X(CmdSetViewport)                \
    X(CreateBuffer)                  \
    X(CreateCommandPool)             \
    X(CreateDescriptorPool)          \
    X(CreateDescriptorSetLayout)     \
    X(CreateFence)                   \
    X(CreateFramebuffer)             \
    X(CreateGraphicsPipelines)       \
    X(CreateImage)                   \
    X(CreateImageView)               \
    X(CreatePipelineLayout)          \
    X(CreateRenderPass)              \
    X(CreateSampler)                 \
    X(CreateShaderModule)            \
    X(DestroyBuffer)                 \
    X(DestroyCommandPool)            \
    X(DestroyDescriptorPool)         \
    X(DestroyDescriptorSetLayout)    \
    X(DestroyDevice)                 \
    X(DestroyFence)                  \
    X(DestroyFramebuffer)            \
    X(DestroyImage)                  \
    X(DestroyImageView)              \
    X(DestroyPipeline)               \
    X(DestroyPipelineLayout)         \
    X(DestroyRenderPass)             \
    X(DestroySampler)                \
    X(DestroyShaderModule)           \
    X(DeviceWaitIdle)                \
    X(EndCommandBuffer)              \
    X(FreeMemory)                    \
    X(GetBufferMemoryRequirements)   \
    X(GetDeviceQueue)                \
    X(GetImageMemoryRequirements)    \
    X(InvalidateMappedMemoryRanges)  \
    X(MapMemory)                     \
    X(QueueSubmit)                   \
    X(ResetCommandBuffer)            \
    X(ResetFences)                   \
    X(UpdateDescriptorSets)          \
    X(WaitForFences)

typedef struct gfx3d_vk_t {
    void *library;

    VkInstance       instance;
    VkPhysicalDevice physical;
    VkDevice         device;
    VkQueue          queue;
    uint32_t         queue_family;
    VkCommandPool    pool;

    VkPhysicalDeviceMemoryProperties memory;
    VkPhysicalDeviceLimits           limits;
    VkPhysicalDeviceFeatures         features; /* enabled */

    PFN_vkGetInstanceProcAddr GetInstanceProcAddr;
    PFN_vkDestroyInstance     DestroyInstance;
#define GFX3D_VK_MEMBER(name) PFN_vk##name name;
    GFX3D_VK_DEVICE_FUNCTIONS(GFX3D_VK_MEMBER)
#undef GFX3D_VK_MEMBER
} gfx3d_vk_t;

/* What a buffer's memory is for. */
typedef enum gfx3d_vk_use_t {
    GFX3D_VK_DEVICE,  /* the GPU's alone */
    GFX3D_VK_UPLOAD,  /* written by the CPU, read by the GPU */
    GFX3D_VK_READBACK /* written by the GPU, read by the CPU: cached where the device can */
} gfx3d_vk_use_t;

/* A buffer or image with its own memory. */
typedef struct gfx3d_vk_buffer_t {
    VkBuffer              buffer;
    VkDeviceMemory        memory;
    VkDeviceSize          size;
    VkMemoryPropertyFlags flags;
    void                 *mapped; /* host-visible buffers stay mapped */
} gfx3d_vk_buffer_t;

typedef struct gfx3d_vk_image_t {
    VkImage        image;
    VkImageView    view;
    VkDeviceMemory memory;
} gfx3d_vk_image_t;

/* Opens the loader and makes a device with a graphics queue and the features; 0 when the host has none. */
extern int  gfx3d_vk_open(gfx3d_vk_t *vk, const VkPhysicalDeviceFeatures *features);
extern void gfx3d_vk_close(gfx3d_vk_t *vk);

/* A buffer of usage, mapped unless for the device alone. 0 on failure. */
extern int  gfx3d_vk_buffer(gfx3d_vk_t *vk, gfx3d_vk_buffer_t *buffer, VkDeviceSize size, VkBufferUsageFlags usage,
                            gfx3d_vk_use_t use);
extern void gfx3d_vk_buffer_free(gfx3d_vk_t *vk, gfx3d_vk_buffer_t *buffer);

/* Makes what the GPU wrote to a mapped buffer visible to the CPU. */
extern void gfx3d_vk_buffer_invalidate(gfx3d_vk_t *vk, const gfx3d_vk_buffer_t *buffer);

/* A 2D device-local image of format and usage with a view of aspect. 0 on failure. */
extern int  gfx3d_vk_image(gfx3d_vk_t *vk, gfx3d_vk_image_t *image, VkFormat format, uint32_t width, uint32_t height,
                           VkImageUsageFlags usage, VkImageAspectFlags aspect);
extern void gfx3d_vk_image_free(gfx3d_vk_t *vk, gfx3d_vk_image_t *image);

/* A shader module from SPIR-V words; VK_NULL_HANDLE on failure. */
extern VkShaderModule gfx3d_vk_shader(gfx3d_vk_t *vk, const void *code, size_t size);

#endif /*VIDEO_GFX3D_VK_H*/
