# Source and rendering audit

## Reference comparison

The supplied Bedrock images show a blue/green/sand relief with abrupt column walls, discontinuous dark lines and few recognizable individual blocks. The screenshots report 20 and 22 FPS; they are not controlled benchmarks. The 100.05-second Java showcase was sampled at 8-second intervals. It visibly contains snow-covered individual trees, steep mountains with stepped block detail, distinct cliffs, terrain cross-sections and a UI with 3D/2D mode, starting Y and rotation. These visual observations establish a target for voxel-level geometry rather than map texture relief; the video does not prove its implementation or performance.

## Original source: verified findings

| Source | Finding | Consequence |
|---|---|---|
| `src/relief.hpp: heights` | 4×4 map pixels averaged into 32×32 grid, RGB luminance weighted 0.2126/0.7152/0.0722, outward depth 1.5 + 18×luminance | Elevation reflects color, not world Y. Water, sand and grass obtain unrelated elevation. |
| `src/relief.hpp: emit` | One top quad per grid cell, side strips to lower adjacent heights, single center UV for every side vertex | Terrain lacks overhangs and individual block geometry; sides repeat a single texel. No true block atlas UVs. |
| `src/lifecycle.cpp: detourMap` | Reads 128×128 packed saved-map color vector at +0x30/+0x38 and computes relief every eligible render | No map ID, center, scale, dimension, block data or explored-mask capture; CPU recomputation on every draw. |
| `src/lifecycle.cpp: detourDraw` | Temporary 0x260-byte Mesh built via native Tessellator and destroyed on each buffered draw | Per-draw tessellation/mesh creation; GPU upload count and lifetime are not measured or established. |
| `src/lifecycle.cpp: detourVert` | Immediate path inserts all relief vertices at native foreground vertex callsite and suppresses the remaining three original vertices | No persistent mesh; exact behavior depends on hook return-address behavior and renderer state. |
| `src/terrain.cpp: map3d_build` | Standalone exported/tested API accepts optional elevations but normalizes each map independently; defaults to luminance | Not invoked by active native hook; cannot correct the actual displayed height. Per-map normalization would break neighboring maps. |
| `src/lifecycle.cpp: remove` | Unhooks in reverse order but does not synchronize with render calls in flight | Hot unload and async mesh ownership require real runtime synchronization. |
| `manifest.json` | Original mod ID, author, version, entry and requested compatibility patterns; exact build ID checked at enable | Preserve original manifest semantics in a future integrated release; broad manifest filters are not binary support. |

The screenshot seam/flicker cause is not proven. The column top and strip edges create T-junctions where multiple elevations meet; discontinuous water depth and lack of true material/depth separation are structural defects. Original host tests verified winding, so there is no evidence to claim reversed winding everywhere. A native frame capture is needed to distinguish depth conflict, raster cracks, texture sampling and resource lifetime issues.

## ELF evidence

Target build ID `e96ddd68541814923c35460f8b99f27a66c51232`; actual SHA-256 in `evidence/elf-audit.json`. All 14 original 128-byte signatures have a unique aligned match at the expected RVA across executable PT_LOAD segments. All 14 starts are in the unwind index and have exact FDE ranges. Five signatures extend past their function bounds (context accessor, begin, normal, end and colors accessor): those are contextual fingerprints, not wholly function-local prologues. Several labels are inferred from original callsite analysis, not exported names.

- `ItemFrameRenderer` RTTI primary address point `0x139d6240`; slot 3 points to `0xab6f4e8`. `MapRenderer` address point `0x139d4ce8`; slot 4 is `0xab530d8`, distinct from the nonvirtual saved-map helper at `0xaad0c90`. The actual item frame caller at `0xab6d9cc` places saved data in x5, context in x1 and passes two stack argument slots. The original evidence gives the native foreground mesh and x8 indirect result conventions.
- `StructureVolumeRenderer` RTTI address point `0x13881520`, 23 contiguous candidate text entries. Slot 3 (`0x9a330a4`) allocates a 0x2a0 object and writes a result pair through x8. Slot 17 (`0x9a33120`) uses several virtual dispatches and an internal helper `0x9a33294`; these are not sufficient to declare a safe 3D preview renderer interface. The `3d_structure_renderer` string reference at `0x9a86330` is in a different function (`0x9a7fc88`) and leads to `0x9a8dd1c`. `UIStructureVolumeCapture texture` and clear-color/depth strings have separate references in later renderer code. The evidence suggests multiple stages of structure preview setup and capture; it does not establish reusable world-space mesh submission or that StructureVolumeRenderer is a block mesh generator.
- `BlockSource` primary address point `0x13d6e860`, 67 contiguous candidate entries; `LevelRendererCamera` `0x13a55ce0`, 27 candidates; `TextureAtlas` `0x13a54088`, two. No candidate is called by the new component. `Rendering_BlockTessellator` references `0xd0d7940` in function `0xd0ce564`, but is a profiling/string lead, not a verified model tessellation ABI. `FrameBuilder::insert` instantiation strings for `RenderChunkGeometryDescription` and `RenderMeshFallbackDescription` exist, but strings do not establish argument layouts or safe resource ownership. No exact simple RTTI name for `BlockTessellator`, `RenderChunkBuilder`, `RenderChunkGeometry`, `MatrixStack`, `ScreenContext` or `Tessellator` was found by the exact-name scan; this is not evidence they are absent from the game.
- `pl_hook` and `pl_unhook` exports exist in supplied Preloader. The baseline source compiled and produced a byte-identical library. No new private offset, vtable call, or hook ABI was invented. The new core does not use native signatures because it does not call Minecraft functions.

Raw disassembly: `evidence/rechecked-native-calls.asm`; original ABI documentation is in `evidence/original_native_abi.md`; all signature results and RTTI candidates are in `evidence/elf-audit.json`. No independent source-level rendering database was present beyond the supplied ELF, framework prompt and original evidence archive.

## Tests and performance

Host Release tests and CTest pass. ASan/UBSan run passes. NDK r28c ARM64/API 28 Release core shared library builds; `readelf` confirms ELF64 AArch64 shared object. Benchmark inputs are generated solely as test fixtures and never used by production mesh code. The measured 128×128 footprint has 64 chunks with 64 vertical cells, a solid base and stepped tops. It exercises the full cube face path and cache. See `evidence/host-tests.txt` for exact timings and counts. No device GPU uploads, render draw calls, frame time, FPS improvement, resource lifetime, texture fidelity or visual parity measured.

## Integration still required

1. Establish stable world identity, saved map metadata and chunk/block state/lighting/tint acquisition on a known safe game thread; distinguish loaded data from unknown data. Feed immutable snapshots and actual authored model geometry to the core.
2. Establish real RenderDragon atlas/material bindings, block-model UVs, alpha/cutout/translucent passes, depth state, sorting and GPU mesh ownership. The existing map material/texture variant is not a verified substitute. Verify deferred frame consumption and release fences.
3. Connect replacement meshes to the verified item-frame transform, validate every face/rotation and map scale, retain the vanilla foreground whenever full real geometry cannot be submitted, and preserve map decorations and unrelated frame behavior. Add controls, LOD, visible-region updates and game-thread lifecycle.
4. Run device instrumentation on Android ARM64 against 1.26.66.1. Capture screenshots/video, verify wall/floor/ceiling and glow frames, map adjacency, dimension switching and block edits, and measure frame time, memory and actual draw/upload counts. Only then package an installable mod under the original identity.

This audit and the CPU core do not satisfy complete native rendering parity. No installable replacement is supplied rather than publishing another color-relief implementation or a library that only pretends to render terrain.
