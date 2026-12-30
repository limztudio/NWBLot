# GPU payload packing

Shader packing follows the configured compiler's actual layout and the transport that carries it. A `float3` followed by a scalar already fits a 16-byte lane in the checked layout. Replacing that pair with `float4` does not by itself reduce storage or shader work.

Preserve live FP32 values, integer widths, required alignment, resource lifetimes, and stage semantics. Change the CPU mirror, shared offsets and strides, allocations, uploads, shader readers and writers, and pipeline push ranges together. Raw buffers follow their explicit shared byte stride; a shader's local aggregate alignment does not determine that raw stride. Structured and constant buffers require their compiled layout.

## Current compact contracts

| Payload | Bytes | Preserved data |
| --- | ---: | --- |
| [Software BVH node](../impl/ecs_render/bvh/constants.adhd) | 32 | Three FP32 minimum coordinates and the left child word, then three FP32 maximum coordinates and the right child word |
| `NwbSurfelConstants` | 80 | 20 scalar 32-bit fields (`hashCellCount`, `poolCapacity`, `frameIndex`, `updateDivisor`, `f32 cellSize`, `defaultRadius`, `normalBias`, `u32 maxAccum`, `maxAge`, `raysPerSurfel`, `spawnTile`, `screenWidth`, `screenHeight`, `resolveFactor`, `traceIndex`, `traceScheduled`, `touchedClearSlot`, `touchedWriteSlot`, `touchedPad0`, `touchedPad1`) |
| Reflection temporal push constants | 48 | 3 bindless texture handles, 2 classification buffer handles, and 7 `u32` scalars |
| Main skinning push constants (`SkinningDeformPipeline`) | 64 | 12 bindless buffer handles and 4 `u32` counts/mode (`meshletCount`, `skinCount`, `jointCount`, `skinningMode`) |
| Skinning influences (`MeshSkinningInfluenceGpu`) | 24 | Four `u16` joint IDs packed into two `u32` words, followed by four FP32 weights at byte 8 |
| Meshlet bounds push constants (`RuntimeMeshMeshletBoundsPipeline`) | 32 | 7 bindless buffer handles and `meshletCount` |
| Local bounds push constants (`RuntimeMeshLocalBoundsPipeline`) | 16 | 2 bindless buffer handles and 2 `u32` fields (`meshletCount`, `modeFlags`) |
| Normal repack push constants (`RuntimeMeshRepackNormalsPipeline`) | 28 | 6 bindless buffer handles and `meshletCount` |
| Cooked and runtime meshlet bounds (`MeshletBounds`) | 20 | Full FP32 sphere at byte 0 and packed cone word at byte 16 |

`BuildSurfelFrameConstants` initializes the frame settings of `NwbSurfelConstants`. `cellSize` stays at byte offset 16. The upload owner sets the touched-bucket selectors before copying the block. The live and snapshot surfel buffers use 64-byte records with FP32 positions, octahedral SNORM16 normals, half-precision spherical-harmonic coefficients, and exact signed cell ownership.

The skinning and runtime-mesh shaders take bindless handles and live attribute counts in their pipeline `Params`. The skinning upload preserves the FP32 weight bits. The shader converts each loaded weight to `f16` for influence filtering and the weight sum, and accumulates the weighted transforms in FP32.

Meshlet bounds use typed structured buffers `GpuBuffer<MeshletBounds>` with a 20-byte `MeshletBounds` stride. CPU types, cooker serialization, static and posed buffer uploads, culling readers, and the posed bounds writer share `size_of<MeshletBounds>()`. The mesh payload admits `MSH8` at its existing header boundary. Skin payloads reference the separate mesh asset cleanly.

## Read a packed word or convert a number

First check how the writer populated the lane. Two `f32` lanes can require different readers even when the physical formats match.

| Writer and consumer | Contents | ADHD operation |
| --- | --- | --- |
| [BVH vector loads](../impl/ecs_render/bvh/bvh_common.adhd) | The two `w` lanes preserve 32-bit child words, including flag bits. | `bit_cast<u32>(lo.w)` and `bit_cast<u32>(hi.w)` |
| [Refraction capture](../impl/ecs_render/avboit/refraction_identity.adhd) | Two `RG32_FLOAT` channels store numeric chunks of an entity ID. The first also holds boundary flags. | `cast<f32>` on write and `cast<u32>` before unpacking |

For node `i`, the mesh pointer and scene buffer readers fetch vector elements `2 * i` and `2 * i + 1`. The packed words begin at byte offsets 12 and 28 within the node. [`NwbBvhDecodeNodeVectors`](../impl/ecs_render/bvh/bvh_common.adhd) reconstructs both words before traversal tests their flags. A numeric cast there would interpret their contents as floating-point values.

To check both operations on the same inputs, run [`EcsGraphics.SharedNumericCpuGpuParity`](../tests/unit/ecs_graphics/dispatch/gpu_numeric_parity_cases.adhd). See [ADHD conversions](adhd_language_design.md#numeric-conversion-and-bit-patterns) for the equal-size rule.

## Verification and measurement

Use Slang reflection and emitted SPIR-V to establish byte sizes and offsets. Compare complete GI, skinning and reflection programs for live loads, stores, loops and arithmetic when changing packing. Check CPU transport through native layout assertions and the adjacent-record/truncated-cone regression; a failed decode must preserve the previously admitted data.

Compiled payload and upload byte counts are exact. Physical GPU allocation depends on allocator granularity; a smaller constant buffer does not establish an equal reduction in committed VRAM. Compiler equivalence alone does not establish unchanged FPS. Runtime qualification uses fresh cooked assets, rejects warnings and errors, checks rendered output, and compares matched ordinary and animated-skinning workloads. Settled GI captures require at least 30 live rendering seconds after the fixture warm-up. `surfel-gi-complex` requires at least 360 presentations and `csg_gi_temporal` requires at least 360 graphics frames before that interval.

Freeze baseline executables and matching cooked assets before rebuilding the candidate, then match host, driver, resolution, shader routes, and views. Use `nwb_skinning_culling_benchmark` (`64` animated characters through `12` culling/view cases, repeated `4` times per run) and `renderer_ab_benchmark.py` paired AB/BA blocks (`8` blocks by default) where applicable. Record asset/binary hashes, diagnostics, and relevant control scopes, and establish the timing measurement floor on the current host; aggregate GPU time is distinct from presentation FPS, and a single matched pair does not establish a repeatable speedup or cross-platform performance.


## Other live payloads

The CSG cutter record has a 96-byte stride. Its `localHalfExtentsXY` and `localHalfExtentsZFlags` words carry conservative half-extents and flags used during shape evaluation. `NwbMeshInstanceData` occupies 96 bytes with alignment. `NwbSwBvhInstance` and `NwbAvboitPushHeader` retain their required tail alignment.

A caustic emission target stores its AABB in two 16-byte vectors for 32 bytes per target.
