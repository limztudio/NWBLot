# AVBOIT refraction

Transparent materials with a finite surface IOR above 1.0 participate in camera-visible
refraction (`NwbRefractionIorEligible` in `impl/ecs_render/refraction/ior.adhd`). `RendererSystem::setRefractionEnabled(false)` restores ordinary AVBOIT;
`setRefractionHardwareTracingEnabled(false)` selects the screen-space route without
changing device capability reporting. Both settings default to enabled. `RendererSystem::setRefractionDiagnosticsEnabled(...)` and `tryGetLatestRefractionStatistics()` toggle and read completed per-frame refraction query diagnostics.

The renderer retains one primary refractive instance per pixel. A depth-tested
raster pass captures its normal, IOR, absorption tint, transparent-pass instance
identity, and front-boundary bit (`s_ShaderAvboitRefractionFrontBoundaryBit` in
bit 16 of `foregroundColor.x`, bound to the `RG32_FLOAT` `refraction_instance` attachment via `NwbAvboitPackRefractionIdentity`) after opaque visibility and transparent CSG
intervals are ready. Capture uses the same authored material hook and draw
ordering as the other AVBOIT passes. Its depth attachment is separate from opaque
depth, which the capture shader checks explicitly. Clear glass may have zero
`renderCoverage`: coverage is the AVBOIT opacity parameter, not an optical
transmission mask.

The primary instance is omitted from AVBOIT occupancy, extinction, and color
accumulation. The resolve owns its optical transmission. Other transparent
fragments accumulate into foreground or background attachments according to the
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
attributes, validates the optical entry surface (`refractionIor`, entity identity,
and world position), and retains the primary vertex-attribute slot; exit
candidates then load `attributeBuffer[triangleBase].packedNormal` from typed structured `GpuBuffer<NwbRayTracePackedVertexAttrib>` (decoded via
`NwbRayTraceDecodeVertexNormal`) or CSG cutter geometric normal to evaluate the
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
`RGBA16_FLOAT` primary specular/roughness, `D32` refraction depth, and `RGBA16_FLOAT`
resolved radiance), the eight capture/resolve targets total 54 bytes per pixel in
addition to existing AVBOIT resources. A compute classifier ORs the current
full-resolution capture depth into 8x8 tile activity, compacts active tile indices, and
publishes indirect resolve arguments. Current
capture depth gates the final optical composite: pixels outside captured glass
use ordinary AVBOIT composition without reading resolved radiance. Empty tiles
may retain prior contents; every current captured pixel is queued and rewritten
before composition. This validity contract avoids a full-frame radiance clear.
Each active tile still evaluates full-resolution pixels and retains the optical
entry check. Clear zero-coverage glass and partial edge tiles remain
eligible without a new material pass or reduced-resolution material sampling.

The target generation owns a four-byte entry per possible tile and a 32-byte
indirect argument/counter buffer (`sparse XYZ`, `activeCount`, `dense XYZ`, and a
reserved zero word). A one-group finalizer selects the direct-mapped dense
kernel when every tile is active and the tile width fits the dispatch X limit,
or the compacted sparse kernel (with rows capped at 65,535 workgroups and
explicit tail rejection) otherwise, zeroing the inactive dispatch record. The
graph declares counter clear, classifier and finalizer UAV writes,
shader/indirect reads, and the output dependency. Resizing replaces these
resources with the capture targets. Material pass routing and the existing
reflection candidate compaction remain independent of tile scheduling. Measure
classifier, argument clear, resolve, composition, and shared
acceleration-structure work together when selecting a shipping quality tier.

AVBOIT integration reuses its packed extinction words to find the first active
depth word in each low-resolution XY cell. The mandatory transmittance clear
leaves empty cells and leading slices at neutral one, so integration skips their
exponentials and volume stores. A finite overflow slice remains an independent
activity signal even when packed additions wrapped a word to zero. This adds no
producer atomics, material pass, or persistent mask allocation.

The frame graph declares all capture uploads, emulated mesh generation/raster
boundaries, attachment transitions, trace inputs, and the resolve/composite
dependency. Resizing replaces the complete target generation; disabling refraction
clears captured identity/depth and resolved validity to prevent stale glass.

See [the dedicated smoke test](../tests/smoke/REFRACTION.md) for the automated
off/hardware/screen comparison, Vulkan validation run, and saved image metrics.
