# Shaders

Engine and smoke shaders live alongside their owning C++/ADHD modules as `.adhd` sources (not under `assets/` as `.nwb` files). Targets owning shader `.adhd` sources (`[gpu_kernel]` / pipeline classes / `gpu_for`) register with `nwb_target_adhd_sources(<target> [SMOKE_SHADERS] [NO_SHADERS] [EMIT_SLANG] [NAMESPACE "..."] SOURCES ...)`; `nwb_adhd_compiler` automatically partitions C++ vs Slang vs cook-time shader metadata and emits `${CMAKE_BINARY_DIR}/adhd_shaders.list` and `${CMAKE_BINARY_DIR}/adhd_smoke_shaders.list` via `--emit-shader-list`. CMake writes `${CMAKE_BINARY_DIR}/adhd_shader_includes.list` separately. Host code includes `[gpu_pipeline]` or `[gpu_kernel]` `.adhd` files directly and dispatches via generated `<Kernel>GpuKernel` / `<Pipeline>` wrappers (`GpuDispatch*`, `GpuDraw*`, `GpuGraph*`) or `GpuShaderId(PipelineClass, "stage")`.

Author compute kernels with `[gpu_kernel(gx, gy, gz)]`, graphics, mesh, compute and ray-tracing pipelines with public stage methods (`vertex`, `hull`, `domain`, `geometry`, `fragment`, `amplification`, `mesh`, `compute`, `raygeneration`, plus `[ray_stage(...)]` methods and `[wavesize(N)]` / `[topology]` / `[raster]` / `[depth_stencil]` / `[blend]` / `[rt_formats]` / `[depth_format]` / `[sample_count]` / `[ray_tracing]` / `[ray_hit_group]` attributes), and inline compute loops with `gpu_for`.

