/* Draw a ribbon vertex shader with made-up particles while switching variants. argv: vert.spv ctlfile */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static void put(const char *p, const char *t) { FILE *f = fopen(p, "w"); fputs(t, f); fclose(f); }
#define CK(x) do { VkResult r_ = (x); if (r_) { printf("FAIL %s = %d\n", #x, r_); return 1; } } while (0)
static VkPhysicalDeviceMemoryProperties mp;
static VkBuffer mk(VkDevice d, size_t z, VkBufferUsageFlags u, void **v) { VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = z, .usage = u}; VkBuffer b; vkCreateBuffer(d, &bi, 0, &b);
  VkMemoryRequirements q; vkGetBufferMemoryRequirements(d, b, &q); uint32_t t = 0; while (!(q.memoryTypeBits >> t & 1 && (mp.memoryTypes[t].propertyFlags & 6) == 6)) t++;
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = q.size, .memoryTypeIndex = t}; VkDeviceMemory m; vkAllocateMemory(d, &ai, 0, &m); vkBindBufferMemory(d, b, m, 0); vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, v); memset(*v, 0, z); return b; }
int main(int c, char **v) { (void)c; FILE *f = fopen(v[1], "rb"); static uint32_t code[65536]; size_t z = fread(code, 1, sizeof code, f); fclose(f);
  VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
  VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai}; VkInstance in; CK(vkCreateInstance(&ii, 0, &in));
  VkPhysicalDevice pd[8]; uint32_t n = 8; vkEnumeratePhysicalDevices(in, &n, pd); uint32_t g = atoi(v[3]); if (g >= n) return 0;
  VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd[g], &pp); vkGetPhysicalDeviceMemoryProperties(pd[g], &mp); float q = 1; printf("%s: ", pp.deviceName); fflush(stdout);
  VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &q};
  VkPhysicalDeviceVulkan13Features f3 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = 1};
  VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f3, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi}; VkDevice d; for (int k = 0; k < 2; k++) { CK(vkCreateDevice(pd[g], &di, 0, &d)); vkDestroyDevice(d, 0); } /* like the game */ CK(vkCreateDevice(pd[g], &di, 0, &d));
  VkQueue qu; vkGetDeviceQueue(d, 0, 0, &qu);
  VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = z, .pCode = code}; VkShaderModule m; CK(vkCreateShaderModule(d, &mi, 0, &m));
  int tb[8][3] = {{1,28,7},{1,33,4},{2,43,7},{2,45,7},{2,46,7},{6,0,6},{7,0,6},{8,0,6}}; VkDescriptorSetLayout sl[9]; VkDescriptorSet ds[9];
  VkDescriptorPoolSize ps[3] = {{7,16},{4,4},{6,16}}; VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 9, .poolSizeCount = 3, .pPoolSizes = ps}; VkDescriptorPool dp; CK(vkCreateDescriptorPool(d, &pi, 0, &dp));
  for (int s = 0; s < 9; s++) { VkDescriptorSetLayoutBinding b[4]; uint32_t k = 0; for (int i = 0; i < 8; i++) if (tb[i][0] == s) b[k++] = (VkDescriptorSetLayoutBinding){tb[i][1], tb[i][2], 1, VK_SHADER_STAGE_VERTEX_BIT, 0};
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = k, .pBindings = b}; CK(vkCreateDescriptorSetLayout(d, &li, 0, &sl[s])); }
  VkDescriptorSetAllocateInfo da = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 9, .pSetLayouts = sl}; CK(vkAllocateDescriptorSets(d, &da, ds));
  uint32_t *map[8];
  for (int i = 0; i < 8; i++) { VkBuffer b = mk(d, 65536, i == 1 ? VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT : i < 5 ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, (void **)&map[i]); VkDescriptorBufferInfo x = {b, 0, 65536}; VkBufferView bv = 0;
    if (i == 1) { VkBufferViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = b, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .range = 4096}; CK(vkCreateBufferView(d, &vi, 0, &bv)); }
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds[tb[i][0]], .dstBinding = tb[i][1], .descriptorCount = 1, .descriptorType = tb[i][2], .pBufferInfo = &x, .pTexelBufferView = &bv}; vkUpdateDescriptorSets(d, 1, &w, 0, 0); }
  map[7][0] = 32; for (int i = 0; i < 32; i++) map[3][i] = i;                                   /* 32 instances, identity order */
  float id[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; memcpy(map[0], id, 64);                  /* identity scene transform */
  int stride = atoi(v[4]) / 4, pos = atoi(v[5]) / 4; for (int i = 0; i < 32; i++) { float x = i * 10.0f + 1; memcpy(&map[2][i * stride + pos], &x, 4); }
  VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 9, .pSetLayouts = sl}; VkPipelineLayout l; CK(vkCreatePipelineLayout(d, &li, 0, &l));
  VkPipelineShaderStageCreateInfo st = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = m, .pName = "main"};
  VkVertexInputBindingDescription vb = {0, 8, 0}; VkVertexInputAttributeDescription va = {0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
  VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &vb, .vertexAttributeDescriptionCount = 1, .pVertexAttributeDescriptions = &va};
  VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
  VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .rasterizerDiscardEnable = 1, .lineWidth = 1};
  VkPipelineRenderingCreateInfo pr = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &pr, .stageCount = 1, .pStages = &st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pRasterizationState = &rs, .layout = l};
  VkPipeline p; CK(vkCreateGraphicsPipelines(d, 0, 1, &gi, 0, &p)); void *vm; VkBuffer vbuf = mk(d, 4096, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vm); (void)vm;
  VkCommandPoolCreateInfo cp = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = 2}; VkCommandPool P; vkCreateCommandPool(d, &cp, 0, &P);
  VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = P, .commandBufferCount = 1}; VkCommandBuffer b; vkAllocateCommandBuffers(d, &ca, &b);
  const char *tok[] = {"", "alt1", "alt2 barrier", "alt3", "alt4 barrier", "alt4 snaptest", ""};
  for (int s = 0; s < 7; s++) { put(v[2], tok[s]); for (int k = 0; k < 3; k++) { usleep(120000);
      VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(b, &bi);
      VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, {16, 16}}, .layerCount = 1}; vkCmdBeginRendering(b, &ri);
      vkCmdBindPipeline(b, 0, p); vkCmdBindDescriptorSets(b, 0, l, 0, 9, ds, 0, 0); VkDeviceSize o = 0; vkCmdBindVertexBuffers(b, 0, 1, &vbuf, &o); vkCmdDraw(b, 3, 32, 0, 0);
      vkCmdEndRendering(b); vkEndCommandBuffer(b); VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &b}; CK(vkQueueSubmit(qu, 1, &si, 0)); CK(vkQueueWaitIdle(qu)); } }
  printf("all steps ran\n"); vkDestroyDevice(d, 0); return 0; }
