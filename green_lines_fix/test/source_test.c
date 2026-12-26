/* Run source.comp for several source positions. The emitter is at (5000, 3000, -100). argv: comp.spv gpu */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CK(x) do { VkResult r_ = (x); if (r_) { printf("FAIL %s = %d\n", #x, r_); return 1; } } while (0)
int main(int c, char **v) { (void)c; FILE *f = fopen(v[1], "rb"); static uint32_t code[4096]; size_t z = fread(code, 1, sizeof code, f); fclose(f);
  VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3}; VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai}; VkInstance in; CK(vkCreateInstance(&ii, 0, &in));
  VkPhysicalDevice pd[8]; uint32_t n = 8; vkEnumeratePhysicalDevices(in, &n, pd); uint32_t g = atoi(v[2]); if (g >= n) return 0;
  VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd[g], &pp); VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd[g], &mp); printf("%s:", pp.deviceName); float q = 1;
  VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &q}; VkPhysicalDeviceVulkan13Features f3 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f3, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi}; VkDevice d; CK(vkCreateDevice(pd[g], &di, 0, &d)); VkQueue qu; vkGetDeviceQueue(d, 0, 0, &qu);
  VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}; VkBuffer b; vkCreateBuffer(d, &bi, 0, &b); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(d, b, &mr); uint32_t t = 0; while (!(mr.memoryTypeBits >> t & 1 && (mp.memoryTypes[t].propertyFlags & 6) == 6)) t++;
  VkMemoryAllocateInfo ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t}; VkDeviceMemory m; vkAllocateMemory(d, &ma, 0, &m); vkBindBufferMemory(d, b, m, 0); uint32_t *map; vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, (void **)&map);
  VkDescriptorSetLayoutBinding lb = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}; VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &lb}; VkDescriptorSetLayout sl; vkCreateDescriptorSetLayout(d, &li, 0, &sl);
  VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}; VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps}; VkDescriptorPool dp; vkCreateDescriptorPool(d, &pi, 0, &dp);
  VkDescriptorSetAllocateInfo da = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &sl}; VkDescriptorSet ds; CK(vkAllocateDescriptorSets(d, &da, &ds)); VkDescriptorBufferInfo dbi = {b, 0, 256}; VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi}; vkUpdateDescriptorSets(d, 1, &w, 0, 0);
  VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &sl}; VkPipelineLayout l; vkCreatePipelineLayout(d, &pl, 0, &l);
  VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = z, .pCode = code}; VkShaderModule sm; CK(vkCreateShaderModule(d, &mi, 0, &sm));
  VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .flags = 0, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = "main"}, .layout = l}; VkPipeline p; CK(vkCreateComputePipelines(d, 0, 1, &ci, 0, &p));
  VkCommandPoolCreateInfo cp = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = 2}; VkCommandPool P; vkCreateCommandPool(d, &cp, 0, &P); VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = P, .commandBufferCount = 1}; VkCommandBuffer cb; vkAllocateCommandBuffers(d, &ca, &cb);
  const char *name[] = {"empty", "empty, z set", "real, far", "real, near", "real, x is 0"};
  float src[][3] = {{0, 0, 0}, {0, 0, -52}, {4000, 3000, -100}, {4950, 3000, -100}, {0, 3000, -100}};
  for (int k = 0; k < 5; k++) { float *m = (float *)map; memset(map, 0, 256); m[4] = 5000; m[5] = 3000; m[6] = -100; memcpy(&m[20], src[k], 12);
  VkCommandBufferBeginInfo bg = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(cb, &bg); vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, l, 0, 1, &ds, 0, 0); vkCmdDispatch(cb, 1, 1, 1); vkEndCommandBuffer(cb);
  VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb}; CK(vkQueueSubmit(qu, 1, &si, 0)); CK(vkQueueWaitIdle(qu));
  printf(" [%s]=%u", name[k], map[0]); }
  printf("\n"); vkDestroyShaderModule(d, sm, 0); vkDestroyDevice(d, 0); return 0; }
