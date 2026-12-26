# PoE2 invariant position layer

A small diagnostic Vulkan layer. It adds the SPIR-V `Invariant` decoration to the `Position` output of pre-rasterization shaders as they are loaded. It changes nothing else, and does not modify game files or read game state.

On an Intel Arc B580 (Mesa 26.2.5, Linux) it removes the flat, striped patches seen on models in Path of Exile 2's Vulkan renderer.

![Before, fixed and control](images/comparison.png)

Left: before. Middle: `Invariant` added. Right: control, layer loaded but shaders unchanged. A full in-game screenshot of the bug without the layer is in [images/debug_screenshot.png](images/debug_screenshot.png).

The likely cause is a depth pass and a colour pass computing slightly different positions. That has not been confirmed with a frame capture.

**Use at your own risk.** The layer loads into the game's process. It is not approved by Grinding Gear Games, and nobody can promise how it is treated under their terms.

## Build
Needs gcc and the Vulkan headers (Fedora: `vulkan-headers`).

    gcc -O2 -Wall -std=gnu11 -fPIC -shared -fvisibility=hidden invariant_layer.c -o libVkLayer_poe2_invariant.so

## Install
Copy `libVkLayer_poe2_invariant.so` and `VkLayer_poe2_invariant.json` together into:

- Flatpak Steam (tested): `~/.var/app/com.valvesoftware.Steam/.local/share/vulkan/explicit_layer.d/`
- Native Steam (not tested): `~/.local/share/vulkan/explicit_layer.d/`

## Steam launch options
Fix on:

    VK_INSTANCE_LAYERS=VK_LAYER_POE2_invariant_position %command%

Control run (layer loaded, shaders unchanged, so the patches should return):

    POE2INV_DRYRUN=1 VK_INSTANCE_LAYERS=VK_LAYER_POE2_invariant_position %command%

Optional: `POE2INV_LOG=/path/to/file.log` logs how many shaders were patched.

## Remove
Clear the launch options and delete the two files.

## Black streaks fix
[black_streaks_fix](black_streaks_fix/README.md) is a separate layer for the flickering black streaks around the character during the Shroud skill, with notes on the cause.
