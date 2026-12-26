#!/bin/sh
# Offline checks on every GPU. Needs gcc, Vulkan headers and loader, and spirv-as (or set SPIRV_AS). Does not need the game.
set -e
cd "$(dirname "$0")/.."; T=$(mktemp -d); AS=${SPIRV_AS:-spirv-as}
gcc -O2 -Wall -Wextra -std=gnu11 $EXTRA_CFLAGS -fPIC -shared -fvisibility=hidden poison_source_fix_layer.c -o libVkLayer_poe2_poison_source_fix.so
gcc -O1 -Wall -std=gnu11 $EXTRA_CFLAGS test/source_test.c -o "$T/run" ${VULKAN_LIB:--lvulkan}
$AS --target-env vulkan1.1 test/source.comp.spvasm -o "$T/s.spv"
L="env VK_LAYER_PATH=$PWD VK_INSTANCE_LAYERS=VK_LAYER_POE2_poison_source_fix POE2POISON_LOG=$T/log"
for g in 0 1 2 3; do
  echo "no layer  $("$T/run" "$T/s.spv" $g)"; echo "layer     $($L "$T/run" "$T/s.spv" $g)"; echo "dry run   $($L POE2POISON_DRYRUN=1 "$T/run" "$T/s.spv" $g)"
done
echo "Expect no layer and dry run: 11 11 11 12 11. Layer: 12 12 11 12 11 (only empty sources change)."; cat "$T/log"
