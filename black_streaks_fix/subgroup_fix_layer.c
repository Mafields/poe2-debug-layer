/* VK_LAYER_POE2_subgroup_fix: removes the black streaks around stealthed characters in
 * Path of Exile 2's Vulkan renderer on Intel Arc.
 *
 * Some particle compute shaders do "if (32 > SubgroupSize) wait for the whole workgroup".
 * The driver reports 32 but may run them 16 wide, so the wait is skipped although it is needed.
 * This layer asks for the smallest subgroup size for those shaders. The shader then sees the
 * real size and waits. Shader code is not changed.
 * Env: POE2SUB_LOG=<file>  append what was found and changed
 *      POE2SUB_DRYRUN=1    find and log only, change nothing (control run) */
#define _GNU_SOURCE
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EXPORT __attribute__((visibility("default")))

typedef struct Inst { void *key; VkInstance h; PFN_vkGetInstanceProcAddr gipa; PFN_vkDestroyInstance destroy; struct Inst *next; } Inst;
typedef struct Dev { void *key; PFN_vkGetDeviceProcAddr gdpa; PFN_vkDestroyDevice destroy; PFN_vkCreateShaderModule csm;
    PFN_vkDestroyShaderModule dsm; PFN_vkCreateComputePipelines ccp; uint32_t min, rep; struct Dev *next; } Dev;
typedef struct Mod { VkDevice d; VkShaderModule m; uint32_t size; struct Mod *next; } Mod;   /* only modules with the pattern */
static Inst *insts; static Dev *devs; static Mod *mods[1024];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned n_pipe, n_match, n_fixed;
#define KEY(h) (*(void **)(h))
#define SLOT(m) (((uint64_t)(m) * 0x9E3779B97F4A7C15ull) >> 54)

__attribute__((format(printf, 1, 2))) static void logline(const char *fmt, ...) {
    const char *p = getenv("POE2SUB_LOG"); if (!p) return;
    FILE *f = fopen(p, "a"); if (!f) return;
    char b[512]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof b, fmt, v); va_end(v); fprintf(f, "%s\n", b); fclose(f);
}
static Inst *find_inst(void *h) { pthread_mutex_lock(&mu); Inst *i = insts; while (i && i->key != KEY(h)) i = i->next; pthread_mutex_unlock(&mu); return i; }
static Dev *find_dev(void *h) { pthread_mutex_lock(&mu); Dev *d = devs; while (d && d->key != KEY(h)) d = d->next; pthread_mutex_unlock(&mu); return d; }

/* The N in "N > SubgroupSize" for a compute shader that also has a workgroup barrier, else 0.
 * SPIR-V 1.6 and later is skipped: there the shader always sees the real size. */
