/* VK_LAYER_POE2_poison_source_fix: removes the green lines that flash across the screen in
 * Path of Exile 2 (Vulkan renderer).
 *
 * A particle compute shader does "if (distance(emitter, poisonSpreadSourcePosition) > 200) start at
 * the source". When the game leaves the source empty (0, 0), particles start at the world origin and
 * fly across the map. This layer makes the shader ignore a source whose x and y are both within
 * 1 unit of zero. Real sources work as before.
 * Env: POE2POISON_LOG=<file>  append what was found and changed
 *      POE2POISON_DRYRUN=1    find and log only, change nothing (control run) */
#define _GNU_SOURCE
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EXPORT __attribute__((visibility("default")))
#define MEMBER "poisonSpreadSourcePosition"

typedef struct Inst { void *key; VkInstance h; PFN_vkGetInstanceProcAddr gipa; PFN_vkDestroyInstance destroy; struct Inst *next; } Inst;
typedef struct Dev { void *key; PFN_vkGetDeviceProcAddr gdpa; PFN_vkDestroyDevice destroy; PFN_vkCreateShaderModule csm; struct Dev *next; } Dev;
static Inst *insts; static Dev *devs;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned n_seen, n_match, n_fixed;
#define KEY(h) (*(void **)(h))

__attribute__((format(printf, 1, 2))) static void logline(const char *fmt, ...) {
    const char *p = getenv("POE2POISON_LOG"); if (!p) return;
    FILE *f = fopen(p, "a"); if (!f) return;
    char b[512]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof b, fmt, v); va_end(v); fprintf(f, "%s\n", b); fclose(f);
}
static Inst *find_inst(void *h) { pthread_mutex_lock(&mu); Inst *i = insts; while (i && i->key != KEY(h)) i = i->next; pthread_mutex_unlock(&mu); return i; }
static Dev *find_dev(void *h) { pthread_mutex_lock(&mu); Dev *d = devs; while (d && d->key != KEY(h)) d = d->next; pthread_mutex_unlock(&mu); return d; }

/* SPIR-V opcodes used below */
enum { MemberName = 6, ExtInstImport = 11, ExtInst = 12, EntryPoint = 15, TypeFloat = 22, TypeVector = 23, TypeArray = 28, TypeRuntimeArray = 29,
       TypeStruct = 30, TypePointer = 32, Constant = 43, Function = 54, Variable = 59, Load = 61, AccessChain = 65, InBoundsAccessChain = 66,
       CompositeExtract = 81, FSub = 131, LogicalOr = 166, LogicalAnd = 167, FOrdGreaterThan = 186 };

