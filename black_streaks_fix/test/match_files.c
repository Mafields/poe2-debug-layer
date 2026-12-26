/* Count .spv files in a folder with the pattern, using the layer's own check. argv: folder */
#include "../subgroup_fix_layer.c"
#include <dirent.h>
int main(int c, char **v) { (void)c; DIR *d = opendir(v[1]); struct dirent *e; unsigned files = 0, by[129] = {0}; static uint32_t b[1 << 20];
  while ((e = readdir(d))) { if (!strstr(e->d_name, ".spv")) continue; char p[4096]; snprintf(p, sizeof p, "%s/%s", v[1], e->d_name); FILE *f = fopen(p, "rb"); size_t z = fread(b, 1, sizeof b, f); fclose(f); uint32_t s = pattern(b, z); files++; by[s > 128 ? 128 : s]++; }
  printf("files %u\n", files); for (int i = 1; i < 129; i++) if (by[i]) printf("  waits if %d > size: %u\n", i, by[i]); return 0; }
