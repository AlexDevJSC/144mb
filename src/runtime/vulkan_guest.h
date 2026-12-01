/* SPDX-License-Identifier: MIT */
#ifndef NT_VULKAN_GUEST_H
#define NT_VULKAN_GUEST_H
#include "ntnative/runtime.h"
#include <vulkan/vulkan.h>
/* Deliberately bounded experimental Vulkan 1.0 subset. All entrypoints use
 * Win64 calling convention; the system Vulkan loader is called in ELF ABI. */
nt_guest_proc NT_MS_ABI nt_vkGetInstanceProcAddr(VkInstance instance,const char *name);
nt_guest_proc NT_MS_ABI nt_vkGetDeviceProcAddr(VkDevice device,const char *name);
VkResult NT_MS_ABI nt_vkEnumerateInstanceVersion(uint32_t *version);
VkResult NT_MS_ABI nt_vkEnumerateInstanceExtensionProperties(const char *layer,uint32_t *count,VkExtensionProperties *props);
VkResult NT_MS_ABI nt_vkEnumerateInstanceLayerProperties(uint32_t *count,VkLayerProperties *props);
VkResult NT_MS_ABI nt_vkCreateInstance(const VkInstanceCreateInfo *info,const VkAllocationCallbacks *allocator,VkInstance *out);
void NT_MS_ABI nt_vkDestroyInstance(VkInstance instance,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkEnumeratePhysicalDevices(VkInstance instance,uint32_t *count,VkPhysicalDevice *devices);
void NT_MS_ABI nt_vkGetPhysicalDeviceProperties(VkPhysicalDevice device,VkPhysicalDeviceProperties *out);
void NT_MS_ABI nt_vkGetPhysicalDeviceFeatures(VkPhysicalDevice device,VkPhysicalDeviceFeatures *out);
void NT_MS_ABI nt_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice device,VkPhysicalDeviceMemoryProperties *out);
void NT_MS_ABI nt_vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice device,uint32_t *count,VkQueueFamilyProperties *out);
VkResult NT_MS_ABI nt_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice device,const char *layer,uint32_t *count,VkExtensionProperties *out);
VkResult NT_MS_ABI nt_vkCreateDevice(VkPhysicalDevice physical,const VkDeviceCreateInfo *info,const VkAllocationCallbacks *allocator,VkDevice *out);
void NT_MS_ABI nt_vkDestroyDevice(VkDevice device,const VkAllocationCallbacks *allocator);
void NT_MS_ABI nt_vkGetDeviceQueue(VkDevice device,uint32_t family,uint32_t index,VkQueue *out);
VkResult NT_MS_ABI nt_vkQueueWaitIdle(VkQueue queue);
VkResult NT_MS_ABI nt_vkDeviceWaitIdle(VkDevice device);
VkResult NT_MS_ABI nt_vkCreateBuffer(VkDevice device,const VkBufferCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkBuffer *out);
void NT_MS_ABI nt_vkDestroyBuffer(VkDevice device,VkBuffer buffer,const VkAllocationCallbacks *allocator);
void NT_MS_ABI nt_vkGetBufferMemoryRequirements(VkDevice device,VkBuffer buffer,VkMemoryRequirements *out);
VkResult NT_MS_ABI nt_vkAllocateMemory(VkDevice device,const VkMemoryAllocateInfo *info,
    const VkAllocationCallbacks *allocator,VkDeviceMemory *out);
