# GPU payload packing

Shader packing follows the configured compiler's actual layout and the transport that carries it. A `float3` followed by a scalar already fits a 16-byte lane in the checked layout. Replacing that pair with `float4` does not by itself reduce storage or shader work.

Preserve live FP32 values, integer widths, required alignment, resource lifetimes, and stage semantics. Change the CPU mirror, shared offsets and strides, allocations, uploads, shader readers and writers, and pipeline push ranges together. Raw buffers follow their explicit shared byte stride; a shader's local aggregate alignment does not determine that raw stride. Structured and constant buffers require their compiled layout.

## Current compact contracts

| Payload | Bytes | Preserved data |
| --- | ---: | --- |
| `NwbSurfelConstants` | 64 | 16 scalar 32-bit fields (`hashCellCount`, `poolCapacity`, `frameIndex`, `updateDivisor`, `f32 cellSize`, `defaultRadius`, `normalBias`, `u32 maxAccum`, `maxAge`, `raysPerSurfel`, `spawnTile`, `screenWidth`, `screenHeight`, `resolveFactor`, `pad0`, `pad1`) |
| Reflection temporal push constants | 40 | 3 bindless texture handles (`GpuRWTexture2D`, 2 × `GpuTexture2D`) and 7 `u32` scalars |
| Main skinning push constants (`SkinningDeformPipeline`) | 64 | 12 bindless buffer handles and 4 `u32` counts/mode (`meshletCount`, `skinCount`, `jointCount`, `skinningMode`) |
| Meshlet bounds push constants (`RuntimeMeshMeshletBoundsPipeline`) | 32 | 7 bindless buffer handles and `meshletCount` |
| Local bounds push constants (`RuntimeMeshLocalBoundsPipeline`) | 16 | 2 bindless buffer handles and 2 `u32` fields (`meshletCount`, `modeFlags`) |
| Normal repack push constants (`RuntimeMeshRepackNormalsPipeline`) | 28 | 6 bindless buffer handles and `meshletCount` |
| Cooked and runtime meshlet bounds (`MeshletBounds`) | 20 | Full FP32 sphere at byte 0 and packed cone word at byte 16 |

`BuildSurfelFrameConstants` is the sole producer of `NwbSurfelConstants` (`cellSize` is stored at byte offset 16). Frame values retain their exact scalar types and conversions. Persistent live and snapshot surfel records have a 96-byte stride and exact signed cell ownership.

The skinning and runtime-mesh shaders take direct bindless handles and live attribute counts directly in their `[gpu_pipeline]` `Params`.

Meshlet bounds use typed structured buffers `GpuBuffer<MeshletBounds>` with a 20-byte `MeshletBounds` stride. CPU types, cooker serialization, static and posed buffer uploads, culling readers, and the posed bounds writer share `size_of<MeshletBounds>()`. The mesh payload admits `MSH8` at its existing header boundary. Skin payloads reference the separate mesh asset cleanly.

## Verification and measurement

Use Slang reflection and emitted SPIR-V to establish byte sizes and offsets. Compare complete GI, skinning and reflection programs for live loads, stores, loops and arithmetic when changing packing. Check CPU transport through native layout assertions and the adjacent-record/truncated-cone regression; a failed decode must preserve the previously admitted data.

Compiled payload and upload byte counts are exact. Physical GPU allocation depends on allocator granularity; a smaller constant buffer does not establish an equal reduction in committed VRAM. Compiler equivalence alone does not establish unchanged FPS. Runtime qualification uses fresh cooked assets, rejects warnings and errors, checks rendered output, and compares matched ordinary and animated-skinning workloads. Settled GI captures require at least 30 live rendering seconds after the fixture warm-up. The CSG GI capture requires at least 360 successful presentations before that interval.

Freeze baseline executables and matching cooked assets before rebuilding the candidate, then match host, driver, resolution, shader routes and views. Warm each ordinary GI cache separately, discard at least 30 seconds and retain at least 30 seconds of positive timing intervals. The skinning comparison runs 64 animated characters through 12 culling/view cases, repeated four times per run, with two complete runs per build in before/after/after/before order. Record asset/binary hashes, diagnostics and relevant control scopes. Keep the 0.015 ms skinning timing floor explicit when interpreting small dispatch differences; aggregate GPU time is distinct from presentation FPS. A single matched pair does not establish a repeatable speedup or cross-platform performance.


## Candidates retained at their current sizes

Removing the CSG cutter header padding leaves its compiled 96-byte stride unchanged. Mesh instance, software instance, and AVBOIT tails also retain their required aligned size. These cases do not justify spelling-only conversions.

Three `float2` fields can shrink caustic emission targets from 32 to 24 bytes, but the checked coordinate consumer adds a load and the target list is small. The current 32-byte layout remains until a full workload comparison establishes a useful benefit. Packing does not reduce precision or bake frame parameters into shader arithmetic merely to remove more words.