static uint32_t pattern(const uint32_t *c, size_t bytes) {
    size_t n = bytes / 4; uint32_t var = 0, load[32], nl = 0, id[32], ni = 0, size = 0; int comp = 0, barrier = 0;
    if (!c || n < 5 || c[0] != 0x07230203 || c[1] >= 0x00010600) return 0;
    for (size_t i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff;
        if (!w || i + w > n) return 0;
        if (op == 15 && w > 1) comp |= c[i+1] == 5;
        if (op == 54 && (!comp || !var)) return 0;                                                 /* functions start */
        if (op == 71 && w == 4 && c[i+2] == 11 && c[i+3] == 36) var = c[i+1];                       /* BuiltIn SubgroupSize */
        if (op == 61 && w >= 4 && var && c[i+3] == var && nl < 32) load[nl++] = c[i+2];
        if (op == 224) barrier = 1;
        if (op == 172 && w == 5 && ni < 32) for (uint32_t k = 0; k < nl; k++) if (c[i+4] == load[k]) { id[ni++] = c[i+3]; break; }
        i += w;
    }
    if (!barrier || !ni) return 0;
    for (size_t i = 5; i < n && (c[i] & 0xffff) != 54; i += c[i] >> 16)
        if (c[i] == (4u << 16 | 43)) for (uint32_t k = 0; k < ni; k++) if (c[i+2] == id[k] && c[i+3] > size) size = c[i+3];
    return size;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *m) {
    Dev *dev = find_dev(d); VkResult r = dev->csm(d, ci, a, m); uint32_t s = r || !dev->min ? 0 : pattern(ci->pCode, ci->codeSize); Mod *x;
    if (s && (x = malloc(sizeof *x))) { *x = (Mod){d, *m, s, NULL}; pthread_mutex_lock(&mu); x->next = mods[SLOT(*m)]; mods[SLOT(*m)] = x; pthread_mutex_unlock(&mu); }
    return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyShaderModule(VkDevice d, VkShaderModule m, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&mu);
    for (Mod **p = &mods[SLOT(m)]; *p; p = &(*p)->next) if ((*p)->m == m && (*p)->d == d) { Mod *x = *p; *p = x->next; free(x); break; }
    pthread_mutex_unlock(&mu); find_dev(d)->dsm(d, m, a);
}
static uint32_t stage_pattern(VkDevice d, const VkPipelineShaderStageCreateInfo *s) {
    uint32_t n = 0;
    if (s->module) { pthread_mutex_lock(&mu); for (Mod *x = mods[SLOT(s->module)]; x; x = x->next) if (x->m == s->module && x->d == d) n = x->size; pthread_mutex_unlock(&mu); return n; }
    for (const VkBaseInStructure *b = s->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) return pattern(((const VkShaderModuleCreateInfo *)b)->pCode, ((const VkShaderModuleCreateInfo *)b)->codeSize);
    return 0;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice d, VkPipelineCache pc, uint32_t n, const VkComputePipelineCreateInfo *ci, const VkAllocationCallbacks *a, VkPipeline *out) {
    Dev *dev = find_dev(d); __atomic_fetch_add(&n_pipe, n, __ATOMIC_RELAXED); if (!dev->min || !n) return dev->ccp(d, pc, n, ci, a, out);
    VkComputePipelineCreateInfo *x = malloc(n * sizeof *x); VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *rs = malloc(n * sizeof *rs);
    if (!x || !rs) { free(x); free(rs); return dev->ccp(d, pc, n, ci, a, out); }
    for (uint32_t i = 0; i < n; i++) {
        x[i] = ci[i]; uint32_t s = stage_pattern(d, &ci[i].stage); if (!s) continue;
        int own = (ci[i].stage.flags & (VK_PIPELINE_SHADER_STAGE_CREATE_ALLOW_VARYING_SUBGROUP_SIZE_BIT | VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT)) != 0;
        for (const VkBaseInStructure *b = ci[i].stage.pNext; b; b = b->pNext) own |= b->sType == VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO;
        /* Wrong only if the reported size skips the wait while a smaller real size needs it, and the game did not ask for a mode itself. */
        int fix = !own && dev->min < s && s <= dev->rep && !getenv("POE2SUB_DRYRUN");
        __atomic_fetch_add(&n_match, 1, __ATOMIC_RELAXED); __atomic_fetch_add(&n_fixed, fix, __ATOMIC_RELAXED);
        logline("pipeline: waits if %u > size, game stage flags 0x%x, own size control %d, %s", s, ci[i].stage.flags, own, fix ? "changed" : "left alone");
        if (!fix) continue;
        rs[i] = (VkPipelineShaderStageRequiredSubgroupSizeCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .pNext = (void *)(uintptr_t)ci[i].stage.pNext, .requiredSubgroupSize = dev->min};
        x[i].stage.pNext = &rs[i];
    }
    VkResult r = dev->ccp(d, pc, n, x, a, out); free(x); free(rs); return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    VkLayerInstanceCreateInfo *l = (void *)ci->pNext;
    while (l && !(l->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && l->function == VK_LAYER_LINK_INFO)) l = (void *)l->pNext;
    if (!l) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = l->u.pLayerInfo->pfnNextGetInstanceProcAddr; l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    VkResult r = ((PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"))(ci, a, out); if (r) return r;
    Inst *i = calloc(1, sizeof *i); if (!i) return VK_ERROR_OUT_OF_HOST_MEMORY;
    i->key = KEY(*out); i->h = *out; i->gipa = gipa; i->destroy = (void *)gipa(*out, "vkDestroyInstance");
    pthread_mutex_lock(&mu); i->next = insts; insts = i; pthread_mutex_unlock(&mu); return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance h, const VkAllocationCallbacks *a) {
    if (!h) return;
    Inst *i = find_inst(h);
    pthread_mutex_lock(&mu); for (Inst **p = &insts; *p; p = &(*p)->next) if (*p == i) { *p = i->next; break; } pthread_mutex_unlock(&mu);
    i->destroy(h, a); free(i);
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    VkLayerDeviceCreateInfo *l = (void *)ci->pNext;
    while (l && !(l->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && l->function == VK_LAYER_LINK_INFO)) l = (void *)l->pNext;
    if (!l) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = l->u.pLayerInfo->pfnNextGetInstanceProcAddr; PFN_vkGetDeviceProcAddr gdpa = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    VkInstance in = find_inst(pd)->h; uint32_t min = 0, rep = 0;
    PFN_vkGetPhysicalDeviceProperties2 gp = (void *)gipa(in, "vkGetPhysicalDeviceProperties2"); PFN_vkGetPhysicalDeviceFeatures2 gf = (void *)gipa(in, "vkGetPhysicalDeviceFeatures2");
    PFN_vkGetPhysicalDeviceProperties g1 = (void *)gipa(in, "vkGetPhysicalDeviceProperties"); VkPhysicalDeviceProperties p1 = {0}; if (g1) g1(pd, &p1);
    if (gp && gf && p1.apiVersion >= VK_API_VERSION_1_3) {
        VkPhysicalDeviceSubgroupSizeControlProperties sc = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES};
        VkPhysicalDeviceSubgroupProperties sg = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &sc}; VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sg}; gp(pd, &p2);
        VkPhysicalDeviceSubgroupSizeControlFeatures f = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES}; VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f}; gf(pd, &f2);
        if (f.subgroupSizeControl && sc.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT && sc.minSubgroupSize < sg.subgroupSize) { min = sc.minSubgroupSize; rep = sg.subgroupSize; }
    }
    /* Turn on subgroupSizeControl. A struct owned by the caller is put back afterwards. */
    VkPhysicalDeviceSubgroupSizeControlFeatures add = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES, .pNext = (void *)(uintptr_t)ci->pNext, .subgroupSizeControl = 1};
    VkDeviceCreateInfo x = *ci; VkBool32 *on = NULL, old = 0;
    if (min) {
        for (VkBaseOutStructure *b = (void *)(uintptr_t)ci->pNext; b; b = b->pNext) {
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) on = &((VkPhysicalDeviceVulkan13Features *)b)->subgroupSizeControl;
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES) on = &((VkPhysicalDeviceSubgroupSizeControlFeatures *)b)->subgroupSizeControl;
        }
        if (on) { old = *on; *on = 1; } else x.pNext = &add;
    }
    VkResult r = ((PFN_vkCreateDevice)gipa(in, "vkCreateDevice"))(pd, &x, a, out);
    if (on) *on = old;
    if (r) return r;
    Dev *d = calloc(1, sizeof *d); if (!d) return VK_ERROR_OUT_OF_HOST_MEMORY;
    d->key = KEY(*out); d->gdpa = gdpa; d->destroy = (void *)gdpa(*out, "vkDestroyDevice"); d->csm = (void *)gdpa(*out, "vkCreateShaderModule");
    d->dsm = (void *)gdpa(*out, "vkDestroyShaderModule"); d->ccp = (void *)gdpa(*out, "vkCreateComputePipelines"); d->min = min; d->rep = rep;
    pthread_mutex_lock(&mu); d->next = devs; devs = d; pthread_mutex_unlock(&mu); logline("device %s: reported subgroup size %u, smallest %u%s", p1.deviceName, rep, min, min ? "" : " (nothing to fix)"); return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks *a) {
    if (!h) return;
    Dev *d = find_dev(h); logline("device destroyed: %u compute pipelines, %u with the pattern, %u changed", n_pipe, n_match, n_fixed);
    pthread_mutex_lock(&mu); for (Dev **p = &devs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; } pthread_mutex_unlock(&mu);
    d->destroy(h, a); free(d);
}

static PFN_vkVoidFunction dev_hook(const char *n) {
#define H(f) if (!strcmp(n, "vk" #f)) return (PFN_vkVoidFunction)f;
    H(DestroyDevice) H(CreateShaderModule) H(DestroyShaderModule) H(CreateComputePipelines) return NULL;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2sub_GetDeviceProcAddr(VkDevice d, const char *n) {
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2sub_GetDeviceProcAddr;
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    Dev *dev = find_dev(d);
    return dev->gdpa(d, n);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2sub_GetInstanceProcAddr(VkInstance i, const char *n) {
    if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)poe2sub_GetInstanceProcAddr;
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2sub_GetDeviceProcAddr;
    H(CreateInstance) H(DestroyInstance) H(CreateDevice)
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    return i ? find_inst(i)->gipa(i, n) : NULL;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2; v->pfnGetInstanceProcAddr = poe2sub_GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = poe2sub_GetDeviceProcAddr; v->pfnGetPhysicalDeviceProcAddr = NULL; return VK_SUCCESS;
}
