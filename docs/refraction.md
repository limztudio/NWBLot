# AVBOIT refraction

Transparent materials with a finite surface IOR above 1.0 participate in camera-visible
refraction (`NwbRefractionIorEligible` in `impl/ecs_render/refraction/ior.adhd`). `RendererSystem::setRefractionEnabled(false)` disables camera-ray bending;
`setRefractionHardwareTracingEnabled(false)` selects the screen-space route without
changing device capability reporting. Both settings default to enabled. `RendererSystem::setRefractionDiagnosticsEnabled(...)` and `tryGetLatestRefractionStatistics()` toggle and read completed per-frame refraction query diagnostics.

## Capture and identify the primary surface

The renderer retains one primary refractive instance per pixel. A depth-tested
raster pass captures its normal, IOR, absorption tint, and full ECS entity identity
after opaque visibility and transparent CSG intervals are ready.
[`NwbAvboitPackRefractionIdentity`](../impl/ecs_render/avboit/refraction_identity.adhd) writes the low and high 16-bit identity words
as numeric channels of the `RG32_FLOAT` `refraction_instance` attachment.
Bit 16 of the first channel marks a front boundary, and bit 17 marks a
generated CSG cap. Capture uses the same authored material hook and draw
ordering as the other AVBOIT passes. Its depth attachment is separate from opaque
depth, which the capture shader checks explicitly. Clear glass may have zero
`renderCoverage`: coverage is the AVBOIT opacity parameter, not an optical
transmission mask.

