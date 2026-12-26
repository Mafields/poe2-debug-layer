/* VK_LAYER_POE2_trail_probe: diagnostic layer, changes nothing by default.
 * Env: POE2PROBE_DUMP=<dir>      save trail and compute shader modules
 *      POE2PROBE_HIDE=<list>     collapse geometry of these vertex shader groups:
 *                                trails, particles, pgroup (particles moving mesh pieces),
 *                                cpufx, skinned (comma separated)
 *      POE2PROBE_LOG=<file>      append counters
 *      POE2PROBE_CTL=<file>      live mode: draws whose vertex or fragment shader hash, or
 *                                group, is listed in this file are skipped. Re-read while
 *                                running, no restart needed. "<file>.drawn" lists what was
 *                                drawn in the last second: vs fs group drawn skipped.
 *                                Other words in the file: alt1..alt4 use the replacement vertex
 *                                shader <hash>.<n>.spv; barrier adds a full barrier before each
 *                                render pass and after each dispatch; snap<x> saves the trace
 *                                buffer (filled by alt4) to "<file>.<x>.trace"
 *                                simd16 / simd32: compute shaders listed in <altdir>/simd.list run
 *                                with that subgroup size. Compute shaders appear in ".drawn" too.
 *      POE2PROBE_ALT=<dir>       where the replacement shaders are; needs POE2PROBE_CTL */
#define _GNU_SOURCE
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <ctype.h>
#define EXPORT __attribute__((visibility("default")))
#define NAME "VK_LAYER_POE2_trail_probe"

typedef struct Inst { void *key; VkInstance h; PFN_vkGetInstanceProcAddr gipa; PFN_vkDestroyInstance destroy; struct Inst *next; } Inst;
typedef struct Dev { void *key; PFN_vkGetDeviceProcAddr gdpa; PFN_vkDestroyDevice destroy; PFN_vkCreateShaderModule csm;
    PFN_vkCreateGraphicsPipelines cgp; PFN_vkCreateShadersEXT cse; PFN_vkCreateComputePipelines ccp;
    PFN_vkCmdBindPipeline bind; PFN_vkCmdDraw draw; PFN_vkCmdDrawIndexed drawi; PFN_vkCmdDrawIndirect drawind; PFN_vkCmdDrawIndexedIndirect drawiind;
    PFN_vkCmdDrawIndirectCount drawindc; PFN_vkCmdDrawIndexedIndirectCount drawiindc;
    PFN_vkCmdPipelineBarrier pbar; PFN_vkCmdDispatch disp; PFN_vkCmdDispatchIndirect dispi; PFN_vkCmdBeginRendering brend; PFN_vkCmdBeginRenderPass brp; PFN_vkCmdBeginRenderPass2 brp2;
    PFN_vkQueueSubmit submit; PFN_vkQueueSubmit2 submit2; PFN_vkQueuePresentKHR present; struct Dev *next; } Dev;
static Inst *insts; static Dev *devs;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned n_alt, n_altfail; static uint32_t *ring;
static unsigned n_seen, n_patched, n_already, n_inline;
#define KEY(h) (*(void **)(h))

static void logline(const char *what) {
    const char *p = getenv("POE2PROBE_LOG"); if (!p) return;
    FILE *f = fopen(p, "a"); if (!f) return;
    fprintf(f, "%s: shaders=%u hidden=%u trail_any=%u inline=%u alt=%u altfail=%u trace=%d hide=%s\n", what, n_seen, n_patched, n_already, n_inline, n_alt, n_altfail, ring != NULL, getenv("POE2PROBE_HIDE") ? getenv("POE2PROBE_HIDE") : "-");
    fclose(f);
}
static Inst *find_inst(void *h) { pthread_mutex_lock(&mu); Inst *i = insts; while (i && i->key != KEY(h)) i = i->next; pthread_mutex_unlock(&mu); return i; }
static Dev *find_dev(void *h) { pthread_mutex_lock(&mu); Dev *d = devs; while (d && d->key != KEY(h)) d = d->next; pthread_mutex_unlock(&mu); return d; }

