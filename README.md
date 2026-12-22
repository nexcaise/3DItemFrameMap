# 3DItemFrameMap 1.4.0

Ported to Minecraft 1.26.71.01 ARM64 (GNU build ID `fe42af0577971740c92ff18cd32978ef4287d824`). `evidence/`, `tools/make_signatures.py` and `tools/audit_elf.py` still describe the 1.26.66.1 analysis. This port has not been tested in game.

Native live-world voxel renderer for Minecraft Bedrock 1.26.71, Android ARM64-v8a, LeviLaunchroid. Unlike 1.1.0 this build actually installs the map foreground replacement renderer. Unlike 1.0.1, it never converts map RGB or brightness into elevation. It is not a claim of full Java renderer parity or device validation.

## Levi Mod Menu V2 — Start from Y

Open the Levi Mod Menu V2, select **3D Item Frame Map**, and adjust **Start from Y**. Integer range -64 to 256, default 60. Lower values expose more actual captured underground blocks; examples are 60 (surface relief), 0 (deep cross-section), and -64 (full Overworld depth). The upper limit is inferred from the reference slider positions; native world bounds also clamp the effective value for each dimension. The default is fixed Y=60. Turn on **Automatic depth (v1.2.0)** for the former adaptive surface cutoff; turn it off to use the slider. The module enable switch toggles the 3D replacement, leaving vanilla maps available. Changes are applied to existing cached snapshots, queued meshes are invalidated, and old meshes are replaced after the background worker builds a new revision. No world reload is required. Previously captured columns are reused. The setting is saved atomically in the mod's config directory (`terrain-depth.txt`). If the cut is above all captured terrain, vanilla fallback remains available instead of fabricating geometry. Unknown regions still use the original flat fallback. The slider uses the launcher-native API, not an independently drawn overlay.

Tap **Reset to Default (Y: 60)** to restore the slider and save the setting. Automatic depth and module visibility are unchanged. If automatic depth is enabled, turn it off to see the fixed Y=60 cut. The reset uses the native registered-config setter, with the exact preloader build ID and a 128-byte wildcard fingerprint. If the launcher caches controls, reopen the menu to refresh the displayed value. The renderer hook code and its Minecraft signatures were unchanged in that release. The menu ABI is guarded by the supplied preloader GNU build ID, with automatic-depth fallback if registration is unavailable. Runtime log: `Levi Mod Menu V2 registered: Start from Y [-64,256], value=60`; on adjustment, `Start from Y: 0 (automatic=0)`. Device validation of these new messages and live slider behavior is still required.

## Installation and logs

Close Minecraft, remove the earlier version of the mod, import the `.levipack`, and launch the exact target binary. Enter a world, view a filled item-frame map, and make sure the geographic area represented by the map is currently loaded. Holding the map in the client's hand is also a capture opportunity, without changing held-map rendering. Capture is progressive and limited to loaded, ready chunks and explored map cells. A map with no captured terrain still draws vanilla. Uncaptured parts retain their flat map surface. Look for these log messages:

* `33 native fingerprints validated; 5 live voxel rendering hooks installed`
* `Live map registered: ...`
* `Live terrain capture: ... columns=.../16384 ...`
* `Voxel CPU mesh: ... voxelFaces=...`
* `Native buffered voxel map submitted: ...` or `Native immediate voxel map submitted: ...`

If the map stays flat, the last of these messages reached is important; report the exact output, including any native region mismatch or chunk readiness message. The native code is not tested in a Minecraft process here. Back up important worlds and use a disposable test world first. Disable/restart Minecraft if it crashes or misrenders. Loader-side trampoline quiescence during hot disable is not device-tested; prefer a full restart.

## Active architecture

The verified item-frame call at RVA `0xa08dc70` enters the existing saved-map renderer. The borrowed `BlockSource` and saved-map pointers are used only inside this call. The adapter validates the concrete region type, world dimension, saved-map layout, and native height bounds. A native ready-chunk helper gives a strong shared chunk reference; actual block cells are read over the native vertical range. Homogeneous adjacent block states are run-length stored, including real air gaps. Block map color, material liquid flag, and sampled native sky/block brightness are captured as value data. No Minecraft pointer is used by the CPU worker.

The worker generates a full-cube surface using actual vertical intervals, subtracts neighboring occupied intervals, and emits top/bottom and exposed sides. Captured and unavailable areas are disjoint. The worker builds a bounded immutable mesh with per-face native-color modulation, directional shading and top AO. Geometry is in the existing native map coordinate system, so the game supplies the frame transform and material. A native immediate path uses tessellator batches; the buffered path builds native `mce::Mesh` objects through the verified 0x260-byte AAPCS64 return path and caches up to four mesh sets. Only the exact foreground callsite is substituted; frames, held maps, markers and other unrelated draws continue through native code. Failed native mesh validation preserves the vanilla surface. CPU snapshots are retained for unloaded chunks during the live world session, refreshed by periodic scanning, and erased on Level destruction. No terrain disk writes from the active world adapter; the menu writes settings only.

Budgets: at most four live maps, up to 8 MiB accounted column storage per map, 1.5 ms target capture slice (one native column operation can overrun), 16 ms minimum slice interval, 48 captured columns/slice, worker publication throttled to 250 ms/map, 64,000 quads maximum per CPU mesh, 6,000 quads per native batch, LOD 1/2/4/8 on budget overflow. Higher map scales sample one genuine column per map texel, not all constituent blocks. Vertical scale defaults to 0.55 of horizontal block scale. The optional automatic mode uses a shared discovered elevation datum in the current world/dimension. Manual mode uses the chosen lower cut.

## Scope and limits

Real block texture-atlas binding, native model shape resolution, animated and translucent water, exact lighting/AO of all block models, permanent world-identified disk cache, mutation-event invalidation, camera-distance LOD, greedy textured meshing, real GPU timing and other in-game configuration controls are not established for this active bridge. It uses the vanilla map texture as a color carrier modulated toward the actual block map color; this is colored voxel terrain rather than true texture-atlas terrain. Liquids are opaque in the current material. Non-full-cube blocks are represented as occupied full cubes. The older standalone core is retained with indexed/atlas-UV model support, partial-face clipping, persistence and rendering-plan tests, but that core's richer block models and disk snapshots are not connected to the active native bridge. All real world reads, native memory layouts, calling conventions, and GPU lifetime are statically investigated; device thread safety, resource lifetime and visual correctness remain to be checked. The broad manifest filters are not proof of binary compatibility: the exact GNU build ID and all fingerprints must match.

## Build and evidence

`ANDROID_NDK_HOME=/path/to/android-ndk-r28c ./build.sh /path/to/output`

CMake, Ninja, Python 3, C++20 and GNU readelf are needed. Host tests and Android compilation run with warnings as errors. `tools/make_signatures.py` regenerates the hardcoded 128-byte fingerprints from the supplied binary; `tools/audit_elf.py /path/to/libminecraftpe.so --signatures src/signatures.hpp` scans both executable segments and independently verifies function starts. No Minecraft binary, fonts, or assets are redistributed. See `evidence/continuation-audit.md` and the build, test and ELF evidence.

# Made By TheRealBatu