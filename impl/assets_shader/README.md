# Shaders

Engine and smoke shaders live alongside their owning C++/ADHD modules as `.adhd` sources (not under `assets/` as `.nwb` files). Targets owning shader `.adhd` sources (`[gpu_kernel]` / `[gpu_pipeline]` / `gpu_for`) register with `nwb_target_adhd_sources(<target> [SMOKE_SHADERS] [EMIT_SLANG] [NAMESPACE "..."] SOURCES ...)`; `adhd_compiler` automatically decides C++ vs Slang vs cook-time shader compilation and generates `${CMAKE_BINARY_DIR}/adhd_shaders.list` via `adhd_compiler --emit-shader-list`. Host code includes `[gpu_pipeline]` or `[gpu_kernel]` `.adhd` files directly and dispatches via generated `<Kernel>GpuKernel` / `<Pipeline>` wrappers (`GpuDispatch*`, `GpuDraw*`, `GpuGraph*`) or `GpuShaderId(PipelineClass, "stage")`.

Author compute kernels with `[gpu_kernel(gx, gy, gz)]`, multi-stage graphics/mesh/compute/raytracing pipelines with `[gpu_pipeline]` (`vertex`, `hull`, `domain`, `geometry`, `fragment`, `amplification`, `mesh`, `compute`, `raygeneration`, plus `[ray_stage(...)]` methods), and inline compute loops with `gpu_for`. Legacy `[shader(...)]` free functions, `[shader_name(...)]`, and `SHADERS` CMake flags are retired.

| `[gpu_pipeline]` / physical stage | Runtime type | Physical stage |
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

Optional cook attributes permitted on `[gpu_kernel]`, `[gpu_pipeline]` (class or stage method), and `gpu_for` declarations are `[shader_opt("none"|"default"|"high"|"maximal")]` and `[shader_define("NAME", "v0", ...)]` (repeatable per define axis). Virtual shader asset names are decided automatically from the source path and entrypoint; `[shader_name(...)]` is prohibited. SPIR-V capabilities (`spvRayQueryKHR`, `spvGroupNonUniform*`), mesh `payload` parameters, and mesh compute shadow variants (`NWB_MESH_SHADER_EMULATION_COMPUTE`) are deduced automatically by the compiler and cooker. The compiler evaluates `#if`/`#ifdef`/`#else` guards in metadata-scan mode so guarded dual-stage files (such as `mesh` + `NWB_MESH_SHADER_EMULATION_COMPUTE` compute emulation) extract cleanly without collision. Standalone shader and include `.nwb` files are retired. Reserved engine implicit defines such as `NWB_CAUSTIC_PHOTON_TRANSPORT`, `NWB_CSG_ENABLED`, and `NWB_MESH_SHADER_EMULATION_COMPUTE` belong in shader source and are rejected in `[shader_define(...)]`. Define names must be ASCII identifiers; values cannot contain semicolons, NUL/CR/LF, or leading/trailing whitespace because variant signatures must round-trip exactly.

`interface IShader` (`asset.adhd`) declares the pure contract (`entryPoint()`, `bytecode()`, `loadBinary(...)`) without owning member fields; each final concrete stage type stores its entry-point range and bytecode and delegates `loadBinary` to shared `LoadShaderBinaryForStage(...)`, with physical stages mapped via `s_ShaderAssetTypes` (`shader_types.adhd`) and resolved via `RequireAssetTypeIndex<ShaderT>` (`loader.adhd`). Each type has a registered codec such as `ComputeShaderAssetCodec` or `PixelShaderAssetCodec`; serialization, payload layout, compiler invocation, variants, and dependency handling remain shared. Concrete types add no per-object stage storage or bytecode copies.