The capture shader converts the integer chunks to numeric `f32` values. The reader converts them back with `cast<u32>` and masks off the flags. For example, the front boundary of entity `0x1234ABCD` stores `109517` in the first channel (`0xABCD + 0x10000`) and `4660` in the second (`0x1234`). Both integers fit exactly. The [buffer layout guide](gpu_payload_packing.md#read-a-packed-word-or-convert-a-number) contrasts this encoding with a raw child index.

## Separate foreground and background

AVBOIT skips the primary instance in both the occupancy/extinction prepass
and the color accumulation pass. The resolve owns its optical transmission.
Other transparent fragments accumulate into foreground or background attachments according to the
captured primary depth. Background color retains the existing approximate AVBOIT
volume weights; the resolve removes the foreground transmittance before sampling
it, and the final composite applies that transmittance once. This keeps foreground
particles and panels at their camera pixels.

The [resolve graph](../impl/ecs_render/refraction/rt_refraction_targets_and_tasks.adhd) declares an opaque reflection read only when the reflection graph supplies a valid resource. A compact glass-only frame can have a captured surface and a glass reflection without an opaque reflection image. Check the declared graph inputs before interpreting a missing opaque pass.

## Trace the entry and exit

On ray-query hardware, the resolve shares the existing scene TLAS, material
context, and retained geometry. It associates the raster entry with a TLAS
instance, finds the volume exit, and traces the transmitted background. When the
scene has one isolated, static, unclipped refractor, it can certify a raster entry.
The shader also checks front-boundary status, entity identity, bounds and the entry
tolerance before starting exit traversal directly from the captured depth.
An uncertified entry issues a nearest-hit query in the entry distance window and
requires a front-facing, nonopaque hit on the captured entity. Ordinary variants use
the instance's refractive flag. The diagnostic variant tests the reconstructed surface IOR.
Exit candidates reconstruct the normal from barycentrically interpolated
`NwbRayTracePackedVertexAttrib.packedNormal` data or the CSG cutter geometry.
The route determines whether the vertex-attribute handle is carried from entry or
reloaded for the exit. The usual path issues two nearest-hit queries for a
certified single refractor or three when entry tracing is required; the bounded
loop permits at most six or seven respectively, including two internal
reflections and two additional ordinary transparent background layers. Residual
total internal reflection at this cap terminates with opaque black. Hard-edged
glass can therefore show dark facets: the refraction resolve has no internal
reflected-radiance contribution to recover that energy. Absorption uses the
traveled distance inside the primary volume, with Fresnel transmission at entry
and exit. Background hits on opaque instances validate opaque or AVBOIT
screen-color reuse directly from hit distance and instance flags before reading
primitive, barycentric, or `worldToObject` intersection attributes; non-opaque
instances and uncached opaque hits reconstruct the surface once and call
`NwbRefractionHardwareShadeSurfaceHit` only when simplified direct diffuse lighting is
needed. This is not the full camera material shader.

## Resolve on the screen

The independent screen shader has no ray-query capability. It performs at most
24 depth-march steps, with a straight-through fallback when it cannot establish a
usable screen hit. Without a geometric exit it uses a documented unit-thickness
sheet approximation for absorption. Hardware preparation failure selects this
already prepared pipeline while retaining a conservative declared resource set.
Hardware ray-query refraction also traces CSG primaries when `hasCsg` is set by
selecting the `NWB_RT_CSG_ENABLED` shader variant (`impl/ecs_render/refraction/rt_refraction.adhd`,
`NwbRayTraceClosestGeometryHit`); the screen-space fallback applies when hardware
tracing is unavailable/disabled or entry/exit association misses.

The refraction pass does not implement a reflected radiance lobe, dispersion,
rough-transmission sampling or denoising, arbitrary nested refractive media, or
exact transmission through an unlimited stack of transparent objects. Fresnel
energy allocated to reflection is therefore absent from the displayed result.
Displaced screen-space AVBOIT reuse requires matching primary identity; outside
that region only opaque background reuse or explicitly traced layers are used.
These are deliberate quality limits, not additional bounces hidden behind an
unbounded loop.

## Size the images and queues

Capture and resolve use full resolution for sharp glass. On default hardware formats
(`RGBA16_FLOAT` foreground color, `R16_FLOAT` foreground extinction, `RGBA16_FLOAT`
normal/IOR, `RGBA8_UNORM` tint/coverage, `RG32_FLOAT` instance identity,
`D32` refraction depth, and `RGBA16_FLOAT` resolved radiance), the seven
capture/resolve targets total 42 bytes per pixel in
addition to existing AVBOIT resources. The capture depth gates the final
composite. Empty pixels may retain old data because composition reads
resolved radiance only at current glass pixels. Clear zero-coverage glass
and partial edge tiles remain eligible.

At 1920 × 1080 the default target set consumes 87,091,200 bytes, about 83.1 MiB before allocation padding. This estimate excludes dispatch arguments, compacted indices and continuation storage. The [target builder](../impl/ecs_render/refraction/rt_refraction_targets_and_tasks.adhd) selects the image formats.

### Classify pixels or tiles

The split hardware CSG path compacts captured pixels at full resolution.
If the reflection compaction pass supplies a compatible refraction list, the resolve
reuses it. Otherwise refraction schedules its own argument initialization and
classification. The resolve task records fast tracing, the fast total-internal-reflection
continuation, analytic intersections, streaming intersections, deferred
tracing, and a finish pass for direct lighting and screen fallback.
Barriers order the writes and indirect reads. The stages share the entry
association, bounce limits, and background-layer limits. Compare the
nested GPU timing scopes separately from the overall resolve time.

Other paths operate on 8×8 tiles and use a one-group finalizer to select the
dense or sparse dispatch. If hardware preparation fails with a CSG pixel list,
the screen route can rebuild the tile list before resolving. The list allocates four bytes per pixel
of the padded tile extent so it can also hold individual CSG pixels.
The 32-byte argument buffer holds the sparse and dense dispatch records.
CSG work uses additional stream and deferred argument buffers and space
for [53 words per padded pixel](../impl/ecs_render/refraction/push_constants.adhd) for continuation and shading records, including
the fast total-internal-reflection continuation.
Frame preparation allocates the CSG queues when the split hardware path first
needs them. The queues stay with that capture-target generation across
visibility changes and are retired when resizing replaces the targets.

The 53 words comprise 16 words of stream state, 13 for shading, nine for fallback, one deferred pixel index and 14 for total internal reflection. These sections use the padded pixel capacity. Queue occupancy only tells you how many entries are active.

## Integrate and composite

AVBOIT integration walks active slices from the coverage mask for each
low-resolution XY cell in the dispatch and skips zero packed extinction bytes.
A full extinction reset clears transmittance to one. During reuse, integration
tracks each cell's first written slice and restores previously written slices
that become empty or precede the new active range to one. Integration clears
the packed words and overflow entries it consumes.
A finite overflow slice independently saturates the remaining depth, even
when packed additions wrap a word to zero.

The frame graph declares all capture uploads, emulated mesh generation/raster
boundaries, attachment transitions, trace inputs, and the resolve/composite
dependency. Resizing replaces the complete target generation. Without optical
capture consumers the graph clears inactive refraction results. If reflections
still need optical capture while camera refraction is disabled, screen composition
keeps the background at its original pixel and applies glass attenuation.

See [the dedicated smoke test](../tests/smoke/REFRACTION.md) for the automated
off/hardware/screen comparison, Vulkan validation run, and saved image metrics.
