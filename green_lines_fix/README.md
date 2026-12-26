# Green lines fix (Path of Exile 2, Vulkan)

Thin yellow-green lines flash across the screen for a few frames while a poison character runs through an area with corpses. Seen on an Intel Arc B580, Linux, Mesa 26.2.5, with **both** the Vulkan and the DirectX 12 renderer (DX12 through vkd3d-proton).

![Top: Vulkan. Bottom: DirectX 12](images/green_lines.jpg)

This folder has a small Vulkan layer that works around it in the Vulkan renderer, and notes on the cause.

**Status:** the shader change was tested in game with a debugging tool: lines, gone, lines again when switched off. This layer makes the same change by itself. It passes its offline tests, and in a first short run in game (26 Dec 2026, Vulkan, together with the other two fixes) its log showed the shader was changed and no green lines were seen. It has not had a long test yet.

**Use at your own risk.** The layer loads into the game's process. It is not approved by Grinding Gear Games, and nobody can promise how it is treated under their terms. It changes one shader in memory. It does not change game files or read game state.

## Cause
It looks like a bug in the game, not in the driver.

1. A poison spread effect draws ribbons of 8 linked particles. One compute shader moves them.
2. That shader has an input named `dynamic_poisonSpreadSourcePosition`, the place the poison spreads from. It does the equivalent of:

       if (distance(emitter, poisonSpreadSourcePosition) > 200)  start at the source
       else                                                      start at the emitter

3. When the lines appear, the source is empty: x and y are 0.
4. Nearly every emitter is more than 200 units from there, so the particles start at the world origin and fly across the whole map. The ones that cross the screen are the green lines.

### Evidence
Same bridge and game session, Vulkan, switched live:

| Shader | Lines |
|---|---|
| Normal | Yes |
| Source with x and y within 1 unit of zero ignored | Gone |
| Normal again | Yes |

- Recorded particles: the youngest were at x = 0, y = 0, z about -52. They then moved in straight lines at roughly 30,000 to 75,000 units per second.
- In one recording, 75,547 of 75,671 visible segments over 150 units shared the same emitter settings, so this looks like a single effect.
- Hiding only segments over 400 units also removed the lines, apart from one uncertain flash.
- DirectX 12, no layers loaded: same lines on the same bridge.

This is not the cause of the [black Shroud streaks](https://github.com/Mafields/poe2-debug-layer/tree/black-streaks-fix/black_streaks_fix). Forcing waits, barriers and a smaller subgroup size did not remove the green lines.

Shader hashes (FNV-1a 64 of the SPIR-V): compute `8f23101067bddb59`; the ribbons are drawn by vertex shaders `94d4799d5c5571b6` and `fbd7ba7e11dcd0d4`.

### Not known
- Why the source is empty. A guess: the effect restarts when corpses that died to poison come back into range, and the source is not set again.
- Which skill, item or passive the effect belongs to.
- Whether it happens on Windows or on other graphics cards.
- Whether the green sheets seen in the map Sulphuric Caverns are the same thing.

## What the layer does
It looks for a compute shader with an input whose name contains `poisonSpreadSourcePosition`, and the distance checks that use it. It adds one condition: the source must not have both x and y within 1 unit of zero. Otherwise the particles start at the emitter. Real sources work as before.

If the input is there but the checks look different, for example after a game update, the shader is left alone. Of 14,329 captured shaders, exactly one is changed.

It only works with the Vulkan renderer.

## Build
Needs gcc and the Vulkan headers (Fedora: `vulkan-headers`). In this folder:

    gcc -O2 -Wall -std=gnu11 -fPIC -shared -fvisibility=hidden poison_source_fix_layer.c -o libVkLayer_poe2_poison_source_fix.so

## Install
Copy `libVkLayer_poe2_poison_source_fix.so` and `VkLayer_poe2_poison_source_fix.json` together into:

- Flatpak Steam: `~/.var/app/com.valvesoftware.Steam/.local/share/vulkan/explicit_layer.d/`
- Native Steam (not tested): `~/.local/share/vulkan/explicit_layer.d/`

## Steam launch options
Fix on:

    VK_INSTANCE_LAYERS=VK_LAYER_POE2_poison_source_fix %command%

Together with the [striped patches fix](../README.md) and the [black streaks fix](https://github.com/Mafields/poe2-debug-layer/tree/black-streaks-fix/black_streaks_fix), if those are installed:

    VK_INSTANCE_LAYERS=VK_LAYER_POE2_invariant_position:VK_LAYER_POE2_subgroup_fix:VK_LAYER_POE2_poison_source_fix %command%

Control run (layer loaded, nothing changed, so the lines should return):

    POE2POISON_DRYRUN=1 VK_INSTANCE_LAYERS=VK_LAYER_POE2_poison_source_fix %command%

Optional: `POE2POISON_LOG=/path/to/file.log` shows whether the shader was found and changed.

## Test and remove
`test/run_tests.sh` checks the layer without the game, using a small shader written for the test. No game shaders are included. To remove the layer, clear the launch options and delete the two files.