static uint64_t fnv(const void *p, size_t bytes) {
    uint64_t h = 14695981039346656037ull; const unsigned char *b = p;
    for (size_t i = 0; i < bytes; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

/* Save modules that mention "trail", plus every compute module, as <fnv64>.spv. */
static void dump(const uint32_t *c, size_t bytes, int keep) {
    const char *dir = getenv("POE2PROBE_DUMP"); if (!dir || !keep) return;
    uint64_t h = fnv(c, bytes); char p[4096], t[4200]; mkdir(dir, 0755);
    snprintf(p, sizeof p, "%s/%016llx.spv", dir, (unsigned long long)h); if (!access(p, F_OK)) return;
    snprintf(t, sizeof t, "%s.%lx.tmp", p, (unsigned long)pthread_self());
    FILE *f = fopen(t, "wb"); if (!f) return;
    size_t w = fwrite(c, 1, bytes, f); if (fclose(f) || w != bytes) unlink(t); else rename(t, p);
}

/* Vertex shader group from its reflection names, or NULL. */
static const char *group(const uint32_t *c, size_t b) {
#define HAS(x) memmem(c, b, x, sizeof(x) - 1)
    if (HAS("trails_vertex_buffer_read")) return "trails";
    if (HAS("particles_data_read")) return HAS("vertex_group_buffer") ? "pgroup" : "particles";
    if (HAS("animation_matrices")) return "skinned";
    if (HAS("in.var.TEXCOORD2")) return "cpufx";       /* points supplied by the CPU */
    return NULL;
}
static int hidden(const char *g) {
    const char *l = getenv("POE2PROBE_HIDE"); size_t n = g ? strlen(g) : 0;
    for (; g && l && *l; l += strcspn(l, ","), l += *l == ',')
        if (strcspn(l, ",") == n && !strncmp(l, g, n)) return 1;
    return 0;
}

/* Vertex shaders in a hidden group get a zero Position, so their triangles have no area. Returns malloc'd code or NULL. */
static uint32_t *patch(const uint32_t *c, size_t bytes, size_t *out) {
    size_t n = bytes / 4, i, fn = 0; int vert = 0, comp = 0; uint32_t pos = 0, ptr = 0, vec = 0;
    if (!c || n < 5 || c[0] != 0x07230203) return NULL;
    int trail = memmem(c, bytes, "trail", 5) != NULL;
    for (i = 5; i < n;) {
        uint32_t w = c[i] >> 16, op = c[i] & 0xffff;
        if (!w || i + w > n) return NULL;
        if (op == 54) { fn = i; break; }
        if (op == 15 && w > 1) { vert |= c[i+1] == 0; comp |= c[i+1] == 5; }
        if (op == 71 && w == 4 && c[i+2] == 11 && c[i+3] == 0) pos = c[i+1];
        if (op == 59 && w >= 4 && pos && c[i+2] == pos) ptr = c[i+1];
        i += w;
    }
    if (ptr) for (i = 5; i < fn; i += c[i] >> 16) if ((c[i] & 0xffff) == 32 && c[i] >> 16 == 4 && c[i+1] == ptr) vec = c[i+3];
    int hit = vert && vec && fn && hidden(group(c, bytes));
    pthread_mutex_lock(&mu); n_seen++; n_patched += hit; n_already += trail; unsigned s = n_seen; pthread_mutex_unlock(&mu);
    if (s == 1 || s % 250 == 0) logline("progress");
    dump(c, bytes, trail || comp || (vert && !memmem(c, bytes, "animation_matrices", 18) && group(c, bytes)));
    if (!hit) return NULL;
    uint32_t *o = malloc((n + 3) * 4); if (!o) return NULL;
    uint32_t id = c[3];
    memcpy(o, c, fn * 4); o[3] = id + 1;
    o[fn] = 3u << 16 | 46; o[fn+1] = vec; o[fn+2] = id;         /* OpConstantNull vec4 */
    memcpy(o + fn + 3, c + fn, (n - fn) * 4);
    for (i = fn + 3; i < n + 3;) {
        uint32_t w = o[i] >> 16; if (!w || i + w > n + 3) { free(o); return NULL; }
        if ((o[i] & 0xffff) == 62 && w >= 3 && o[i+1] == pos) o[i+2] = id;
        i += w;
    }
    *out = (n + 3) * 4; return o;
}

/* ---- live mode ---- */
typedef struct Pipe { uint64_t vs, fs; const char *grp; int hide; unsigned drawn, skipped; VkPipeline alt[4]; } Pipe;
static int alt_on, barrier_on, simd_on, simd_ok; static uint64_t ring_addr; static VkDevice ring_dev; static VkBuffer ring_buf; static VkDeviceMemory ring_mem;
#define RING (64 + 262144u * 128)
typedef struct Mod { uint64_t hash; const char *grp; } Mod;
typedef struct Map { uint64_t mask, used; uint64_t *k; void **v; } Map;   /* never shrinks; reads take no lock */
static Map mods = {.mask = (1u << 18) - 1}, pipes = {.mask = (1u << 20) - 1}, cmds = {.mask = (1u << 16) - 1};
static pthread_mutex_t lmu = PTHREAD_MUTEX_INITIALIZER;
static Pipe **plist; static size_t np, capp;
static char ctl[65536]; static uint64_t last_ms, last_out;
static const char *ctlpath(void) { static const char *p; static int init; if (!init) { p = getenv("POE2PROBE_CTL"); init = 1; } return p; }
static uint64_t slot(Map *m, uint64_t k) {
    uint64_t i = (k * 0x9E3779B97F4A7C15ull >> 20) & m->mask, c;
    while ((c = __atomic_load_n(&m->k[i], __ATOMIC_ACQUIRE)) && c != k) i = (i + 1) & m->mask;
    return i;
}
static void *mget(Map *m, uint64_t k) { if (!k || !__atomic_load_n(&m->v, __ATOMIC_ACQUIRE)) return NULL; uint64_t i = slot(m, k); return m->k[i] ? __atomic_load_n(&m->v[i], __ATOMIC_ACQUIRE) : NULL; }
static void mput(Map *m, uint64_t k, void *v) {                          /* lmu held */
    if (!m->v) { m->k = calloc(m->mask + 1, 8); void **t = calloc(m->mask + 1, 8); if (!m->k || !t) return; __atomic_store_n(&m->v, t, __ATOMIC_RELEASE); }
    uint64_t i = slot(m, k); if (!m->k[i] && m->used > m->mask / 4 * 3) return;
    __atomic_store_n(&m->v[i], v, __ATOMIC_RELEASE);
    if (!m->k[i]) { m->used++; __atomic_store_n(&m->k[i], k, __ATOMIC_RELEASE); }
}
static int listed(const Pipe *p) {                                       /* lmu held */
    char h[2][20]; snprintf(h[0], 20, "%016llx", (unsigned long long)p->vs); snprintf(h[1], 20, "%016llx", (unsigned long long)p->fs);
    for (const char *t = ctl; *t;) {
        while (*t && isspace((unsigned char)*t)) t++;
        size_t n = strcspn(t, " \t\r\n"); if (!n) break;
        if ((n == 16 && (!strncmp(t, h[0], 16) || !strncmp(t, h[1], 16))) || (p->grp && strlen(p->grp) == n && !strncmp(t, p->grp, n))) return 1;
        t += n;
    }
    return 0;
}
static void poll_ctl(void) {
    const char *p = ctlpath(); if (!p) return;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); uint64_t now = ts.tv_sec * 1000ull + ts.tv_nsec / 1000000, l = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
    if (now - l < 100 || !__atomic_compare_exchange_n(&last_ms, &l, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    if (pthread_mutex_trylock(&lmu)) return;
    static char buf[sizeof ctl]; size_t n = 0; FILE *f = fopen(p, "r"); if (f) { n = fread(buf, 1, sizeof buf - 1, f); fclose(f); } buf[n] = 0;
    if (strcmp(buf, ctl)) { strcpy(ctl, buf);
        char *q = strstr(ctl, "alt"); int al = q && q[3] >= '1' && q[3] <= '4' ? q[3] - '0' : 0;
        __atomic_store_n(&alt_on, al, __ATOMIC_RELAXED); __atomic_store_n(&simd_on, strstr(ctl, "simd16") ? 1 : strstr(ctl, "simd32") ? 2 : 0, __ATOMIC_RELAXED); __atomic_store_n(&barrier_on, strstr(ctl, "barrier") != NULL, __ATOMIC_RELAXED);
        if ((q = strstr(ctl, "snap")) && ring) { char o[4200], nm[32] = ""; sscanf(q + 4, "%31[A-Za-z0-9_]", nm); snprintf(o, sizeof o, "%s.%s.trace", p, nm); FILE *g = fopen(o, "wb"); if (g) { fwrite(ring, 1, RING, g); fclose(g); } }
        logline("control file changed"); for (size_t i = 0; i < np; i++) __atomic_store_n(&plist[i]->hide, listed(plist[i]), __ATOMIC_RELAXED); }
    if (now - last_out >= 1000) {
        char o[4096], t[4200]; last_out = now; snprintf(o, sizeof o, "%s.drawn", p); snprintf(t, sizeof t, "%s.tmp", o);
        if ((f = fopen(t, "w"))) {
            for (size_t i = 0; i < np; i++) {
                unsigned d = __atomic_exchange_n(&plist[i]->drawn, 0, __ATOMIC_RELAXED), k = __atomic_exchange_n(&plist[i]->skipped, 0, __ATOMIC_RELAXED);
                if (d | k) fprintf(f, "%016llx %016llx %s %u %u\n", (unsigned long long)plist[i]->vs, (unsigned long long)plist[i]->fs, plist[i]->grp ? plist[i]->grp : "-", d, k);
            }
            fclose(f); rename(t, o);
        }
    }
    pthread_mutex_unlock(&lmu);
}
static Mod describe(const uint32_t *c, size_t b) { return (Mod){fnv(c, b), group(c, b)}; }
static void note_module(VkShaderModule m, const uint32_t *c, size_t b) {
    if (!ctlpath()) return;
    Mod *x = malloc(sizeof *x); if (!x) return;
    *x = describe(c, b); pthread_mutex_lock(&lmu); mput(&mods, (uint64_t)m, x); pthread_mutex_unlock(&lmu);
}
/* Replacement module n (1..4) for a vertex shader hash, or null. The trace buffer address is filled in here. */
static VkShaderModule alt_module(VkDevice d, uint64_t hash, int n) {
    const char *dir = getenv("POE2PROBE_ALT"); if (!dir || !hash) return VK_NULL_HANDLE;
    static struct { uint64_t h; int n; VkDevice d; uint64_t a; VkShaderModule m; } c[64]; static int nc; static pthread_mutex_t am = PTHREAD_MUTEX_INITIALIZER;
    char p[4096]; VkShaderModule m = VK_NULL_HANDLE; snprintf(p, sizeof p, "%s/%016llx.%d.spv", dir, (unsigned long long)hash, n);
    if (access(p, R_OK)) return m;
    pthread_mutex_lock(&am);
    for (int i = 0; i < nc; i++) if (c[i].h == hash && c[i].n == n && c[i].d == d && c[i].a == ring_addr) { m = c[i].m; pthread_mutex_unlock(&am); return m; }
    FILE *f = fopen(p, "rb"); static uint32_t b[65536]; size_t z = f ? fread(b, 1, sizeof b, f) : 0; if (f) fclose(f);
    int trace = 0;
    for (size_t i = 5; i < z / 4 && b[i] >> 16; i += b[i] >> 16) if (b[i] == (4u << 16 | 43)) {
        if (b[i+3] == 2702107905u) { b[i+3] = (uint32_t)ring_addr; trace = 1; } else if (b[i+3] == 2702107906u) b[i+3] = ring_addr >> 32;
    }
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = z, .pCode = b};
    if (z && z < sizeof b && !(trace && (!ring_addr || ring_dev != d)) && find_dev(d)->csm(d, &mi, NULL, &m)) m = VK_NULL_HANDLE;
    if (nc < 64) { c[nc].h = hash; c[nc].n = n; c[nc].d = d; c[nc].a = ring_addr; c[nc++].m = m; }
    pthread_mutex_unlock(&am); return m;
}
/* Second copies of a pipeline using the replacement vertex shaders. */
static void make_alts(VkDevice d, const VkGraphicsPipelineCreateInfo *ci, Pipe *p) {
    const VkPipelineLibraryCreateInfoKHR *l = NULL;
    for (const VkBaseInStructure *b = ci->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) l = (const void *)b;
    for (int n = 1; n <= 4; n++) {
        VkShaderModule m = alt_module(d, p->vs, n); if (!m) continue;
        VkGraphicsPipelineCreateInfo x = *ci; VkPipelineShaderStageCreateInfo st[8]; VkPipeline libs[8]; int ok = 0;
        x.flags &= ~(VkPipelineCreateFlags)(VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT | VK_PIPELINE_CREATE_EARLY_RETURN_ON_FAILURE_BIT);
        if (ci->pStages && ci->stageCount <= 8) for (uint32_t i = 0; i < ci->stageCount; i++) { st[i] = ci->pStages[i]; if (st[i].stage == VK_SHADER_STAGE_VERTEX_BIT && st[i].module) { st[i].module = m; ok = 1; } }
        x.pStages = ok ? st : ci->pStages;
        VkPipelineLibraryCreateInfoKHR *w = (void *)(uintptr_t)l; const VkPipeline *keep = l ? l->pLibraries : NULL;
        if (l && l->libraryCount && l->libraryCount <= 8) {
            for (uint32_t i = 0; i < l->libraryCount; i++) { Pipe *q = mget(&pipes, (uint64_t)keep[i]); libs[i] = keep[i]; if (q && q->alt[n-1]) { libs[i] = q->alt[n-1]; ok = 1; } }
            w->pLibraries = libs;
        }
        VkPipeline h = VK_NULL_HANDLE; VkResult r = ok ? find_dev(d)->cgp(d, VK_NULL_HANDLE, 1, &x, NULL, &h) : VK_INCOMPLETE;
        if (w) w->pLibraries = keep;
        if (r == VK_SUCCESS) { p->alt[n-1] = h; __atomic_fetch_add(&n_alt, 1, __ATOMIC_RELAXED); } else __atomic_fetch_add(&n_altfail, 1, __ATOMIC_RELAXED);
    }
}
static void note_pipeline(VkDevice dv, VkPipeline h, const VkGraphicsPipelineCreateInfo *ci) {
    if (!ctlpath() || !h) return;
    Pipe *p = calloc(1, sizeof *p); if (!p) return;
    for (const VkBaseInStructure *b = ci->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
        const VkPipelineLibraryCreateInfoKHR *l = (const void *)b;
        for (uint32_t i = 0; i < l->libraryCount; i++) { Pipe *q = mget(&pipes, (uint64_t)l->pLibraries[i]); if (!q) continue; if (q->vs) { p->vs = q->vs; p->grp = q->grp; } if (q->fs) p->fs = q->fs; }
    }
    for (uint32_t i = 0; ci->pStages && i < ci->stageCount; i++) {
        const VkPipelineShaderStageCreateInfo *s = &ci->pStages[i]; Mod m = {0}, *q = mget(&mods, (uint64_t)s->module);
        if (q) m = *q;
        else if (!s->module) for (const VkBaseInStructure *b = s->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) { const VkShaderModuleCreateInfo *x = (const void *)b; m = describe(x->pCode, x->codeSize); break; }
        if (s->stage == VK_SHADER_STAGE_VERTEX_BIT) { p->vs = m.hash; p->grp = m.grp; } else if (s->stage == VK_SHADER_STAGE_FRAGMENT_BIT) p->fs = m.hash;
    }
    make_alts(dv, ci, p);
    pthread_mutex_lock(&lmu);
    if (np == capp) { size_t c = capp ? capp * 2 : 4096; Pipe **t = realloc(plist, c * sizeof *t); if (!t) { pthread_mutex_unlock(&lmu); free(p); return; } plist = t; capp = c; }
    p->hide = listed(p); plist[np++] = p; mput(&pipes, (uint64_t)h, p); pthread_mutex_unlock(&lmu);
}
static Dev *dev_fast(void *h) { Dev *d = __atomic_load_n(&devs, __ATOMIC_ACQUIRE); while (d && d->key != KEY(h)) d = d->next; return d; }
static int skip_at(VkCommandBuffer c, int comp) {
    Pipe *p = mget(&cmds, (uint64_t)(uintptr_t)c | comp); if (!p) return 0;
    int h = __atomic_load_n(&p->hide, __ATOMIC_RELAXED); __atomic_fetch_add(h ? &p->skipped : &p->drawn, 1, __ATOMIC_RELAXED); return h;
}
static int skip(VkCommandBuffer c) { return skip_at(c, 0); }
static void full_barrier(VkCommandBuffer c) {
    VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    if (__atomic_load_n(&barrier_on, __ATOMIC_RELAXED)) dev_fast(c)->pbar(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}
static VKAPI_ATTR void VKAPI_CALL CmdDispatch(VkCommandBuffer c, uint32_t x, uint32_t y, uint32_t z) { if (skip_at(c, 1)) return; dev_fast(c)->disp(c, x, y, z); full_barrier(c); }
static VKAPI_ATTR void VKAPI_CALL CmdDispatchIndirect(VkCommandBuffer c, VkBuffer b, VkDeviceSize o) { if (skip_at(c, 1)) return; dev_fast(c)->dispi(c, b, o); full_barrier(c); }
static VKAPI_ATTR void VKAPI_CALL CmdBeginRendering(VkCommandBuffer c, const VkRenderingInfo *i) { if (!(i->flags & VK_RENDERING_RESUMING_BIT)) full_barrier(c); dev_fast(c)->brend(c, i); }
static VKAPI_ATTR void VKAPI_CALL CmdBeginRenderPass(VkCommandBuffer c, const VkRenderPassBeginInfo *i, VkSubpassContents s) { full_barrier(c); dev_fast(c)->brp(c, i, s); }
static VKAPI_ATTR void VKAPI_CALL CmdBeginRenderPass2(VkCommandBuffer c, const VkRenderPassBeginInfo *i, const VkSubpassBeginInfo *s) { full_barrier(c); dev_fast(c)->brp2(c, i, s); }
static VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer c, VkPipelineBindPoint bp, VkPipeline p) {
    if (bp == VK_PIPELINE_BIND_POINT_GRAPHICS || bp == VK_PIPELINE_BIND_POINT_COMPUTE) {
        Pipe *x = mget(&pipes, (uint64_t)p); uint64_t k = (uint64_t)(uintptr_t)c | (bp == VK_PIPELINE_BIND_POINT_COMPUTE), i;
        if (cmds.v && cmds.k[i = slot(&cmds, k)] == k) __atomic_store_n(&cmds.v[i], x, __ATOMIC_RELEASE);
        else { pthread_mutex_lock(&lmu); mput(&cmds, k, x); pthread_mutex_unlock(&lmu); }
    }
    int al = __atomic_load_n(&alt_on, __ATOMIC_RELAXED);
    if (al && bp == VK_PIPELINE_BIND_POINT_GRAPHICS) { Pipe *x = mget(&pipes, (uint64_t)p); if (x && x->alt[al-1]) p = x->alt[al-1]; }
    int sd = __atomic_load_n(&simd_on, __ATOMIC_RELAXED);
    if (sd && bp == VK_PIPELINE_BIND_POINT_COMPUTE) { Pipe *x = mget(&pipes, (uint64_t)p); if (x && x->alt[sd-1]) p = x->alt[sd-1]; }
    dev_fast(c)->bind(c, bp, p);
}
static VKAPI_ATTR void VKAPI_CALL CmdDraw(VkCommandBuffer c, uint32_t a, uint32_t b, uint32_t d, uint32_t e) { if (!skip(c)) dev_fast(c)->draw(c, a, b, d, e); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer c, uint32_t a, uint32_t b, uint32_t d, int32_t e, uint32_t f) { if (!skip(c)) dev_fast(c)->drawi(c, a, b, d, e, f); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndirect(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t s) { if (!skip(c)) dev_fast(c)->drawind(c, b, o, n, s); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndexedIndirect(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t s) { if (!skip(c)) dev_fast(c)->drawiind(c, b, o, n, s); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndirectCount(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, VkBuffer cb, VkDeviceSize co, uint32_t n, uint32_t s) { if (!skip(c)) dev_fast(c)->drawindc(c, b, o, cb, co, n, s); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndexedIndirectCount(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, VkBuffer cb, VkDeviceSize co, uint32_t n, uint32_t s) { if (!skip(c)) dev_fast(c)->drawiindc(c, b, o, cb, co, n, s); }
static VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { poll_ctl(); return dev_fast(q)->submit(q, n, s, f); }
static VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) { poll_ctl(); return dev_fast(q)->submit2(q, n, s, f); }
static VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue q, const VkPresentInfoKHR *i) { poll_ctl(); return dev_fast(q)->present(q, i); }
static VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *);
/* Hooks for live mode, or NULL. */
static PFN_vkVoidFunction live_hook(const char *n) {
    if (!ctlpath()) return NULL;
#define L(s, f) if (!strcmp(n, "vk" s)) return (PFN_vkVoidFunction)f;
    L("CmdBindPipeline", CmdBindPipeline) L("CmdDraw", CmdDraw) L("CmdDrawIndexed", CmdDrawIndexed) L("CmdDrawIndirect", CmdDrawIndirect)
    L("CmdDrawIndexedIndirect", CmdDrawIndexedIndirect) L("CmdDrawIndirectCount", CmdDrawIndirectCount) L("CmdDrawIndirectCountKHR", CmdDrawIndirectCount)
    L("CmdDrawIndexedIndirectCount", CmdDrawIndexedIndirectCount) L("CmdDrawIndexedIndirectCountKHR", CmdDrawIndexedIndirectCount)
    L("CreateComputePipelines", CreateComputePipelines) L("CmdDispatch", CmdDispatch) L("CmdDispatchIndirect", CmdDispatchIndirect) L("CmdBeginRendering", CmdBeginRendering) L("CmdBeginRenderingKHR", CmdBeginRendering)
    L("CmdBeginRenderPass", CmdBeginRenderPass) L("CmdBeginRenderPass2", CmdBeginRenderPass2) L("CmdBeginRenderPass2KHR", CmdBeginRenderPass2)
    L("QueueSubmit", QueueSubmit) L("QueueSubmit2", QueueSubmit2) L("QueueSubmit2KHR", QueueSubmit2) L("QueuePresentKHR", QueuePresentKHR)
    return NULL;
}

static int in_simd_list(uint64_t h) {
    static char l[65536]; static int init; static pthread_mutex_t lm = PTHREAD_MUTEX_INITIALIZER; char p[4096], t[20];
    pthread_mutex_lock(&lm);
    if (!init) { init = 1; const char *d = getenv("POE2PROBE_ALT"); if (d) { snprintf(p, sizeof p, "%s/simd.list", d); FILE *f = fopen(p, "r"); if (f) { l[fread(l, 1, sizeof l - 1, f)] = 0; fclose(f); } } }
    pthread_mutex_unlock(&lm); snprintf(t, sizeof t, "%016llx", (unsigned long long)h); return strstr(l, t) != NULL;
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice d, VkPipelineCache pc, uint32_t n, const VkComputePipelineCreateInfo *ci, const VkAllocationCallbacks *a, VkPipeline *out) {
    Dev *dev = find_dev(d); VkResult r = dev->ccp(d, pc, n, ci, a, out);
    if (r >= 0 && ctlpath()) for (uint32_t i = 0; i < n; i++) {
        Mod *q = mget(&mods, (uint64_t)ci[i].stage.module); Pipe *p; if (!out[i] || !q || !(p = calloc(1, sizeof *p))) continue;
        p->vs = q->hash; p->grp = "compute";
        if (simd_ok && in_simd_list(q->hash)) for (int k = 0; k < 2; k++) {
            VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .pNext = (void *)(uintptr_t)ci[i].stage.pNext, .requiredSubgroupSize = 16u << k};
            VkComputePipelineCreateInfo x = ci[i]; x.stage.pNext = &rs; x.stage.flags &= ~(VkFlags)VK_PIPELINE_SHADER_STAGE_CREATE_ALLOW_VARYING_SUBGROUP_SIZE_BIT;
            x.flags &= ~(VkPipelineCreateFlags)(VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT | VK_PIPELINE_CREATE_EARLY_RETURN_ON_FAILURE_BIT);
            VkPipeline h = VK_NULL_HANDLE;
            if (dev->ccp(d, VK_NULL_HANDLE, 1, &x, NULL, &h) == VK_SUCCESS) { p->alt[k] = h; __atomic_fetch_add(&n_alt, 1, __ATOMIC_RELAXED); } else __atomic_fetch_add(&n_altfail, 1, __ATOMIC_RELAXED);
        }
        pthread_mutex_lock(&lmu);
        if (np == capp) { size_t c = capp ? capp * 2 : 4096; Pipe **t = realloc(plist, c * sizeof *t); if (!t) { pthread_mutex_unlock(&lmu); free(p); continue; } plist = t; capp = c; }
        p->hide = listed(p); plist[np++] = p; mput(&pipes, (uint64_t)out[i], p); pthread_mutex_unlock(&lmu);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *m) {
    size_t sz; uint32_t *code = patch(ci->pCode, ci->codeSize, &sz); VkShaderModuleCreateInfo x = *ci;
    if (code) { x.pCode = code; x.codeSize = sz; }
    VkResult r = find_dev(d)->csm(d, &x, a, m); if (!r) note_module(*m, ci->pCode, ci->codeSize); free(code); return r;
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
    if (r >= 0) for (uint32_t i = 0; i < n; i++) note_pipeline(d, out[i], &ci[i]);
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
/* Host-visible buffer that alt4 writes to through its device address. */
static void make_ring(VkPhysicalDevice pd, VkDevice d, PFN_vkGetDeviceProcAddr gdpa) {
#define P(f) PFN_##f f = (PFN_##f)gdpa(d, #f);
    P(vkCreateBuffer) P(vkGetBufferMemoryRequirements) P(vkAllocateMemory) P(vkBindBufferMemory) P(vkMapMemory) P(vkGetBufferDeviceAddress)
    PFN_vkGetPhysicalDeviceMemoryProperties gm = (void *)find_inst(pd)->gipa(find_inst(pd)->h, "vkGetPhysicalDeviceMemoryProperties");
    if (ring || !vkGetBufferDeviceAddress || !gm) return;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = RING, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT}; VkBuffer b;
    if (vkCreateBuffer(d, &bi, NULL, &b)) return;
    VkMemoryRequirements q; vkGetBufferMemoryRequirements(d, b, &q); VkPhysicalDeviceMemoryProperties mp; gm(pd, &mp);
    uint32_t t = ~0u, want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) if (q.memoryTypeBits >> i & 1 && (mp.memoryTypes[i].propertyFlags & want) == want && (t == ~0u || mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) t = i;
    VkMemoryAllocateFlagsInfo fi = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &fi, .allocationSize = q.size, .memoryTypeIndex = t}; VkDeviceMemory m; void *v;
    if (t == ~0u || vkAllocateMemory(d, &ai, NULL, &m) || vkBindBufferMemory(d, b, m, 0) || vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, &v)) return;
    memset(v, 0, RING); VkBufferDeviceAddressInfo di = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b}; ring_addr = vkGetBufferDeviceAddress(d, &di); ring_dev = d; ring_buf = b; ring_mem = m; ring = v;
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    VkLayerDeviceCreateInfo *l = (void *)ci->pNext;
    while (l && !(l->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && l->function == VK_LAYER_LINK_INFO)) l = (void *)l->pNext;
    if (!l) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = l->u.pLayerInfo->pfnNextGetInstanceProcAddr; PFN_vkGetDeviceProcAddr gdpa = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    /* alt4 needs buffer device address and vertex-stage writes. The caller's structs are restored below. */
    int want = ctlpath() && getenv("POE2PROBE_ALT"); VkBool32 *bda = NULL, *vsa = NULL, *ssc = NULL, o1 = 0, o2 = 0, o3 = 0; VkDeviceCreateInfo cx = *ci; VkPhysicalDeviceFeatures fe = {0};
    VkPhysicalDeviceBufferDeviceAddressFeatures bf = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, .bufferDeviceAddress = 1};
    VkPhysicalDeviceSubgroupSizeControlFeatures sf = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES, .subgroupSizeControl = 1};
    if (want) {
        for (VkBaseOutStructure *b = (void *)(uintptr_t)ci->pNext; b; b = b->pNext) {
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) bda = &((VkPhysicalDeviceVulkan12Features *)b)->bufferDeviceAddress;
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES) bda = &((VkPhysicalDeviceBufferDeviceAddressFeatures *)b)->bufferDeviceAddress;
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) ssc = &((VkPhysicalDeviceVulkan13Features *)b)->subgroupSizeControl;
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES) ssc = &((VkPhysicalDeviceSubgroupSizeControlFeatures *)b)->subgroupSizeControl;
            if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) vsa = &((VkPhysicalDeviceFeatures2 *)b)->features.vertexPipelineStoresAndAtomics;
        }
        if (ssc) { o3 = *ssc; *ssc = 1; } else { sf.pNext = (void *)(uintptr_t)cx.pNext; cx.pNext = &sf; }
        if (bda) { o1 = *bda; *bda = 1; } else { bf.pNext = (void *)(uintptr_t)cx.pNext; cx.pNext = &bf; }
        if (vsa) { o2 = *vsa; *vsa = 1; } else { if (ci->pEnabledFeatures) fe = *ci->pEnabledFeatures; fe.vertexPipelineStoresAndAtomics = 1; cx.pEnabledFeatures = &fe; }
    }
    VkResult r = ((PFN_vkCreateDevice)gipa(find_inst(pd)->h, "vkCreateDevice"))(pd, &cx, a, out);
    if (bda) *bda = o1;
    if (ssc) *ssc = o3;
    if (vsa) *vsa = o2;
    if (r) return r;
    Dev *d = calloc(1, sizeof *d); if (!d) return VK_ERROR_OUT_OF_HOST_MEMORY;
    d->key = KEY(*out); d->gdpa = gdpa; d->destroy = (void *)gdpa(*out, "vkDestroyDevice"); d->csm = (void *)gdpa(*out, "vkCreateShaderModule");
    d->cgp = (void *)gdpa(*out, "vkCreateGraphicsPipelines"); d->cse = (void *)gdpa(*out, "vkCreateShadersEXT");
