#!/bin/sh
# Offline checks on every GPU. Needs gcc, Vulkan headers and loader, spirv-as (or set SPIRV_AS), python3. Does not need the game.
set -e
cd "$(dirname "$0")/.."; AS=${SPIRV_AS:-spirv-as}; T=$(mktemp -d); CF="-O1 -Wall -std=gnu11 $EXTRA_CFLAGS"
gcc -O2 -Wall -Wextra -std=gnu11 $EXTRA_CFLAGS -fPIC -shared -fvisibility=hidden trail_probe.c -o libVkLayer_poe2_trail_probe.so
for t in live_draw live_comp; do gcc $CF test/$t.c -o "$T/$t" ${VULKAN_LIB:--lvulkan}; done
$AS --target-env vulkan1.3 test/draw.vert.spvasm -o "$T/v.spv"; $AS --target-env vulkan1.1 test/subgroup.comp.spvasm -o "$T/c.spv"
hash() { python3 -c "
import sys; h = 14695981039346656037
for b in open(sys.argv[1], 'rb').read(): h = ((h ^ b) * 1099511628211) % 2**64
print('%016x' % h)" "$1"; }
V=$(hash "$T/v.spv"); C=$(hash "$T/c.spv"); mkdir "$T/alt"; echo "$C" > "$T/alt/simd.list"
export VK_LAYER_PATH="$PWD" VK_INSTANCE_LAYERS=VK_LAYER_POE2_trail_probe POE2PROBE_ALT="$T/alt"
echo "Vertex counts: expect 3000, except 0 for the hash and for 'particles'"
POE2PROBE_CTL="$T/a" "$T/live_draw" "$T/v.spv" "$T/a" "$V"
echo "Subgroup sizes: the hash must give 0; simd16/simd32 change it only on GPUs that support both"
for g in 0 1 2 3; do POE2PROBE_CTL="$T/b$g" "$T/live_comp" "$T/c.spv" "$T/b$g" $g "$C" & done; wait
echo "Files are in $T"
