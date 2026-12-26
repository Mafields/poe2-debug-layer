/* Offline: run the layer's patcher over IN (.spv files), writing changed modules to OUT. */
#include "../trail_probe.c"
#include <dirent.h>
int main(int c, char **v) { (void)c; DIR *d = opendir(v[1]); struct dirent *e; unsigned files = 0, wrote = 0;
  while ((e = readdir(d))) { if (!strstr(e->d_name, ".spv")) continue; char p[4096]; snprintf(p, sizeof p, "%s/%s", v[1], e->d_name);
    FILE *f = fopen(p, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); uint32_t *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) return 1; fclose(f);
    size_t sz; uint32_t *o = patch(b, n, &sz); files++;
    if (o) { snprintf(p, sizeof p, "%s/%s", v[2], e->d_name); f = fopen(p, "wb"); fwrite(o, 1, sz, f); fclose(f); free(o); wrote++; } free(b); }
  printf("files=%u patched=%u already=%u\n", files, wrote, n_already); return 0; }