#define G(f, n) d->f = (void *)gdpa(*out, "vk" n);
#define G2(f, n) G(f, n) if (!d->f) G(f, n "KHR")
    G(bind, "CmdBindPipeline") G(draw, "CmdDraw") G(drawi, "CmdDrawIndexed") G(drawind, "CmdDrawIndirect") G(drawiind, "CmdDrawIndexedIndirect")
    G2(drawindc, "CmdDrawIndirectCount") G2(drawiindc, "CmdDrawIndexedIndirectCount") G(pbar, "CmdPipelineBarrier") G(ccp, "CreateComputePipelines") G(disp, "CmdDispatch") G(dispi, "CmdDispatchIndirect")
    G2(brend, "CmdBeginRendering") G(brp, "CmdBeginRenderPass") G2(brp2, "CmdBeginRenderPass2") G(submit, "QueueSubmit") G2(submit2, "QueueSubmit2") G(present, "QueuePresentKHR")
    if (want) {                                      /* both 16 and 32 must be allowed for compute */
        VkPhysicalDeviceSubgroupSizeControlProperties sp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES}; VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sp};
        PFN_vkGetPhysicalDeviceProperties2 gp = (void *)find_inst(pd)->gipa(find_inst(pd)->h, "vkGetPhysicalDeviceProperties2"); if (gp) gp(pd, &p2);
        simd_ok = gp && sp.minSubgroupSize <= 16 && sp.maxSubgroupSize >= 32 && sp.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT;
    }
    if (want) make_ring(pd, *out, gdpa);
    pthread_mutex_lock(&mu); d->next = devs; __atomic_store_n(&devs, d, __ATOMIC_RELEASE); pthread_mutex_unlock(&mu); logline("device created"); return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks *a) {
    if (!h) return;
    Dev *d = find_dev(h); logline("device destroyed");
    pthread_mutex_lock(&lmu);                       /* the trace buffer dies with its device */
    if (ring && ring_dev == h) { ring = NULL; ring_addr = 0; ((PFN_vkDestroyBuffer)d->gdpa(h, "vkDestroyBuffer"))(h, ring_buf, NULL); ((PFN_vkFreeMemory)d->gdpa(h, "vkFreeMemory"))(h, ring_mem, NULL); }
    pthread_mutex_unlock(&lmu);
    pthread_mutex_lock(&mu); for (Dev **p = &devs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; } pthread_mutex_unlock(&mu);
    d->destroy(h, a); free(d);
}

