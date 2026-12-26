/* Compile a compute shader on GPU n as the game would and report the SIMD width the driver built. argv: spv bindings gpu */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int c, char **v) { (void)c; static uint32_t code[1 << 18]; FILE *f = fopen(v[1], "rb"); size_t z = fread(code, 1, sizeof code, f); fclose(f);
  VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3}; VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai}; VkInstance in; if (vkCreateInstance(&ii, 0, &in)) return 1;
  VkPhysicalDevice pd[8]; uint32_t n = 8; vkEnumeratePhysicalDevices(in, &n, pd); uint32_t g = atoi(v[3]); if (g >= n) return 0;
  VkPhysicalDeviceVulkan13Properties p13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES}; VkPhysicalDeviceVulkan11Properties p11 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES, .pNext = &p13}; VkPhysicalDeviceProperties2 pp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p11}; vkGetPhysicalDeviceProperties2(pd[g], &pp);
  printf("%s driver %s: reported subgroupSize=%u min=%u max=%u\n", pp.properties.deviceName, "", p11.subgroupSize, p13.minSubgroupSize, p13.maxSubgroupSize);
  VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR ef = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR, .pipelineExecutableInfo = 1};
  VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &ef, .subgroupSizeControl = 1, .computeFullSubgroups = 1};
  VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13, .runtimeDescriptorArray = 1};
  const char *ex = VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME; float q = 1; VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &q};
  VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f12, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .enabledExtensionCount = 1, .ppEnabledExtensionNames = &ex}; VkDevice d; if (vkCreateDevice(pd[g], &di, 0, &d)) { puts("no device"); return 1; }
  VkDescriptorSetLayoutBinding b[16][32]; uint32_t nb[16] = {0}; int s, bi, t, k; f = fopen(v[2], "r"); while (fscanf(f, "%d %d %d %d", &s, &bi, &t, &k) == 4) b[s][nb[s]++] = (VkDescriptorSetLayoutBinding){bi, t, k, VK_SHADER_STAGE_COMPUTE_BIT, 0}; fclose(f);
  VkDescriptorSetLayout sl[9]; for (s = 0; s < 9; s++) { VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = nb[s], .pBindings = b[s]}; if (vkCreateDescriptorSetLayout(d, &li, 0, &sl[s])) return 2; }
  VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 9, .pSetLayouts = sl}; VkPipelineLayout l; if (vkCreatePipelineLayout(d, &pl, 0, &l)) return 3;
  VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = z, .pCode = code}; VkShaderModule m; if (vkCreateShaderModule(d, &mi, 0, &m)) return 4;
  PFN_vkGetPipelineExecutablePropertiesKHR gp = (void *)vkGetDeviceProcAddr(d, "vkGetPipelineExecutablePropertiesKHR"); PFN_vkGetPipelineExecutableStatisticsKHR gs = (void *)vkGetDeviceProcAddr(d, "vkGetPipelineExecutableStatisticsKHR");
  const char *nm[] = {"default", "allow varying", "require full", "varying+full", "required 16", "required 32"};
  for (int i = 0; i < 6; i++) { VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = i == 4 ? 16 : 32};
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = i > 3 ? &rs : 0, .flags = i < 4 ? i : 0, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}, .layout = l}; VkPipeline p;
    VkResult r = vkCreateComputePipelines(d, 0, 1, &ci, 0, &p); if (r) { printf("  %-14s create failed %d\n", nm[i], r); continue; }
    VkPipelineInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, .pipeline = p}; VkPipelineExecutablePropertiesKHR e[8]; for (int j = 0; j < 8; j++) e[j] = (VkPipelineExecutablePropertiesKHR){.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR}; uint32_t ne = 8; gp(d, &pi, &ne, e);
    for (uint32_t j = 0; j < ne; j++) { printf("  %-14s built: %s, subgroupSize %u", nm[i], e[j].name, e[j].subgroupSize); VkPipelineExecutableInfoKHR xi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, .pipeline = p, .executableIndex = j}; VkPipelineExecutableStatisticKHR st[64]; for (int y = 0; y < 64; y++) st[y] = (VkPipelineExecutableStatisticKHR){.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR}; uint32_t ns = 64; gs(d, &xi, &ns, st);
      for (uint32_t y = 0; y < ns; y++) if (strstr(st[y].name, "SEND") || strstr(st[y].name, "nstruction Count") || strstr(st[y].name, "pill")) printf(", %s %llu", st[y].name, (unsigned long long)st[y].value.u64); puts(""); } }
  return 0; }