Omit `[gpu_pipeline]` when stage or parameter attributes, pipeline state, cook options or `[use_stage]` identify the pipeline. Keep the marker when ordinary CPU methods would have the same declaration. See [compiler-inferred attributes](../../docs/adhd_language_design.md#compiler-inferred-attributes).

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

`interface IShader` (`asset.adhd`) declares the pure contract (`entryPoint()`, `bytecode()`, `loadBinary(...)`) without owning member fields; each final concrete stage type stores its entry-point range and bytecode and delegates `loadBinary` to shared `LoadShaderBinaryForStage(...)`, with physical stages mapped via `s_ShaderAssetTypes` (`shader_types.adhd`) and resolved via `RequireAssetTypeIndex<ShaderT>` (`loader.adhd`). Each type has a registered codec such as `ComputeShaderAssetCodec` or `PixelShaderAssetCodec`; serialization, payload layout, compiler invocation, variants, and dependency handling remain shared. Concrete types add no per-object stage storage or bytecode copies.

During graphics cooking, `asset_builder` receives code-owned shaders via `--shader-list` (supplied automatically from `${CMAKE_BINARY_DIR}/adhd_shaders.list` by `pipeline/launch.py`) and calls `ExtractAdhdShaderCookEntries` (`cook_shader_metadata.adhd` -> `ExtractAdhdShaderMetadata` in `adhd_shader_bridge.*` -> `Core::Metascript::Adhd::ShaderMetadataExtractor::ExtractFromSource`). Shader cooking expands the defines from those records, hashes the compiler inputs, and calls `ComputeSlangCompilerFingerprint` and `CompileSlangShaderVariant` (`cook_slang_compiler.adhd` -> in-process `CompileSlangSourceToSpirv` using static `nwb::slang`) to build and validate the bytecode. `global/source_text.{h,adhd}` owns source-line splicing (`SpliceSourceLines`) and comment masking (`MaskCStyleSourceComments`, used by `ShaderMetadataExtractor` inside `shader_metadata.cpp`), `adhd_shader_bridge.{h,cpp}` owns `ScanAdhdShaderSourceDirectives` and `ScanAdhdInterfaceDispatchUsages`, and `source_dependencies.adhd` owns `CheckShaderIncludeCandidateCached`, `ResolveShaderIncludeFileCached`, `EnsureShaderSourceFileEntryCached`, and `GatherShaderSourceDependenciesAndDispatchesCached`. There is no compiler interface, factory, injection path, or production file-parsing convenience overload. All 14 physical stages remain supported through the compiler and archive mappings.

Shader-volume cooking computes a configuration-independent fingerprint of the Slang compiler build tag (`SlangCompilerBuildTag()`), ADHD shader compiler version tag (`AdhdShaderCompilerVersionTag()`, which incorporates the running producer executable's SHA-256 fingerprint alongside the ADHD compiler version), plus shared compiler flags, baseline capabilities, and stage mappings once per nonempty append. The source checksum incorporates that fingerprint and the variant-specific optimization, debug setting, and capabilities. The cache stores `<16-hex-source-checksum>.spv` directly under `__asset_cache/` alongside GPU-reachable dependency sidecars under `__asset_cache/shader_gpu_deps/<hash>.deps` (`SaveShaderGpuDepSidecar` in `impl/assets_graphics/cook_shader_plan_and_validation.adhd`, populated via `CollectGpuDependencies` / `PruneUnusedShaderIncludeDirectories` during volume cooking). When the lowered-Slang cache is enabled and the lowered shader has no external includes, cooking can also use a `slang_<16-hex-checksum>.spv` cache record. A cache hit must satisfy the same complete SPIR-V, exact entry-point, and physical-stage validation as freshly compiled output; a malformed or wrong-stage record is rebuilt. Each compilation runs in an isolated pooled Slang global session and publishes validated bytecode atomically through `StagedFileWriter::writeBinaryAtomic`.

Dependency discovery ignores commented directives and resolves literal includes across escaped line endings. Unplanned macro includes, `#include_next`, and `#import` are rejected so cache keys cannot omit compiler inputs. Polymorphic shader dispatch (`INwbMaterialSurfaceProvider`, `INwbDeferredBxdf`, `INwbCsgShapeEvaluator`) uses `GpuDispatchInterface<I>(id, fallback)` with `--interface-dispatch` (`shader_composition.adhd` / `ShaderProgrammaticInstantiation` / `shader_composition.manifest`) and live `ShaderHotReloader` (`shader_hot_reloader.adhd`) watching pruned GPU-reachable closures. An empty manifest path explicitly disables composition loading. A supplied path must refer to a readable, current-format manifest or hot-reload initialization fails. Language-level Slang import dependency discovery is not implemented; first-party shaders use `#include`.

UTF-8 BOMs on shader sources and included files are stripped in memory (`StripUtf8Bom`) when lowering ADHD shaders before passing the lowered module in memory via `session->loadModuleFromSourceString(...)` to `nwb::slang`.

Use `Core::Assets::AssetRef<ComputeShader>` or the required concrete type for a known stage. `ShaderAssetLoader::Load<ComputeShader>(...)` (`loader.adhd`, supporting `ShaderLoadOptions` with `requiredWaveSize` and up to 32 `ShaderSpecialization` entries) derives the stage from that type. A heterogeneous material stage array uses `AssetRef<IShader>`, while known AVBOIT pixel bindings use `AssetRef<PixelShader>`. `IShader` is abstract and is not registered as a generic loadable asset.

Archive stage names also describe roles. `mesh_compute` selects `ComputeShader` payloads. An explicit archive role selects the lookup key without changing the concrete type's physical stage. Typed materials author `.adhd` `interface`, `surface` (`INwbMaterialSurfaceProvider`), and `bxdf` (`INwbDeferredBxdf`) files, which cooking programmatically instantiates into surface and AVBOIT pixel shaders (`BuildMaterialPassPixelShaderEntries` in `impl/assets_material/material_avboit_shader_generator.adhd`) paired with the shared mesh shader; opaque/non-refractive materials may alternatively supply an explicit `mesh`/`ps` `shaders` map.

Loading validates the bytecode payload, bounded SPIR-V instruction stream, and exact entry point for the concrete physical stage before publishing the asset's state. A wrong-stage or malformed payload fails cleanly without replacing loaded entry-point or bytecode storage. Validation reads byte views directly, including unaligned payload offsets, without copying into a temporary word vector. Backend shader-module creation retains its own validation through the selected graphics API. Rendering accesses the admitted data directly; it adds no per-frame virtual stage dispatch.

Runtime GPU dispatch and graph passes (`nwb_assets_shader_loader`) are implemented across the `gpu_*.adhd` modules (and re-exported through `gpu_kernel_dispatcher.adhd` alongside `gpu_graph_resource_collector.adhd` and `gpu_readback.adhd`): `GpuKernelPipelineCache`, `GpuGraphicsPipelineCache`, `GpuRayTracingPipelineCache`, `GpuKernelCommandContext`, `GpuGraphicsCommandContext`, `GpuRayTracingCommandContext`, `GpuSpillParamAllocator` (timeline-guarded frame ring slots via `GpuSubmissionCompletionFrontier` with dynamic growth up to 8 slots), `GpuOwned*`/`GpuGrowing*`/`GpuOwnedDual*` CPU/GPU coherent mirrors, `GpuGraphResourceUseCollector`, `GpuGraphComputePass`, `GpuGraphComputeScope`, `GpuGraphGraphicsPass`, `GpuGraphRayTracingPass`, `GpuGraphWriteBackBatch`, and `GpuReadbackHandle`/`GpuTextureReadbackHandle`/`GpuReadbackRing`/`GpuReadbackSubmissionTracker`.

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
