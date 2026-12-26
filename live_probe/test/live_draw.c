/* Headless check of live mode: count vertex shader runs while the control file changes. argv: vert.spv ctlfile token */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
static void put(const char *p, const char *t) { FILE *f = fopen(p, "w"); fputs(t, f); fclose(f); }
int main(int c, char **v) { (void)c; FILE *f = fopen(v[1], "rb"); static uint32_t code[4096]; size_t z = fread(code, 1, sizeof code, f); fclose(f);
  VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
  VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai}; VkInstance in; if (vkCreateInstance(&ii, 0, &in)) return 1;
  VkPhysicalDevice pd[8]; uint32_t n = 8; vkEnumeratePhysicalDevices(in, &n, pd);
  for (uint32_t g = 0; g < n; g++) { VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd[g], &pp); float q = 1;
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &q};
    VkPhysicalDeviceVulkan13Features f3 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = 1, .synchronization2 = 1};
    VkPhysicalDeviceFeatures f1 = {.pipelineStatisticsQuery = 1};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f3, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .pEnabledFeatures = &f1}; VkDevice d; if (vkCreateDevice(pd[g], &di, 0, &d)) return 2;
    VkQueue qu; vkGetDeviceQueue(d, 0, 0, &qu);
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = z, .pCode = code}; VkShaderModule m; if (vkCreateShaderModule(d, &mi, 0, &m)) return 3;
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; VkPipelineLayout l; vkCreatePipelineLayout(d, &li, 0, &l);
    VkPipelineShaderStageCreateInfo st = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = m, .pName = "main"};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .rasterizerDiscardEnable = 1, .lineWidth = 1};
    VkPipelineRenderingCreateInfo pr = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &pr, .stageCount = 1, .pStages = &st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pRasterizationState = &rs, .layout = l};
    VkPipeline p; if (vkCreateGraphicsPipelines(d, 0, 1, &gi, 0, &p)) return 4;
    VkQueryPoolCreateInfo qp = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS, .queryCount = 1, .pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT}; VkQueryPool Q; vkCreateQueryPool(d, &qp, 0, &Q);
    VkCommandPoolCreateInfo cp = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT}; VkCommandPool P; vkCreateCommandPool(d, &cp, 0, &P);
    VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = P, .commandBufferCount = 1}; VkCommandBuffer b; vkAllocateCommandBuffers(d, &ca, &b);
    printf("%s:", pp.deviceName); const char *tok[] = {"", v[3], "", "particles", "ffffffffffffffff", ""}; double cost = 0;
    for (int s = 0; s < 6; s++) { put(v[2], tok[s]); uint64_t got = 0;
      for (int k = 0; k < 3; k++) { usleep(120000);
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(b, &bi); vkCmdResetQueryPool(b, Q, 0, 1); vkCmdBeginQuery(b, Q, 0, 0);
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, {16, 16}}, .layerCount = 1}; vkCmdBeginRendering(b, &ri);
        vkCmdBindPipeline(b, VK_PIPELINE_BIND_POINT_GRAPHICS, p); struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < 1000; i++) vkCmdDraw(b, 3, 1, 0, 0);
        clock_gettime(CLOCK_MONOTONIC, &t1); cost = (t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3;
        vkCmdEndRendering(b); vkCmdEndQuery(b, Q, 0); vkEndCommandBuffer(b);
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &b}; vkQueueSubmit(qu, 1, &si, 0); vkQueueWaitIdle(qu);
        vkGetQueryPoolResults(d, Q, 0, 1, 8, &got, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT); }
      printf(" [%s]=%llu", tok[s], (unsigned long long)got); }
    printf(" (1000 draws %.0f us)\n", cost); vkDestroyDevice(d, 0); }
  return 0; }
