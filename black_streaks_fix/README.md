# Black streaks fix (Path of Exile 2, Vulkan, Intel Arc)

Flickering black streaks shoot out from the character while the **Shroud** skill (stealth) is active, mostly when standing still. Seen on an Intel Arc B580, Linux, Mesa 26.2.5, with the Vulkan renderer. Not seen in a short DX12 test.

![Four frames with streaks](images/black_streaks.png)

This folder has a small Vulkan layer that works around it, and notes on the cause.

**Status:** works in game on an Arc B580, together with the striped patches fix: no streaks and no visual problems noticed (one session, 26 Dec 2026). The layer's log showed 25 compute pipelines changed. The dry run has not been tried in game.

**Use at your own risk.** The layer loads into the game's process. It is not approved by Grinding Gear Games, and nobody can promise how it is treated under their terms. It does not change game files or shader code, or read game state.

## Cause
1. A Shroud ribbon is 32 particles, calculated by one compute shader. Particles read their neighbours' positions through shared memory, so they must wait for each other first.
2. The shader skips that wait when it thinks the whole ribbon runs as one group:

       if (32 > SubgroupSize)  wait for the whole workgroup
       else                    memory barrier only, no waiting

3. Mesa's Intel driver reports a subgroup size of 32, but builds this large shader **16 wide**.
4. So slots 0-15 and 16-31 run as separate groups, nobody waits, and the second half can read positions that are not ready.
5. Some new particles then get a position near the world origin for a couple of frames, and the ribbon is stretched towards it.

### Evidence
Same shader, scene and game session, switched live:

| Subgroup size | Streaks |
|---|---|
| Normal | Yes |
| Forced 16 (the shader sees 16 and waits) | Gone |
| Normal again | Yes |
| Forced 32 (the ribbon really is one group) | Gone |

What the driver builds for the real shader on the B580 (Mesa 26.2.7, from `test/comp_width.c`):

| Request | Size reported | Size built |
|---|---|---|
| Default | 32 | **16** |
| Required 16 | 16 | 16 |
| Required 32, or full subgroups | 32 | 32 (much more register spilling) |

Recorded particle data: the wrong segments started at slots 16-18, just after the split. Example: a neighbour at (5426.7, 6410.2, -133.2) and the bad particle at (44.6, 52.4, -1.1).

Shader hashes (FNV-1a 64 of the SPIR-V): compute `4fb8be04e27f10c0`; the ribbons are drawn by vertex shaders `86f48c21e6b9f05e` (black) and `db9d4ae1f7729dc1` (distortion).

### Whose bug?
Most likely the game's. By the Vulkan documentation, a shader that does not ask for varying or required sizes must see the device's reported size, so 32 is the expected answer. Subgroups are only promised to be full if the pipeline asks for it (`REQUIRE_FULL_SUBGROUPS`). In a real session, all 336 logged compute pipelines with this kind of check had stage flags 0 and no required size, so the game does not ask for it.

Possible fixes in the game: always wait, or request full subgroups or a required size for these shaders. The driver could also add a workaround for this game.

### Not known
- How the race leads to exactly those small position values.
- Whether other problems have the same cause, such as flickering green sheets in the map Sulphuric Caverns.
- 44 other compute shaders use the subgroup size in a different way. They are not changed by this layer.

## What the layer does
It looks for compute shaders with `N > SubgroupSize` and a workgroup barrier. If N is above the GPU's smallest size and not above the reported one, it asks the driver for the smallest size. The shader then sees the real size and waits. It leaves a pipeline alone if the game already controls the size. In the captured shaders 27 match, all with N = 32. GPUs without this mismatch are not affected.

## Build
Needs gcc and the Vulkan headers (Fedora: `vulkan-headers`). In this folder:

    gcc -O2 -Wall -std=gnu11 -fPIC -shared -fvisibility=hidden subgroup_fix_layer.c -o libVkLayer_poe2_subgroup_fix.so

## Install
Copy `libVkLayer_poe2_subgroup_fix.so` and `VkLayer_poe2_subgroup_fix.json` together into:

- Flatpak Steam: `~/.var/app/com.valvesoftware.Steam/.local/share/vulkan/explicit_layer.d/`
- Native Steam (not tested): `~/.local/share/vulkan/explicit_layer.d/`

## Steam launch options
Fix on:

    VK_INSTANCE_LAYERS=VK_LAYER_POE2_subgroup_fix %command%

Together with the [striped patches fix](../README.md):

    VK_INSTANCE_LAYERS=VK_LAYER_POE2_invariant_position:VK_LAYER_POE2_subgroup_fix %command%

Control run (layer loaded, nothing changed, so the streaks should return):

    POE2SUB_DRYRUN=1 VK_INSTANCE_LAYERS=VK_LAYER_POE2_subgroup_fix %command%

Optional: `POE2SUB_LOG=/path/to/file.log` lists each matching pipeline and whether it was changed.

## Test and remove
`test/run_tests.sh` checks the layer without the game. To remove it, clear the launch options and delete the two files.