void NT_MS_ABI nt_vkFreeMemory(VkDevice device,VkDeviceMemory memory,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkBindBufferMemory(VkDevice device,VkBuffer buffer,VkDeviceMemory memory,VkDeviceSize offset);
VkResult NT_MS_ABI nt_vkMapMemory(VkDevice device,VkDeviceMemory memory,VkDeviceSize offset,VkDeviceSize size,
    VkMemoryMapFlags flags,void **out);
void NT_MS_ABI nt_vkUnmapMemory(VkDevice device,VkDeviceMemory memory);
VkResult NT_MS_ABI nt_vkCreateCommandPool(VkDevice device,const VkCommandPoolCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkCommandPool *out);
VkResult NT_MS_ABI nt_vkResetCommandPool(VkDevice device,VkCommandPool pool,VkCommandPoolResetFlags flags);
void NT_MS_ABI nt_vkDestroyCommandPool(VkDevice device,VkCommandPool pool,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkAllocateCommandBuffers(VkDevice device,const VkCommandBufferAllocateInfo *info,VkCommandBuffer *out);
void NT_MS_ABI nt_vkFreeCommandBuffers(VkDevice device,VkCommandPool pool,uint32_t count,const VkCommandBuffer *commands);
VkResult NT_MS_ABI nt_vkBeginCommandBuffer(VkCommandBuffer command,const VkCommandBufferBeginInfo *info);
VkResult NT_MS_ABI nt_vkEndCommandBuffer(VkCommandBuffer command);
VkResult NT_MS_ABI nt_vkResetCommandBuffer(VkCommandBuffer command,VkCommandBufferResetFlags flags);
void NT_MS_ABI nt_vkCmdFillBuffer(VkCommandBuffer command,VkBuffer buffer,VkDeviceSize offset,VkDeviceSize size,uint32_t data);
void NT_MS_ABI nt_vkCmdCopyBuffer(VkCommandBuffer command,VkBuffer src,VkBuffer dst,uint32_t count,const VkBufferCopy *regions);
VkResult NT_MS_ABI nt_vkCreateFence(VkDevice device,const VkFenceCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkFence *out);
void NT_MS_ABI nt_vkDestroyFence(VkDevice device,VkFence fence,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkGetFenceStatus(VkDevice device,VkFence fence);
VkResult NT_MS_ABI nt_vkResetFences(VkDevice device,uint32_t count,const VkFence *fences);
VkResult NT_MS_ABI nt_vkWaitForFences(VkDevice device,uint32_t count,const VkFence *fences,VkBool32 all,uint64_t timeout);
VkResult NT_MS_ABI nt_vkQueueSubmit(VkQueue queue,uint32_t count,const VkSubmitInfo *info,VkFence fence);
VkResult NT_MS_ABI nt_vkCreateSemaphore(VkDevice device,const VkSemaphoreCreateInfo *info,const VkAllocationCallbacks *allocator,VkSemaphore *out);
void NT_MS_ABI nt_vkDestroySemaphore(VkDevice device,VkSemaphore semaphore,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkCreateWin32SurfaceKHR(VkInstance instance,const void *description,
    const VkAllocationCallbacks *allocator,VkSurfaceKHR *out);
void NT_MS_ABI nt_vkDestroySurfaceKHR(VkInstance instance,VkSurfaceKHR surface,const VkAllocationCallbacks *allocator);
VkBool32 NT_MS_ABI nt_vkGetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice physical,uint32_t family);
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice physical,uint32_t family,
    VkSurfaceKHR surface,VkBool32 *out);
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    VkSurfaceCapabilitiesKHR *out);
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    uint32_t *count,VkSurfaceFormatKHR *out);
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    uint32_t *count,VkPresentModeKHR *out);
VkResult NT_MS_ABI nt_vkCreateSwapchainKHR(VkDevice device,const VkSwapchainCreateInfoKHR *info,
    const VkAllocationCallbacks *allocator,VkSwapchainKHR *out);
void NT_MS_ABI nt_vkDestroySwapchainKHR(VkDevice device,VkSwapchainKHR swap,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkGetSwapchainImagesKHR(VkDevice device,VkSwapchainKHR swap,uint32_t *count,VkImage *out);
VkResult NT_MS_ABI nt_vkAcquireNextImageKHR(VkDevice device,VkSwapchainKHR swap,uint64_t timeout,
    VkSemaphore semaphore,VkFence fence,uint32_t *index);
void NT_MS_ABI nt_vkCmdPipelineBarrier(VkCommandBuffer command,VkPipelineStageFlags src,VkPipelineStageFlags dst,
    VkDependencyFlags flags,uint32_t memory_count,const VkMemoryBarrier *memory,uint32_t buffer_count,
    const VkBufferMemoryBarrier *buffers,uint32_t image_count,const VkImageMemoryBarrier *images);
void NT_MS_ABI nt_vkCmdClearColorImage(VkCommandBuffer command,VkImage image,VkImageLayout layout,
    const VkClearColorValue *color,uint32_t count,const VkImageSubresourceRange *ranges);
VkResult NT_MS_ABI nt_vkQueuePresentKHR(VkQueue queue,const VkPresentInfoKHR *info);
void NT_MS_ABI nt_vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice physical,VkFormat format,VkFormatProperties *out);
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceImageFormatProperties(VkPhysicalDevice physical,VkFormat format,
    VkImageType type,VkImageTiling tiling,VkImageUsageFlags usage,VkImageCreateFlags flags,VkImageFormatProperties *out);
