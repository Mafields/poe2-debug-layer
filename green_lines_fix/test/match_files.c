/* Run the layer's own check on every .spv file in a folder. With an output folder, changed shaders are saved there. argv: folder [out] */
#include "../poison_source_fix_layer.c"
#include <dirent.h>
int main(int c, char **v) { DIR *d = opendir(v[1]); struct dirent *e; unsigned files = 0, hits = 0, changed = 0; static uint32_t b[1 << 20]; if (!d) return 1;
  while ((e = readdir(d))) { if (!strstr(e->d_name, ".spv")) continue; char p[4096]; snprintf(p, sizeof p, "%s/%s", v[1], e->d_name); FILE *f = fopen(p, "rb"); if (!f) continue; size_t n = fread(b, 1, sizeof b, f), z; fclose(f);
    int found; unsigned cmp; uint32_t *o = patch(b, n, &z, &found, &cmp); files++; hits += found; changed += o != NULL; if (found) printf("%s: %u checks, %s\n", e->d_name, cmp, o ? "changed" : "left alone");
    if (o && c > 2) { snprintf(p, sizeof p, "%s/%s", v[2], e->d_name); if ((f = fopen(p, "wb"))) { fwrite(o, 1, z, f); fclose(f); } } free(o); }
  printf("files %u, with a poison source %u, changed %u\n", files, hits, changed); closedir(d); return 0; }
