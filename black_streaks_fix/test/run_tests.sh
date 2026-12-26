#!/bin/sh
# Offline checks on every GPU. Needs gcc, Vulkan headers and loader, and spirv-as (or set SPIRV_AS).
set -e
cd "$(dirname "$0")/.."; T=$(mktemp -d); AS=${SPIRV_AS:-spirv-as}
gcc -O2 -Wall -Wextra -std=gnu11 $EXTRA_CFLAGS -fPIC -shared -fvisibility=hidden subgroup_fix_layer.c -o libVkLayer_poe2_subgroup_fix.so
gcc -O1 -Wall -std=gnu11 $EXTRA_CFLAGS test/size_test.c -o "$T/size" ${VULKAN_LIB:--lvulkan}
for s in plain pattern; do $AS --target-env vulkan1.1 test/$s.comp.spvasm -o "$T/$s.spv"; done
L="env VK_LAYER_PATH=$PWD VK_INSTANCE_LAYERS=VK_LAYER_POE2_subgroup_fix POE2SUB_LOG=$T/log"
for g in 0 1 2 3; do
  echo "no layer      $("$T/size" "$T/pattern.spv" $g)"; echo "layer         $($L "$T/size" "$T/pattern.spv" $g)"
  echo "dry run       $($L POE2SUB_DRYRUN=1 "$T/size" "$T/pattern.spv" $g)"; echo "other shader  $($L "$T/size" "$T/plain.spv" $g)"
  echo "game asks full $($L "$T/size" "$T/pattern.spv" $g 2)"
done
echo "Intel Arc: expect 32, 16, 32, 32, 32. GPUs with nothing to fix: no change."; cat "$T/log"