VkResult NT_MS_ABI nt_vkCreateImage(VkDevice device,const VkImageCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkImage *out);
void NT_MS_ABI nt_vkDestroyImage(VkDevice device,VkImage image,const VkAllocationCallbacks *allocator);
void NT_MS_ABI nt_vkGetImageMemoryRequirements(VkDevice device,VkImage image,VkMemoryRequirements *out);
VkResult NT_MS_ABI nt_vkBindImageMemory(VkDevice device,VkImage image,VkDeviceMemory memory,VkDeviceSize offset);
VkResult NT_MS_ABI nt_vkCreateImageView(VkDevice device,const VkImageViewCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkImageView *out);
void NT_MS_ABI nt_vkDestroyImageView(VkDevice device,VkImageView view,const VkAllocationCallbacks *allocator);
void NT_MS_ABI nt_vkCmdCopyBufferToImage(VkCommandBuffer command,VkBuffer buffer,VkImage image,VkImageLayout layout,
    uint32_t count,const VkBufferImageCopy *regions);
void NT_MS_ABI nt_vkCmdCopyImageToBuffer(VkCommandBuffer command,VkImage image,VkImageLayout layout,
    VkBuffer buffer,uint32_t count,const VkBufferImageCopy *regions);
VkResult NT_MS_ABI nt_vkCreateShaderModule(VkDevice device,const VkShaderModuleCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkShaderModule *out);
void NT_MS_ABI nt_vkDestroyShaderModule(VkDevice device,VkShaderModule shader,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkCreateDescriptorSetLayout(VkDevice device,const VkDescriptorSetLayoutCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkDescriptorSetLayout *out);
void NT_MS_ABI nt_vkDestroyDescriptorSetLayout(VkDevice device,VkDescriptorSetLayout layout,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkCreateDescriptorPool(VkDevice device,const VkDescriptorPoolCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkDescriptorPool *out);
void NT_MS_ABI nt_vkDestroyDescriptorPool(VkDevice device,VkDescriptorPool pool,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkAllocateDescriptorSets(VkDevice device,const VkDescriptorSetAllocateInfo *info,VkDescriptorSet *out);
void NT_MS_ABI nt_vkUpdateDescriptorSets(VkDevice device,uint32_t writes,const VkWriteDescriptorSet *info,
    uint32_t copies,const VkCopyDescriptorSet *copy);
VkResult NT_MS_ABI nt_vkCreatePipelineLayout(VkDevice device,const VkPipelineLayoutCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkPipelineLayout *out);
void NT_MS_ABI nt_vkDestroyPipelineLayout(VkDevice device,VkPipelineLayout layout,const VkAllocationCallbacks *allocator);
VkResult NT_MS_ABI nt_vkCreateComputePipelines(VkDevice device,VkPipelineCache cache,uint32_t count,
    const VkComputePipelineCreateInfo *info,const VkAllocationCallbacks *allocator,VkPipeline *out);
void NT_MS_ABI nt_vkDestroyPipeline(VkDevice device,VkPipeline pipeline,const VkAllocationCallbacks *allocator);
void NT_MS_ABI nt_vkCmdBindPipeline(VkCommandBuffer command,VkPipelineBindPoint point,VkPipeline pipeline);
void NT_MS_ABI nt_vkCmdBindDescriptorSets(VkCommandBuffer command,VkPipelineBindPoint point,VkPipelineLayout layout,
    uint32_t first,uint32_t count,const VkDescriptorSet *sets,uint32_t offsets,const uint32_t *dynamic);
void NT_MS_ABI nt_vkCmdDispatch(VkCommandBuffer command,uint32_t x,uint32_t y,uint32_t z);
#endif