/* Changed copy of the shader, or NULL. *found: the input exists. *cmp: how many distance checks were changed. */
static uint32_t *patch(const uint32_t *c, size_t bytes, size_t *out_bytes, int *found, unsigned *cmp) {
    size_t n = bytes / 4; *found = 0; *cmp = 0;
    if (!c || n < 5 || c[0] != 0x07230203 || !memmem(c, bytes, MEMBER, sizeof MEMBER - 1)) return NULL;
    uint32_t bound = c[3], ty = 0, mem = 0, glsl = 0, *def = NULL, *mark = NULL, *o = NULL; int comp = 0; size_t body = 0;
    if (bound < 1 || bound > 1u << 22 || !(def = calloc(bound, 4)) || !(mark = calloc(bound, 4))) goto fail;
    /* def[id] = where id is defined. Only opcodes with "type, result" or "result" first that are needed here. */
    for (size_t i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff; if (!w || i + w > n) goto fail;
        if (op == EntryPoint && w > 1) comp |= c[i+1] == 5;
        if (op == MemberName && w > 3 && memmem(&c[i+3], (w - 3) * 4, MEMBER, sizeof MEMBER - 1)) { ty = c[i+1]; mem = c[i+2]; *found = 1; }
        if (op == ExtInstImport && w > 2 && !strncmp((const char *)&c[i+2], "GLSL.std.450", (w - 2) * 4)) glsl = c[i+1];
        if (op == Function && !body) body = i;
        uint32_t id = (op >= TypeFloat - 3 && op <= TypePointer && w > 1) ? c[i+1] : ((op == Constant || op == Variable || op == Load || op == AccessChain ||
            op == InBoundsAccessChain || op == FSub || op == ExtInst || op == FOrdGreaterThan) && w > 2) ? c[i+2] : 0;
        if (id) { if (id >= bound) goto fail; def[id] = i; }
        i += w;
    }
    if (!comp || !*found || !glsl || !body) goto fail;
#define OP(id) ((id) < bound && def[id] ? c[def[id]] & 0xffff : 0)
#define LEN(id) (c[def[id]] >> 16)
    /* Room for: one constant, up to 7 instructions after each load, one more per check. */
    size_t cap = n + 4 + 64 * 40, k = 0; uint32_t next = bound, one = next++, flt = 0; unsigned loads = 0;
    if (!(o = malloc(cap * 4))) goto fail;
    for (size_t i = 0; i < 5; i++) o[k++] = c[i];
#define PUT(...) do { const uint32_t t_[] = {__VA_ARGS__}; memcpy(&o[k], t_, sizeof t_); k += sizeof t_ / 4; } while (0)
    size_t hole = 0;
    for (size_t i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff;
        if (i == body) { hole = k; k += 4; }                                                     /* filled in when the float type is known */
        if (op == FOrdGreaterThan && w == 5 && c[i+3] < bound && OP(c[i+3]) == ExtInst && mark[c[i+3]]) {
            uint32_t t = next++; PUT(5u << 16 | FOrdGreaterThan, c[i+1], t, c[i+3], c[i+4]);
            PUT(5u << 16 | LogicalAnd, c[i+1], c[i+2], t, mark[c[i+3]]); ++*cmp; i += w; if (*cmp >= 64) goto fail; continue;
        }
        memcpy(&o[k], &c[i], w * 4); k += w;
        if (op == FSub && w == 5) for (int s = 3; s < 5; s++) if (c[i+s] < bound && OP(c[i+s]) == Load && mark[c[i+s]]) mark[c[i+2]] = mark[c[i+s]];
        if (op == ExtInst && w == 6 && c[i+3] == glsl && c[i+4] == 66 && c[i+5] < bound && OP(c[i+5]) == FSub) mark[c[i+2]] = mark[c[i+5]];   /* Length */
        if (op == Load && w >= 4 && (OP(c[i+3]) == AccessChain || OP(c[i+3]) == InBoundsAccessChain)) {
            /* Walk the types to see whether this pointer is the member we want. */
            const uint32_t *a = &c[def[c[i+3]]]; uint32_t aw = a[0] >> 16, t = 0; int hit = 0;
            if (aw > 3 && OP(a[3]) == Variable && OP(c[def[a[3]] + 1]) == TypePointer) t = c[def[c[def[a[3]] + 1]] + 3];
            for (uint32_t x = 4; x < aw && t; x++) {
                hit = 0; uint32_t to = OP(t);
                if (to == TypeStruct) {
                    if (OP(a[x]) != Constant) { t = 0; break; }
                    uint32_t v = c[def[a[x]] + 3]; hit = t == ty && v == mem; t = v + 2 < LEN(t) ? c[def[t] + 2 + v] : 0;
                } else t = to == TypeArray || to == TypeRuntimeArray || to == TypeVector ? c[def[t] + 2] : 0;
            }
            if (hit && t && t == c[i+1] && OP(t) == TypeVector && c[def[t] + 3] == 3 && ++loads <= 32) {
                /* Bool type: taken from any float comparison in this shader. */
                uint32_t f = c[def[t] + 2], b = 0; if (OP(f) != TypeFloat || c[def[f] + 2] != 32) goto fail;
                for (size_t j = body; j < n && !b; j += c[j] >> 16) if ((c[j] & 0xffff) == FOrdGreaterThan && OP(c[j+1]) == 20) b = c[j+1];
                if (!b) goto fail;
                uint32_t x = next, y = next + 1, ax = next + 2, ay = next + 3, gx = next + 4, gy = next + 5, ok = next + 6, r = c[i+2]; next += 7; flt = f;
                PUT(5u << 16 | CompositeExtract, f, x, r, 0); PUT(5u << 16 | CompositeExtract, f, y, r, 1);
                PUT(6u << 16 | ExtInst, f, ax, glsl, 4, x); PUT(6u << 16 | ExtInst, f, ay, glsl, 4, y);   /* FAbs */
                PUT(5u << 16 | FOrdGreaterThan, b, gx, ax, one); PUT(5u << 16 | FOrdGreaterThan, b, gy, ay, one); PUT(5u << 16 | LogicalOr, b, ok, gx, gy);
                mark[r] = ok;
            }
        }
        i += w;
    }
    if (!*cmp) goto fail;
    { const uint32_t t[4] = {4u << 16 | Constant, flt, one, 0x3f800000}; memcpy(&o[hole], t, sizeof t); }
    o[3] = next; *out_bytes = k * 4; free(def); free(mark); return o;
fail: free(def); free(mark); free(o); *cmp = 0; return NULL;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *m) {
    Dev *dev = find_dev(d); size_t z = 0; int found; unsigned cmp; uint32_t *o = patch(ci->pCode, ci->codeSize, &z, &found, &cmp);
    __atomic_fetch_add(&n_seen, 1, __ATOMIC_RELAXED);
    if (found) {
        int dry = getenv("POE2POISON_DRYRUN") != NULL; __atomic_fetch_add(&n_match, 1, __ATOMIC_RELAXED);
        logline("shader with a poison source (%zu bytes): %u distance checks, %s", ci->codeSize, cmp, !o ? "not recognised, left alone" : dry ? "dry run, left alone" : "changed");
        if (o && !dry) {
            VkShaderModuleCreateInfo x = *ci; x.pCode = o; x.codeSize = z; VkResult r = dev->csm(d, &x, a, m); free(o);
            if (r == VK_SUCCESS) { __atomic_fetch_add(&n_fixed, 1, __ATOMIC_RELAXED); return r; }
            logline("driver refused the changed shader (%d), using the original", r); return dev->csm(d, ci, a, m);
        }
    }
    free(o); return dev->csm(d, ci, a, m);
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
    pthread_mutex_lock(&mu); d->next = devs; devs = d; pthread_mutex_unlock(&mu); logline("device created"); return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks *a) {
    if (!h) return;
    Dev *d = find_dev(h); logline("device destroyed: %u shaders, %u with a poison source, %u changed", n_seen, n_match, n_fixed);
    pthread_mutex_lock(&mu); for (Dev **p = &devs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; } pthread_mutex_unlock(&mu);
    d->destroy(h, a); free(d);
}

static PFN_vkVoidFunction dev_hook(const char *n) {
#define H(f) if (!strcmp(n, "vk" #f)) return (PFN_vkVoidFunction)f;
    H(DestroyDevice) H(CreateShaderModule) return NULL;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2poison_GetDeviceProcAddr(VkDevice d, const char *n) {
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2poison_GetDeviceProcAddr;
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    Dev *dev = find_dev(d);
    return dev->gdpa(d, n);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2poison_GetInstanceProcAddr(VkInstance i, const char *n) {
    if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)poe2poison_GetInstanceProcAddr;
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2poison_GetDeviceProcAddr;
    H(CreateInstance) H(DestroyInstance) H(CreateDevice)
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    return i ? find_inst(i)->gipa(i, n) : NULL;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2; v->pfnGetInstanceProcAddr = poe2poison_GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = poe2poison_GetDeviceProcAddr; v->pfnGetPhysicalDeviceProcAddr = NULL; return VK_SUCCESS;
}
