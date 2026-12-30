# Shared ray-hit lighting

`surface_hit.adhd` owns nearest geometric hit traversal (`NwbRayTraceClosestOrdinaryGeometryHit`, `NwbRayTraceClosestGeometryHit`, and `NwbRayTraceClosestSurfaceHit`), first obtaining a fast hit or miss when `NWB_RT_CSG_ENABLED` is set. The fast route can query all geometry when the CSG context admits it. It resolves uncertified cases through `NwbRayTraceCsgFallbackFromFastHit` and the helpers in `csg_surface_hit.adhd`, and includes `surface_reconstruct.adhd`, which owns `NwbRayTraceGeometryHit`, `NwbRayTraceSurfaceHit`, `NwbRayTraceTransformSurfaceNormal`, `NwbRayTraceReconstructSurfaceHit`, and `NwbRayTraceReconstructValidatedSurfaceHit`. Together they complete a force-opaque ray query, compute the ray-hit world position (`origin + direction * distance`) and interpolate triangle normals and UVs (using the cutter geometric normal and zero UV on CSG cutter hits), and evaluate the cook-generated material surface hook, taking the material-context and mesh heap slots explicitly. `surface_lighting.adhd` evaluates the hit with the material's actual BXDF ID and an explicit direction from the hit toward the observer.

## Prepare a material context

The caller prepares its frozen material context before dispatching ray-hit helpers:

1. Include `impl/ecs_render/raytrace/material_context_slots_types.adhd` (which declares `NwbRayTraceMaterialContextSlots` with typed descriptor handles) and construct `DeferredBindlessResourceSlots` from retained scene/shading resources (for example `NwbReflectionResources(frameParameters)`).
2. Include `impl/ecs_render/mesh/bindless_heap_mesh.adhd` (which defines `NwbHeapMeshPositions` and includes `material_typed_bindings.adhd` and `bindless_heap_mesh_view.adhd` for `NwbHeapMeshViewBuffer`).
3. Include `impl/ecs_render/raytrace/surface_lighting.adhd` (which pulls in `surface_hit.adhd`, `impl/ecs_render/deferred/bxdf_surface.adhd`, `impl/ecs_render/scene/lighting.adhd`, and `impl/ecs_render/deferred/bxdf_dispatch.adhd`; shader cooking supplies interface dispatch tables for `INwbMaterialSurfaceProvider` in `impl/ecs_render/material/surface_dispatch.adhd` and `INwbDeferredBxdf` in `impl/ecs_render/deferred/bxdf_dispatch.adhd`).
4. Trace with `NwbRayTraceClosestSurfaceHit(tlas, instanceMaterialHeapSlot, instanceHeapSlot, materialTypedHeapSlot, viewHeapSlot, csgContextSlot, origin, direction, minDistance, maxDistance)`. With `NWB_RT_CSG_ENABLED`, reject hits where `hit.failure != 0u` before evaluating an accepted hit with `NwbRayTraceSurfaceRadiance(resources, hit, -direction)`.

The CPU ray-tracing domain supplies `RayTracingSceneGraphResources` via `RendererRayTracingSystem::snapshotSceneGraphResources()const` (`impl/ecs_render/raytrace/raytracing_system.adhd`) after `prepareSceneQueryResources()`. Its handles and descriptor selectors are immutable during graph recording. Graph declarations must also retain and declare the frozen trace-geometry and material sampled-texture bundles, plus the view and light buffers selected by the caller. Snapshot validity permits scheduling; a hardware dispatch additionally requires the shared scene-preparation task to have succeeded. Effects own their fallback policy.

## Reconstruct a hit before shading

A hit test can finish without evaluating the material. [Software CSG traversal](../csg/ray_streaming_sw.adhd) uses the [typed pointer view](../bvh/triangle_geometry.adhd) to fetch a triangle's index triplet and positions. The [shared BVH reader](../bvh/bvh_common.adhd) preserves both child words when it loads the bounds as vectors. Keep an invalid traversal result separate from a valid miss.

Follow [surface reconstruction](surface_reconstruct.adhd) for geometry and material inputs. Follow [surface lighting](surface_lighting.adhd) for the observer direction and the deferred BXDF call. A wrong triangle or an invalid instance belongs to the first check. A correct hit with a highlight that follows the camera instead of the ray belongs to the second.

Authored BXDFs consume `NwbBxdfSurface.viewVector`; they must not reconstruct that direction from the primary camera. They return linear radiance, which deferred, AVBOIT, and ray-hit harnesses require. The ray-hit harness dispatches the actual material BXDF rather than substituting a fixed engine BRDF. It disables screen-space shadow and caustic sampling and passes a negative pixel coordinate, since those primary-camera textures do not describe a general secondary hit. Indirect light uses the hemispheric fallback. Secondary shadow, GI and recursive reflection rays are outside this harness.

Reconstruction follows the RT attribute contract: normals and UVs are available; material surface inputs receive neutral color and tangent defaults. Materials depending on richer vertex attributes, raster derivatives, or raster-only instance semantics require a richer ray surface contract before they can match raster shading. Force-opaque traversal returns geometry regardless of coverage; the calling effect decides how to handle transparent or refractive hits.

## Linear transport and display output

Deferred lighting, AVBOIT, refraction and reflection exchange nonnegative linear scene radiance in floating-point targets. The final presentation shader applies exposure and then the selected display transform. `PresentationSettings` defaults to SDR Reinhard with exposure `1` and shoulder `0.65`; `LinearClamp` supports projects that want untonemapped SDR output. HDR10 applies reference-white, mastering-peak, and PQ mapping with the same exposure input and no additional SDR curve.

Materials author `INwbDeferredBxdf` outputs directly in linear radiance so the final presentation shader applies display tone mapping consistently across opaque Lambert, toon, unlit, transparency, and reflection composition without double tone mapping.

For a project example, [Testbed's Lambert implementation](../../../CoolStuff/Testbed/shaders/lambert_bxdf.adhd) consumes the shared surface. [Camera refraction](../../../docs/refraction.md#trace-the-entry-and-exit) can reuse screen color or evaluate a simpler transmitted background. Check which path supplied the pixel before comparing it with the full BXDF.