static PFN_vkVoidFunction dev_hook(const char *n) {
#define H(f) if (!strcmp(n, "vk" #f)) return (PFN_vkVoidFunction)f;
    H(DestroyDevice) H(CreateShaderModule) H(CreateGraphicsPipelines) return NULL;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2probe_GetDeviceProcAddr(VkDevice d, const char *n) {
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2probe_GetDeviceProcAddr;
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    Dev *dev = find_dev(d);
    if (!strcmp(n, "vkCreateShadersEXT") && dev->cse) return (PFN_vkVoidFunction)CreateShadersEXT;
    PFN_vkVoidFunction next = dev->gdpa(d, n), l = next ? live_hook(n) : NULL;
    return l ? l : next;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL poe2probe_GetInstanceProcAddr(VkInstance i, const char *n) {
    if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)poe2probe_GetInstanceProcAddr;
    if (!strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)poe2probe_GetDeviceProcAddr;
    H(CreateInstance) H(DestroyInstance) H(CreateDevice)
    PFN_vkVoidFunction f = dev_hook(n); if (f) return f;
    PFN_vkVoidFunction next = i ? find_inst(i)->gipa(i, n) : NULL, l = next ? live_hook(n) : NULL;
    return l ? l : next;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2; v->pfnGetInstanceProcAddr = poe2probe_GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = poe2probe_GetDeviceProcAddr; v->pfnGetPhysicalDeviceProcAddr = NULL; return VK_SUCCESS;
}