During graphics cooking, `asset_builder` receives code-owned shaders via `--shader-list` (supplied automatically from `${CMAKE_BINARY_DIR}/adhd_shaders.list` by `pipeline/launch.py`) and calls `ExtractAdhdShaderCookEntries` (`cook_shader_metadata.adhd` -> `ExtractAdhdShaderMetadata` in `adhd_shader_bridge.*` -> `Core::Metascript::Adhd::ShaderMetadataExtractor::ExtractFromSource`). Shader cooking expands the defines from those records, hashes the compiler inputs, and calls `ComputeSlangCompilerFingerprint` and `CompileSlangShaderVariant` (`cook_slang_compiler.adhd` -> in-process `CompileSlangSourceToSpirv` using `nwb::slang`) to build and validate the bytecode. `global/source_text.{h,adhd}` owns source-line splicing (`SpliceSourceLines`) and comment masking (`MaskCStyleSourceComments`), `cook_types.adhd` owns `TryExtractIncludeDirective`, and `source_dependencies.adhd` owns `CheckShaderIncludeCandidateCached`, `ResolveShaderIncludeFileCached`, and `GatherShaderSourceDependencies`. There is no compiler interface, factory, injection path, or production file-parsing convenience overload. All 14 physical stages remain supported through the compiler and archive mappings.

Shader-volume cooking computes a configuration-independent fingerprint of the Slang compiler build tag (`SlangCompilerBuildTag()`), ADHD shader compiler version tag (`AdhdShaderCompilerVersionTag()`, which incorporates the running producer executable's SHA-256 fingerprint alongside the ADHD compiler version), and shared flags, capabilities, debug/final options, stage mappings, and optimization options once per nonempty append. That fingerprint participates in each source checksum. The cache stores `<16-hex-source-checksum>.spv` (and lowered-Slang `slang_<16-hex-checksum>.spv`) directly under the flat cache directory (`__asset_cache/`, with no per-configuration subdirectory), without a paired checksum file. A cache hit must satisfy the same complete SPIR-V, exact entry-point, and physical-stage validation as freshly compiled output; a malformed or wrong-stage record is rebuilt. Each compilation runs in an isolated pooled Slang global session and publishes validated bytecode atomically through `StagedFileWriter::writeBinaryAtomic`.

Dependency discovery ignores commented directives and resolves literal includes across escaped line endings. Unplanned macro includes, `#include_next`, and `#import` are rejected so cache keys cannot omit compiler inputs. Polymorphic shader dispatch (`INwbMaterialSurfaceProvider`, `INwbDeferredBxdf`, `INwbCsgShapeEvaluator`) uses `GpuDispatchInterface<I>(id, fallback)` with `--interface-dispatch` and `shader_composition.manifest`, replacing `#include_generated` and `.bxdf`/`.surface` fragment synthesis. Language-level Slang import dependency discovery is not implemented; current first-party shaders use includes.

UTF-8 BOMs on shader sources and included files are stripped in memory when lowering ADHD shaders before passing the lowered module to Slang. Cleanup of temporary compiler directories and diagnostics is attempted on success and failure; a removal failure emits a diagnostic.

Use `Core::Assets::AssetRef<ComputeShader>` or the required concrete type for a known stage. `ShaderAssetLoader::Load<ComputeShader>(...)` derives the stage from that type. A heterogeneous material stage array uses `AssetRef<IShader>`, while known AVBOIT pixel bindings use `AssetRef<PixelShader>`. `IShader` is abstract and is not registered as a generic loadable asset.

Archive stage names also describe roles. `mesh_compute` selects `ComputeShader` payloads. An explicit archive role selects the lookup key without changing the concrete type's physical stage. Materials continue to author the supported `mesh` and `ps` stage map.

Loading validates the current payload, bounded SPIR-V instruction stream, and exact entry point for the concrete physical stage before publishing the asset's state. A wrong-stage or malformed payload fails without replacing previously loaded entry-point or bytecode storage. Validation reads byte views directly, including unaligned payload offsets, without copying into a temporary word vector. Backend shader-module creation retains its own validation through the selected graphics API. Rendering accesses the admitted common data directly; it adds no per-frame virtual stage dispatch.

Build and cook through the [root launcher](../../launcher/README.md) and [pipeline workflow](../../pipeline/readme.md).

