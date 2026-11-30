/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <vulkan/vulkan.h>
int nti_vulkan_devices(uint32_t *n){if(!n)return VK_ERROR_INITIALIZATION_FAILED;VkApplicationInfo a={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="NT-Graphics",.apiVersion=VK_API_VERSION_1_0};VkInstanceCreateInfo c={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&a};VkInstance i;VkResult r=vkCreateInstance(&c,NULL,&i);if(r!=VK_SUCCESS)return r;r=vkEnumeratePhysicalDevices(i,n,NULL);vkDestroyInstance(i,NULL);return r;}
