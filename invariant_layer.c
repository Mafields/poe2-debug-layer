/* VK_LAYER_POE2_invariant_position: diagnostic layer.
 * Adds the SPIR-V `Invariant` decoration to every BuiltIn Position output of
 * pre-rasterization shaders. Nothing else is changed.
 * Env: POE2INV_LOG=<file>  append counters/log lines
 *      POE2INV_DRYRUN=1    count but pass original code through (control run) */
#define _GNU_SOURCE
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EXPORT __attribute__((visibility("default")))
#define NAME "VK_LAYER_POE2_invariant_position"

typedef struct Inst { void *key; VkInstance h; PFN_vkGetInstanceProcAddr gipa; PFN_vkDestroyInstance destroy; struct Inst *next; } Inst;
typedef struct Dev { void *key; PFN_vkGetDeviceProcAddr gdpa; PFN_vkDestroyDevice destroy; PFN_vkCreateShaderModule csm;
    PFN_vkCreateGraphicsPipelines cgp; PFN_vkCreateShadersEXT cse; struct Dev *next; } Dev;
static Inst *insts; static Dev *devs;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned n_seen, n_patched, n_already, n_inline;
#define KEY(h) (*(void **)(h))

static void logline(const char *what) {
    const char *p = getenv("POE2INV_LOG"); if (!p) return;
    FILE *f = fopen(p, "a"); if (!f) return;
    fprintf(f, "%s: shaders=%u patched=%u already=%u inline=%u dryrun=%d\n", what, n_seen, n_patched, n_already, n_inline, getenv("POE2INV_DRYRUN") != NULL);
    fclose(f);
}
static Inst *find_inst(void *h) { pthread_mutex_lock(&mu); Inst *i = insts; while (i && i->key != KEY(h)) i = i->next; pthread_mutex_unlock(&mu); return i; }
static Dev *find_dev(void *h) { pthread_mutex_lock(&mu); Dev *d = devs; while (d && d->key != KEY(h)) d = d->next; pthread_mutex_unlock(&mu); return d; }

