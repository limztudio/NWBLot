# Shaders

Engine and smoke shaders live alongside their owning C++/ADHD modules as `.adhd` sources (not under `assets/` as `.nwb` files). Targets owning shader `.adhd` sources (`[gpu_kernel]` / pipeline classes / `gpu_for`) register with `nwb_target_adhd_sources(<target> [SMOKE_SHADERS] [NO_SHADERS] [EMIT_SLANG] [NAMESPACE "..."] SOURCES ...)`; `nwb_adhd_compiler` automatically partitions C++ vs Slang vs cook-time shader metadata and emits `${CMAKE_BINARY_DIR}/adhd_shaders.list` and `${CMAKE_BINARY_DIR}/adhd_smoke_shaders.list` via `--emit-shader-list`. CMake writes `${CMAKE_BINARY_DIR}/adhd_shader_includes.list` separately. Host code includes `[gpu_pipeline]` or `[gpu_kernel]` `.adhd` files directly and dispatches via generated `<Kernel>GpuKernel` / `<Pipeline>` wrappers (`GpuDispatch*`, `GpuDraw*`, `GpuGraph*`) or `GpuShaderId(PipelineClass, "stage")`.

Author compute kernels with `[gpu_kernel(gx, gy, gz)]`, graphics, mesh, compute and ray-tracing pipelines with public stage methods (`vertex`, `hull`, `domain`, `geometry`, `fragment`, `amplification`, `mesh`, `compute`, `raygeneration`, plus `[ray_stage(...)]` methods and `[wavesize(N)]` / `[topology]` / `[raster]` / `[depth_stencil]` / `[blend]` / `[rt_formats]` / `[depth_format]` / `[sample_count]` / `[ray_tracing]` / `[ray_hit_group]` attributes), and inline compute loops with `gpu_for`.

