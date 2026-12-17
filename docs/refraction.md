# AVBOIT refraction

Transparent materials with a finite surface IOR above 1.0 participate in camera-visible
refraction (`NwbRefractionIorEligible` in `impl/ecs_render/refraction/ior.adhd`). `RendererSystem::setRefractionEnabled(false)` restores ordinary AVBOIT;
`setRefractionHardwareTracingEnabled(false)` selects the screen-space route without
changing device capability reporting. Both settings default to enabled. `RendererSystem::setRefractionDiagnosticsEnabled(...)` and `tryGetLatestRefractionStatistics()` toggle and read completed per-frame refraction query diagnostics.

The renderer retains one primary refractive instance per pixel. A depth-tested
raster pass captures its normal, IOR, absorption tint, and full ECS entity identity
after opaque visibility and transparent CSG intervals are ready.
`NwbAvboitPackRefractionIdentity` writes the low and high 16-bit identity words
as numeric channels of the `RG32_FLOAT` `refraction_instance` attachment.
Bit 16 of the first channel marks a front boundary, and bit 17 marks a
generated CSG cap. Capture uses the same authored material hook and draw
ordering as the other AVBOIT passes. Its depth attachment is separate from opaque
depth, which the capture shader checks explicitly. Clear glass may have zero
`renderCoverage`: coverage is the AVBOIT opacity parameter, not an optical
transmission mask.

AVBOIT skips the primary instance in both the occupancy/extinction prepass
and the color accumulation pass. The resolve owns its optical transmission.
Other transparent fragments accumulate into foreground or background attachments according to the
captured primary depth. Background color retains the existing approximate AVBOIT
volume weights; the resolve removes the foreground transmittance before sampling
it, and the final composite applies that transmittance once. This keeps foreground
particles and panels at their camera pixels.

On ray-query hardware, the resolve shares the existing scene TLAS, material
context, and retained geometry. It associates the raster entry with a TLAS
instance, finds the volume exit, and traces the transmitted background. When the
scene contains a single unclipped non-CSG refractive instance
(`s_ShaderRtInstanceMaterialFlagRefractionEntryCertified`) and the captured pixel is a
front boundary, the resolve reconstructs the exact camera entry position from
captured depth and starts exit traversal directly without an entry ray query.
Uncertified, back-facing, or CSG-clipped entries issue a nearest-hit entry query
that rejects opaque instances from material flags before fetching intersection
attributes, validates the optical entry surface (within the entry ray-distance window, front-facing boundary, non-opaque flags, entity identity, and `refractionIor`), and retains the primary vertex-attribute slot; exit
candidates then load `attributeBuffer[triangleBase + 0..2].packedNormal` from typed structured `GpuBuffer<NwbRayTracePackedVertexAttrib>` (decoded via
`NwbRayTraceDecodeVertexNormal` and barycentrically interpolated) or CSG cutter geometric normal to evaluate the
world-space exit position and surface normal without reloading instance material
records, UV attributes, or material surface dispatch. The usual path issues two nearest-hit queries for a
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

Capture and resolve use full resolution for sharp glass. On default hardware formats
(`RGBA16_FLOAT` foreground color, `R16_FLOAT` foreground extinction, `RGBA16_FLOAT`
normal/IOR, `RGBA16_FLOAT` tint/coverage, `RG32_FLOAT` instance identity,
`D32` refraction depth, and `RGBA16_FLOAT` resolved radiance), the seven
capture/resolve targets total 46 bytes per pixel in
addition to existing AVBOIT resources. The capture depth gates the final
composite. Empty pixels may retain old data because composition reads
resolved radiance only at current glass pixels. Clear zero-coverage glass
and partial edge tiles remain eligible.

The split hardware CSG path compacts captured pixels at full resolution.
Separate graph tasks reset indirect arguments and classify captured pixels.
The resolve task records fast tracing, the fast total-internal-reflection
continuation, analytic intersections, streaming intersections, deferred
tracing, and a finish pass for direct lighting and screen fallback.
Barriers order the writes and indirect reads. The stages share the entry
association, bounce limits, and background-layer limits. Compare the
nested GPU timing scopes separately from the overall resolve time.

Other paths classify 8×8 tiles and use a one-group finalizer to select
the dense or sparse dispatch. Failed hardware preparation uses the tile
classifier and screen resolve. The list allocates four bytes per pixel
of the padded tile extent so it can also hold individual CSG pixels.
The 32-byte argument buffer holds the sparse and dense dispatch records.
CSG work uses additional stream and deferred argument buffers and space
for 53 words per padded pixel for continuation and shading records, including
the fast total-internal-reflection continuation.
Resizing replaces the queues along with the capture targets.

AVBOIT integration walks active slices from the coverage mask for each
low-resolution XY cell and skips zero packed extinction bytes. The
transmittance clear leaves empty cells and leading slices at neutral one.
Integration clears the packed words and overflow entries it consumes.
A finite overflow slice independently saturates the remaining depth, even
when packed additions wrap a word to zero.

The frame graph declares all capture uploads, emulated mesh generation/raster
boundaries, attachment transitions, trace inputs, and the resolve/composite
dependency. Resizing replaces the complete target generation; disabling refraction
clears captured identity/depth and resolved validity to prevent stale glass.

See [the dedicated smoke test](../tests/smoke/REFRACTION.md) for the automated
off/hardware/screen comparison, Vulkan validation run, and saved image metrics.