/* Returns malloc'd patched code (size in *out) or NULL when no change is needed. */
static uint32_t *patch(const uint32_t *c, size_t bytes, size_t *out) {
    size_t n = bytes / 4, i, extra = 0, already = 0; int prerast = 0;
    if (!c || n < 5 || c[0] != 0x07230203) return NULL;
    for (i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff;
        if (!w || i + w > n) return NULL;
        if (op == 54) break;                                    /* OpFunction: annotations are over */
        if (op == 15 && w > 1 && (c[i+1] <= 3 || c[i+1] == 5365)) prerast = 1; /* vert/tesc/tese/geom/meshEXT */
        if (op == 71 && w == 4 && c[i+2] == 11 && c[i+3] == 0) extra += 3;
        if (op == 72 && w == 5 && c[i+3] == 11 && c[i+4] == 0) extra += 4;
        if ((op == 71 && w == 3 && c[i+2] == 18) || (op == 72 && w == 4 && c[i+3] == 18)) already++;
        i += w;
    }
    int hit = prerast && extra && !already;
    pthread_mutex_lock(&mu); n_seen++; n_patched += hit; n_already += already != 0; unsigned s = n_seen; pthread_mutex_unlock(&mu);
    if (s == 1 || s % 250 == 0) logline("progress");
    if (!hit || getenv("POE2INV_DRYRUN")) return NULL;
    uint32_t *o = malloc((n + extra) * 4); if (!o) return NULL;
    memcpy(o, c, 20); size_t j = 5; int body = 0;
    for (i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff;
        if (op == 54) body = 1;
        if (body) { memcpy(o + j, c + i, (n - i) * 4); j += n - i; break; }
        memcpy(o + j, c + i, w * 4); j += w;
        if (op == 71 && w == 4 && c[i+2] == 11 && c[i+3] == 0) { o[j++] = 3u << 16 | 71; o[j++] = c[i+1]; o[j++] = 18; }
        if (op == 72 && w == 5 && c[i+3] == 11 && c[i+4] == 0) { o[j++] = 4u << 16 | 72; o[j++] = c[i+1]; o[j++] = c[i+2]; o[j++] = 18; }
        i += w;
    }
    *out = j * 4; return o;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *m) {
    size_t sz; uint32_t *code = patch(ci->pCode, ci->codeSize, &sz); VkShaderModuleCreateInfo x = *ci;
    if (code) { x.pCode = code; x.codeSize = sz; }
    VkResult r = find_dev(d)->csm(d, &x, a, m); free(code); return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d, VkPipelineCache pc, uint32_t n, const VkGraphicsPipelineCreateInfo *ci, const VkAllocationCallbacks *a, VkPipeline *out) {
    Dev *dev = find_dev(d); uint32_t total = 0, k = 0;
    for (uint32_t i = 0; i < n; i++) if (ci[i].pStages) total += ci[i].stageCount;
    VkGraphicsPipelineCreateInfo *nci = malloc(sizeof *nci * (n ? n : 1));
    VkPipelineShaderStageCreateInfo *st = malloc(sizeof *st * (total + 1));
    VkShaderModuleCreateInfo *mi = malloc(sizeof *mi * (total + 1));
    uint32_t **codes = calloc(total + 1, sizeof *codes);
    if (!nci || !st || !mi || !codes) { free(nci); free(st); free(mi); free(codes); return dev->cgp(d, pc, n, ci, a, out); }
    for (uint32_t i = 0; i < n; i++) {
        nci[i] = ci[i]; if (!ci[i].pStages || !ci[i].stageCount) continue;
        nci[i].pStages = &st[k];
        for (uint32_t s = 0; s < ci[i].stageCount; s++, k++) {
            st[k] = ci[i].pStages[s]; if (st[k].module) continue;
            for (const VkBaseInStructure *b = st[k].pNext; b; b = b->pNext) {
                if (b->sType != VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) continue;
                const VkShaderModuleCreateInfo *orig = (const void *)b; size_t sz;
                __atomic_fetch_add(&n_inline, 1, __ATOMIC_RELAXED);
                if ((codes[k] = patch(orig->pCode, orig->codeSize, &sz))) {
                    /* Placed first in the chain: Mesa uses the first match. */
                    mi[k] = *orig; mi[k].pCode = codes[k]; mi[k].codeSize = sz;
                    mi[k].pNext = (const void *)orig == st[k].pNext ? orig->pNext : st[k].pNext;
                    st[k].pNext = &mi[k];
                }
                break;
            }
        }
    }
    VkResult r = dev->cgp(d, pc, n, nci, a, out);
    for (uint32_t i = 0; i < total; i++) free(codes[i]);
    free(codes); free(mi); free(st); free(nci); return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateShadersEXT(VkDevice d, uint32_t n, const VkShaderCreateInfoEXT *ci, const VkAllocationCallbacks *a, VkShaderEXT *out) {
    Dev *dev = find_dev(d); VkShaderCreateInfoEXT *x = malloc(sizeof *x * (n + 1)); uint32_t **codes = calloc(n + 1, sizeof *codes);
    if (!x || !codes) { free(x); free(codes); return dev->cse(d, n, ci, a, out); }
    for (uint32_t i = 0; i < n; i++) { size_t sz; x[i] = ci[i];
        if (ci[i].codeType == VK_SHADER_CODE_TYPE_SPIRV_EXT && (codes[i] = patch(ci[i].pCode, ci[i].codeSize, &sz))) { x[i].pCode = codes[i]; x[i].codeSize = sz; } }
    VkResult r = dev->cse(d, n, x, a, out);
    for (uint32_t i = 0; i < n; i++) free(codes[i]);
    free(codes); free(x); return r;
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
    VkResult r = ((PFN_vkCreateDevice)gipa(find_inst(pd)->h, "vkCreateDevice"))(pd, ci, a, out); if (r) return r;
    Dev *d = calloc(1, sizeof *d); if (!d) return VK_ERROR_OUT_OF_HOST_MEMORY;
    d->key = KEY(*out); d->gdpa = gdpa; d->destroy = (void *)gdpa(*out, "vkDestroyDevice"); d->csm = (void *)gdpa(*out, "vkCreateShaderModule");
    d->cgp = (void *)gdpa(*out, "vkCreateGraphicsPipelines"); d->cse = (void *)gdpa(*out, "vkCreateShadersEXT");
    pthread_mutex_lock(&mu); d->next = devs; devs = d; pthread_mutex_unlock(&mu); logline("device created"); return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks *a) {
    if (!h) return;
    Dev *d = find_dev(h); logline("device destroyed");
    pthread_mutex_lock(&mu); for (Dev **p = &devs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; } pthread_mutex_unlock(&mu);
    d->destroy(h, a); free(d);
}

static PFN_vkVoidFunction dev_hook(const char *n) {
#define H(f) if (!strcmp(n, "vk" #f)) return (PFN_vkVoidFunction)f;
    H(DestroyDevice) H(CreateShaderModule) H(CreateGraphicsPipelines) return NULL;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2inv_GetDeviceProcAddr(VkDevice d, const char *n) {
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2inv_GetDeviceProcAddr;
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    Dev *dev = find_dev(d);
    if (!strcmp(n, "vkCreateShadersEXT") && dev->cse) return (PFN_vkVoidFunction)CreateShadersEXT;
    return dev->gdpa(d, n);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2inv_GetInstanceProcAddr(VkInstance i, const char *n) {
    if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)poe2inv_GetInstanceProcAddr;
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2inv_GetDeviceProcAddr;
    H(CreateInstance) H(DestroyInstance) H(CreateDevice)
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    return i ? find_inst(i)->gipa(i, n) : NULL;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2; v->pfnGetInstanceProcAddr = poe2inv_GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = poe2inv_GetDeviceProcAddr; v->pfnGetPhysicalDeviceProcAddr = NULL; return VK_SUCCESS;
}