Omit `[gpu_pipeline]` when stage or parameter attributes, pipeline state, cook options or `[use_stage]` identify the pipeline. Keep the marker when ordinary CPU methods would have the same declaration. See [compiler-inferred attributes](../../docs/adhd_language_design.md#compiler-inferred-attributes).

## Match the archive role to a physical stage

| GPU pipeline / physical stage | Runtime type | Physical stage |
| --- | --- | --- |
| `"vertex"` | `VertexShader` | `Vertex` |
| `"hull"` | `HullShader` | `Hull` |
| `"domain"` | `DomainShader` | `Domain` |
| `"geometry"` | `GeometryShader` | `Geometry` |
| `"fragment"` | `PixelShader` | `Pixel` |
| `"compute"` | `ComputeShader` | `Compute` |
| `"amplification"` | `AmplificationShader` | `Amplification` |
| `"mesh"` | `MeshShader` | `Mesh` |
| `"raygeneration"` | `RayGenerationShader` | `RayGeneration` |
| `"anyhit"` | `AnyHitShader` | `AnyHit` |
| `"closesthit"` | `ClosestHitShader` | `ClosestHit` |
| `"miss"` | `MissShader` | `Miss` |
| `"intersection"` | `IntersectionShader` | `Intersection` |
| `"callable"` | `CallableShader` | `Callable` |

The optional cook attribute on `[gpu_kernel]`, pipeline classes or stage methods, and `gpu_for` declarations is `[shader_define("NAME", "v0", ...)]` (repeatable per define axis). Virtual shader asset names (`[shader_name(...)]`) and manual optimization levels (`[shader_opt(...)]`) are prohibited; asset names are decided automatically from the source path and entrypoint, and the cooker selects `-O3` for `fin` or when compiling without debug information, otherwise `-O0` for `dbg` and `tooldbg` or `-O2` for other configurations. SPIR-V capabilities (`spvRayQueryKHR`, `spvGroupNonUniform*`), mesh `payload` parameters, and mesh compute shadow variants (`NWB_MESH_SHADER_EMULATION_COMPUTE`) are deduced automatically by the compiler and cooker. The compiler evaluates `#if`/`#ifdef`/`#else` guards in metadata-scan mode so guarded dual-stage files (such as `mesh` + `NWB_MESH_SHADER_EMULATION_COMPUTE` compute emulation) extract cleanly without collision. Reserved engine implicit defines such as `NWB_CAUSTIC_PHOTON_TRANSPORT`, `NWB_CSG_ENABLED`, and `NWB_MESH_SHADER_EMULATION_COMPUTE` belong in shader source and are rejected in `[shader_define(...)]`. Define names must be ASCII identifiers; values must be nonempty and cannot contain `;`, `|`, NUL/CR/LF, or leading/trailing whitespace because variant signatures must round-trip exactly.

`interface IShader` (`asset.adhd`) declares the pure contract (`entryPoint()`, `bytecode()`, `loadBinary(...)`) without owning member fields; each concrete stage owns a `ShaderStageStorage` with its entry-point range and bytecode and delegates loading through that storage to `LoadShaderBinaryForStage(...)`, with physical stages mapped via `s_ShaderAssetTypes` (`shader_types.adhd`) and resolved via `RequireAssetTypeIndex<ShaderT>` (`loader.adhd`). Each type has a registered codec such as `ComputeShaderAssetCodec` or `PixelShaderAssetCodec`; serialization, payload layout, compiler invocation, variants, and dependency handling remain shared. Concrete types add no per-object stage storage or bytecode copies.

## Trace a compiled variant

1. The [graphics cook plan](../assets_graphics/cook/shader_cook_plan.adhd) selects the shader sources and variants.
2. [ADHD lowering](cook/adhd_lowering.adhd) and [shader composition](cook/shader_composition.adhd) provide Slang source for the [variant compiler](cook/slang_variant_compiler.adhd).
3. The [loader](loader.adhd) resolves the requested key. The [SPIR-V entry point parser](../../core/graphics/spirv_entry_point.h) checks the execution model and exact entry point when the stage is admitted.

For a kernel that compiles but reads the wrong values, compare its field offsets and [numeric conversions](../../docs/adhd_language_design.md#numeric-conversion-and-bit-patterns). A float lane can carry an integer word even when the descriptor and stride are correct.

During graphics cooking, `asset_builder` receives code-owned shaders via `--shader-list` (automatically supplied by `pipeline/launch.py` when the build directory contains `adhd_shaders.list`) and calls `ExtractAdhdShaderCookEntries` (`cook/shader_metadata.adhd` -> `ExtractAdhdShaderMetadata` in `cook/adhd_metadata.adhd` -> `Core::Metascript::Adhd::ShaderMetadataExtractor::ExtractFromSource`). Shader cooking expands the defines from those records, hashes the compiler inputs, and calls `ComputeSlangCompilerFingerprint` and `CompileSlangShaderVariant` in `cook/slang_variant_compiler.adhd` to build and validate the bytecode. `cook/adhd_lowering.adhd` prepares the ADHD compiler inputs, resolves shader dependencies and selects capabilities. `cook/slang_session.adhd` applies stage, search path and macro settings before calling the statically linked Slang SDK through [the Slang bridge](../../3rd_parties/slang/adhd/compilation_session.adhd). `global/source_text.{h,adhd}` owns source-line splicing (`SpliceSourceLines`) and comment masking (`MaskCStyleSourceComments`, used by `ShaderMetadataExtractor` inside `shader_metadata.cpp`), `cook/adhd_metadata.adhd` owns `ScanAdhdShaderSourceDirectives` and `ScanAdhdInterfaceDispatchUsages`, and `cook/source_dependencies.adhd` owns `CheckShaderIncludeCandidateCached`, `ResolveShaderIncludeFileCached`, `EnsureShaderSourceFileEntryCached`, and `GatherShaderSourceDependenciesAndDispatchesCached`. There is no compiler interface, factory, injection path, or production file-parsing convenience overload. All 14 physical stages remain supported through the compiler and archive mappings.

Shader-volume cooking computes a configuration-independent fingerprint of the Slang compiler build tag (`SlangCompilerBuildTag()`), ADHD shader compiler version tag (`AdhdShaderCompilerVersionTag()`, which incorporates the running producer executable's SHA-256 fingerprint alongside the ADHD compiler version), plus shared compiler flags, baseline capabilities, and stage mappings once per nonempty append. The source checksum incorporates that fingerprint and the variant-specific optimization, debug setting, and capabilities. The cache stores `<16-hex-source-checksum>.spv` directly under `__asset_cache/` alongside GPU-reachable dependency sidecars under `__asset_cache/shader_gpu_deps/<hash>.deps` (`SaveShaderGpuDepSidecar` in `impl/assets_graphics/cook/shader_plan_and_validation.adhd`, populated via `CollectGpuDependencies` / `PruneUnusedShaderIncludeDirectories` during volume cooking). When the lowered-Slang cache is enabled and the lowered shader has no external includes, cooking can also use a `slang_<16-hex-checksum>.spv` cache record. A cache hit must satisfy the same complete SPIR-V, exact entry-point, and physical-stage validation as freshly compiled output; a malformed or wrong-stage record is rebuilt. Each compilation runs in an isolated pooled Slang global session and publishes validated bytecode atomically through `StagedFileWriter::writeBinaryAtomic`.

Dependency discovery ignores commented directives, resolves literal includes across escaped line endings, and rejects macro includes, `#include_next`, and `#import` so cache keys cannot omit compiler inputs. Polymorphic shader dispatch (`INwbMaterialSurfaceProvider`, `INwbDeferredBxdf`, `INwbCsgShapeEvaluator`) uses `GpuDispatchInterface<I>(id, fallback)` with `--interface-dispatch` (`cook/shader_composition.adhd` / `ShaderProgrammaticInstantiation` / `shader_composition.manifest`) and live `ShaderHotReloader` (`shader_hot_reloader.adhd`) watching pruned GPU-reachable closures. An empty manifest path explicitly disables composition loading. A supplied path must refer to a readable, current-format manifest or hot-reload initialization fails. Language-level Slang import dependency discovery is not implemented; first-party shaders use `#include`.

UTF-8 BOMs on shader sources and included files are stripped in memory (`StripUtf8Bom`) when lowering ADHD shaders before passing the lowered module in memory via `session->loadModuleFromSourceString(...)` to `nwb::slang`.

## Load a stage and reuse its pipeline

Use `Core::Assets::AssetRef<ComputeShader>` or the required concrete type for a known stage. The free function `Load<ComputeShader, Resolver>(...)` in `loader.adhd` derives the stage from that type and uses the supplied resolver to locate the archive entry. `ShaderLoadOptions` supports `requiredWaveSize` and up to 32 `ShaderSpecialization` entries. A heterogeneous material stage array uses `AssetRef<IShader>`, while known AVBOIT pixel bindings use `AssetRef<PixelShader>`. `IShader` is abstract and is not registered as a generic loadable asset.

Archive stage names also describe roles. `mesh_compute` selects `ComputeShader` payloads. An explicit archive role selects the lookup key without changing the concrete type's physical stage. Typed materials resolve `surface_param`, `surface`, and `bxdf` nicknames from attributed ADHD declarations under the supplied shader roots. The surface and BXDF declarations implement `INwbMaterialSurfaceProvider` and `INwbDeferredBxdf`. Cooking generates the surface and required AVBOIT pixel shaders through `BuildMaterialPassPixelShaderEntries` in `impl/assets_material/cook/material_avboit_shader_generator.adhd` and pairs them with the shared mesh shader. Opaque, non-refractive materials can instead supply an explicit `mesh`/`ps` `shaders` map.

Loading validates the bytecode payload, bounded SPIR-V instruction stream, and exact entry point for the concrete physical stage before publishing the asset's state. A wrong-stage or malformed payload fails cleanly without replacing loaded entry-point or bytecode storage. Validation reads byte views directly, including unaligned payload offsets, without copying into a temporary word vector. Backend shader-module creation retains its own validation through the selected graphics API. Rendering accesses the admitted data directly; it adds no per-frame virtual stage dispatch.

[Shader loading](loader.adhd) belongs to `nwb_assets_shader_loader`. [GPU dispatch](../graphics/dispatch/gpu_kernel_dispatcher.adhd) and graph passes belong to `nwb_gpu_dispatch` in `NWB::Impl::GpuDispatch`. The [dispatch modules](../graphics/dispatch/) own pipeline caches, command contexts, CPU/GPU resource mirrors, spill allocation and readback. [Shared graphics code](../graphics/common/) and [bindless bindings](../graphics/bindless/) are available through `nwb_impl_graphics_common`.

Pipeline caches use the variant keys emitted by the ADHD compiler. A shared stage variant uses a single name, including `default` for shaders without defines. Graphics and mesh pipelines can also pair a shared pre-raster variant with a fragment variant. Fully specified keys contain five graphics, three mesh, or six ray-tracing variants separated by `|`. Empty fields and partial lists are invalid. Compute lookups specify the same acceleration-structure layout as registration. Ray-tracing shader tables record all shader dependencies so a reload can invalidate every affected table.

Build and cook through the [root launcher](../../launcher/README.md) and [pipeline workflow](../../pipeline/readme.md).

## Application shader hot reload

An application that supports `--shader-hot-reload` calls `nwb_enable_shader_hot_reload(target)`
after declaring its executable. With `NWB_BUILD_PIPELINE=ON`, this links the ADHD shader
reloader and generates the shader list for development builds. The final executable omits
the reloader and its compiler dependencies.

The loader requests a registered `Core::Assets::IShaderHotReloader` only when hot reload
is enabled. A project can supply its own provider with `registration ShaderHotReload(factory);`
in a linked ADHD module. Register exactly one factory accepting `mut GlobalAllocator` and
returning `UniquePtr<IShaderHotReloader>`. If creation or initialization fails, the loader
continues using the project's original asset binaries.
