# Live shader probe

A diagnostic Vulkan layer that lists, skips, swaps and logs shaders **while the game is running**, so a broken effect can be traced to one shader without restarting for each guess. It was used to find the shaders behind the black streaks seen in Path of Exile 2 while the Shroud skill is active (Intel Arc B580, Mesa 26.2.5, Linux).

It is a debugging tool, not a fix. Hiding a shader removes a real effect.

**Use at your own risk.** The layer loads into the game's process, can hide things on screen, and is not approved by Grinding Gear Games. Nobody can promise how it is treated under their terms. Use it for bug hunting only, and remove it afterwards.

No game shaders are included here. Do not publish your shader dumps.

## Files
| File | What it does |
|---|---|
| `trail_probe.c`, `VkLayer_poe2_trail_probe.json` | The layer |
| `shaderctl.py` | Turns shaders off and on, and controls the other switches |
| `make_alts.py` | Builds test versions of the two Shroud ribbon shaders, including the logger, from your own dump |
| `read_trace.py`, `analyse.py`, `frames.py` | Read and summarise what the logger saved |
| `test/` | Offline checks |

## Build and install
Needs gcc and the Vulkan headers. Run in this folder:

    gcc -O2 -Wall -std=gnu11 -fPIC -shared -fvisibility=hidden trail_probe.c -o libVkLayer_poe2_trail_probe.so

Copy the `.so` and the `.json` together into `~/.var/app/com.valvesoftware.Steam/.local/share/vulkan/explicit_layer.d/` (Flatpak Steam, tested) or `~/.local/share/vulkan/explicit_layer.d/` (native Steam, not tested).

## Launch options
All on one line. Use full paths, in a place the game can write to; `DIR` below is `/home/YOU/.var/app/com.valvesoftware.Steam/.local/share`:

    POE2PROBE_CTL=DIR/poe2probe.ctl POE2PROBE_DUMP=DIR/poe2probe POE2PROBE_ALT=DIR/poe2probe_alt POE2PROBE_LOG=DIR/poe2probe.log VK_INSTANCE_LAYERS=VK_LAYER_POE2_trail_probe %command%

| Variable | Meaning |
|---|---|
| `POE2PROBE_CTL` | Control file. Turns on live mode |
| `POE2PROBE_DUMP` | Folder for shaders: effect vertex shaders and all compute shaders, named by hash. Can be thousands of files |
| `POE2PROBE_ALT` | Folder with replacement shaders and `simd.list`. Read when the game starts |
| `POE2PROBE_LOG` | Counters, for checking that the layer is active |
| `POE2PROBE_HIDE` | Older way: hide groups from the start of the run, without live mode |

With none of these set, the layer changes nothing.

## Finding a shader
Stand where the bug is visible, then:

    ./shaderctl.py list particles      # what is being drawn now
    ./shaderctl.py hide particles      # is the bug gone?
    ./shaderctl.py reset
    ./shaderctl.py hide HASH1 HASH2    # hide half of the list, look, repeat
    ./shaderctl.py reset

Changes take effect in about 0.1 s. If hiding one shader only changes the look, hide it together with the others: an effect can be drawn by several shaders. If the control file is not in the Flatpak folder, set `POE2PROBE_CTL` for the script too.

Groups are guessed from names inside the vertex shader: `trails`, `particles`, `pgroup` (particles that move pieces of a mesh), `cpufx` (points supplied by the CPU) and `skinned` (animated models). `compute` is all compute shaders; hiding that whole group will break rendering.

## Other switches
- `alt 1`..`alt 4`: use replacement vertex shaders `<hash>.<n>.spv` from `POE2PROBE_ALT`.
- `barrier on`: full GPU barriers before render passes and after dispatches. If a bug disappears, suspect missing synchronisation. If it stays, work on another queue is still not ruled out.
- `simd 16` / `simd 32`: compile the compute shaders listed in `simd.list` (one hash per line) at that subgroup size.

## The logger
`alt 4` swaps in shaders that also write what they read into a buffer. It is made for two exact shaders, vertex hashes `86f48c21e6b9f05e` and `db9d4ae1f7729dc1`; other shaders or a game update need new edits in `make_alts.py`.

    spirv-dis --no-color DUMP/86f48c21e6b9f05e.spv -o asm/86f48c21e6b9f05e.spvasm    # the same for db9d4ae1f7729dc1
    python3 make_alts.py spirv-as asm DIR/poe2probe_alt                              # then restart the game
    ./shaderctl.py alt 4               # start logging, wait a few seconds
    ./shaderctl.py snap test1          # save
    ./shaderctl.py alt off
    python3 analyse.py DIR/poe2probe.ctl.test1.trace
    python3 frames.py DIR/poe2probe.ctl.test1.trace

The buffer keeps the newest 262,144 records of 128 bytes. In the test that was under one second of play. One record is one ribbon segment: slot, positions of the four particles it uses, age (`phase`, negative is dead), emitter id and time, whether it was culled, and the resulting position. Field names are in `read_trace.py`.

## How it works
- **Identify:** each SPIR-V module gets an FNV-1a 64 hash when it is loaded, and each pipeline remembers its shaders' hashes.
- **Skip:** the layer sees which pipeline is bound. If it is listed, the draw or dispatch is not passed on to the driver. The game's shaders are unchanged.
- **Swap:** for each replacement file a second pipeline is built at load time, and the bind call picks one.
- **Log:** the layer makes a CPU-visible buffer and puts its GPU address into the `alt 4` shader, which adds records with an atomic counter. This turns on the `bufferDeviceAddress` and `vertexPipelineStoresAndAtomics` features. `POE2PROBE_ALT` also turns on `subgroupSizeControl`.
- **Control:** the control file is checked about ten times a second, when the game submits work.

Not covered: mesh shaders, shader objects and device-generated commands are not tracked in live mode.

## Shroud streaks: findings so far
- `86f48c21e6b9f05e` draws the black part and `db9d4ae1f7729dc1` the distortion. Both are ribbons through neighbouring particles.
- They draw what they read. For a couple of frames, some newly spawned particles have a position scaled to about 1% of the right one, which puts them near the world origin and stretches the ribbon.
- Clamping to the ribbon's own count (`alt 1`), skipping dead or foreign neighbours (`alt 3`) and `barrier` did not help. Skipping segments over 400 units (`alt 2`) removed the streaks.
- Cause: compute shader `4fb8be04e27f10c0` skips a wait when the reported subgroup size is 32, while the driver builds it 16 wide. `simd 16` and `simd 32` both removed the streaks. Notes and a fix layer are on the branch `black-streaks-fix`.

## Test and remove
`test/run_tests.sh` checks skipping and subgroup sizes without the game. `test/live_ribbon.c` checks the logger with a dumped ribbon shader.

To remove: clear the launch options and delete the two installed files.
