# Particle programs

In Testbed, press **H** or select **Spawn → Smoke** to place a continuous plume on the static surface at the center of the view. If the aim ray misses or hits a moving object, Testbed looks for ground ahead and to the right of the camera. Press **H** again to stop emission. Existing puffs finish their lifetimes. A new placement leaves earlier puffs in world space. In the default view, look just to the right of the character. Smoke rises under the [bobbing cube](../CoolStuff/Testbed/assets/entities/floating_marker.nwb) and spreads around it. The cube's kinematic collider follows its transform and accepts the smoke query category (bit 1). The default physics category (bit 0) passes through it.

Press **G** or select **Spawn → Blast** to see the [project programs](../CoolStuff/Testbed/subsystems/testbed_particles.adhd) combine sparks, volumetric smoke, glowing trails and spinning mesh debris at the blast center. A single `CameraShake` accompanies the spark burst. Ground crossings can emit smaller impulses. The project also emits `DebrisImpact` when a swept fragment hits a collider. Its camera system attenuates those impulses by distance, chooses the strongest signal and restores the original pose before the next camera update. Press **R** to reset the scene.

Write a program in ADHD and add its file to the project target with `nwb_target_adhd_sources`. Link `nwb_subsystem_particles` with the project's other subsystem targets for automatic execution, `nwb_ecs_particles` for a directly managed world or `nwb_particles` for standalone kernels. A concrete program declaration gives the [ADHD compiler](adhd_language_design.md) the types needed for both the CPU runner and the [shader cooker](../impl/assets_shader/README.md).

## Emit a project event

This program emits a shake when a spark crosses the plane `y = 0`. The project owns the program, velocity state and message type.

```cpp
#include <impl/particles/simulation.adhd>

class CameraShake{
    public f32 strength = 0.0f;
    public f32 seconds = 0.0f;
}

class SparkState{
    public f32x4 velocity = f32x4(0.0f);
}

class Spark : IParticleProgram<SparkState, CameraShake>{
    public void spawn(mut Particle p, mut SparkState state, const ParticleSpawn birth)const override{
        state.velocity = f32x4(VectorSingle(birth.direction) * birth.speed);
    }

    public void update(mut Particle p, mut SparkState state, const f32 dt, mut ParticleEvents<CameraShake> events)const override{
        const f32 previousY = p.position.y;
        const VectorSingle velocity = VectorSingle(state.velocity) - VectorSingle(0.0f, 9.81f * dt, 0.0f, 0.0f);
        state.velocity = f32x4(velocity);
        p.position = f32x3u(VectorSingle(p.position, 1.0f) + velocity * dt);
        if(previousY > 0.0f && p.position.y <= 0.0f){
            CameraShake shake;
            shake.strength = 0.25f;
            shake.seconds = 0.12f;
            events.emit(shake);
        }
    }
}

NWB_PARTICLE_PROGRAM(Spark, SparkState, CameraShake)
```

For motion alone, implement `IParticleProgram<State, NoParticleEvent>` and declare `NWB_PARTICLE_MOTION(Program, State)`. This removes both event buffers from the kernel. Define each specialization once in the file that owns the project program. Each declaration produces an ordinary kernel and a trail kernel. The runtime selects the variant from the program's current rendering settings.

## Run emitters in a world

Include `impl/ecs_particles/system.adhd` in your project initialization code. Add `"particles"` to the scene's subsystem list and to the dependencies of the project subsystem that registers the programs. The [particle subsystem](../impl/subsystems/particles.adhd) installs [ParticleSystem](../impl/ecs_particles/system.adhd) once per world. During project initialization, register each program under a unique name. The name identifies the compiled program in that world. Use `registerMotion<State, Program>` for the motion-only form.

```cpp
const Optional<mut ParticleSystem> installed = world.borrowSystem<ParticleSystem>();
if(!installed.has_value())
    return false;
mut ParticleSystem particles = installed.value();
const Name sparks = "project/sparks";
if(!particles.registerProgram<SparkState, CameraShake, Spark>(sparks))
    return false;
Entity entity = world.createEntity();
const ComponentInstanceId instance = entity.addComponentWithId<ParticleEmitterComponent>();
const Optional<mut ParticleEmitterComponent> settings = entity.borrowComponentById<ParticleEmitterComponent>(instance);
if(!settings.has_value())
    return false;
settings.value().program = sparks;
settings.value().capacity = 10000u;
settings.value().speed = 4.0f;
settings.value().coneAngle = 0.55f;
const ParticleEmitterHandle emitter(entity.id(), instance);
CameraShake shake;
shake.strength = 0.8f;
shake.seconds = 0.18f;
return particles.burst(emitter, 10000u, shake);
```

Keep the handle across component additions and removals. A stale entity or component generation fails admission. Queue bursts from the world owner or declare write access to `ParticleEmitterComponent` in a producing system. Requests queued after the particle update are processed on the next positive tick.

- Use `particles.trigger(emitter, shake)` or `particles.triggerAt(emitter, worldPosition, shake)` to play the emitter's preset. The count comes from `burstCount` at queue time. Use `burst` or `burstAt` to supply a count directly. All four calls accept an optional message.
- A successful call queues a request. The system admits queued bursts in request order, followed by the startup burst and continuous emission at `rate` particles per second. It retains fractional credit. Capacity includes particles on their last update. The optional message posts once when at least one birth succeeds. It is independent of the program's per-particle output.
- Use `particles.burstAt(emitter, count, worldPosition, shake)` to capture an independent world position per request. Several bursts can share an emitter in one tick without moving its transform. Ordinary bursts, startup bursts and rate emission sample the transform on the admission tick.
- Set `burstOnStart` to play once on the first positive tick with valid, enabled settings and a registered program. Pausing and resuming leaves the startup state unchanged. A full emitter rejects excess births without retrying them. Changing programs or resetting the emitter rearms startup.
- `cancelBursts(emitter)` drops queued requests and leaves startup and continuous emission alone. `resetEmitter(emitter)` also clears live cohorts, fractional credit and the next spawn ID. Settings and already committed messages survive. The next positive step rebuilds the snapshot.
- An emitter takes its world position and rotation from the entity's transform when present. Set `coneAngle` in radians from 0 to π, `lifetime` in seconds, and `speed` in world units per second. Disabling emission lets existing particles finish. Changing the program clears its old particles and cancels requests for the previous program.
- [The system](../impl/ecs_particles/system_update.adhd) batches emitters sharing a program. A burst with a message keeps its own admission decision. Particles born together on one emitter share a lifetime record even when their origins differ. Adjacent updates with matching lifetimes, contiguous state, and the same retirement behavior can share a dispatch record across emitters. Each particle keeps its own age, ID, and state. Each program has a budget of 65,535 groups of 64 invocations per tick. The system reserves work for existing particles, including those on their last update. When requests would exceed the limit, the system rechecks reservations once to release slots from removed, reset or reassigned emitters. `statistics()` reports excess births and duplicate emissions. `copyParticles` takes an explicit snapshot in current batch order.
- [World messages](../core/ecs/message_bus.h) become readable on the tick after admission or simulation, even when the emitting particle has expired. Each consumer reads the same buffer. A camera system can combine simultaneous impulses once per tick.

```cpp
f32 strength = 0.0f;
world.consumeMessages<CameraShake>(lambda[mut strength](const CameraShake shake) -> void{
    strength = Max(strength, shake.strength);
});
```

## Respond to movement and retire particles early

Use `registerInteractive<State, Event, Program, Response>(name)` when an effect needs a per-particle decision after motion. The same ADHD `spawn` and `update` functions run first. A response sees the actual segment from the position after spawn to the proposed end, the time used by the update, and the contact returned by an optional scene query.

```cpp
class RetireOnLanding : IParticleResponse<SparkState, CameraShake>{
    public ParticleAction afterStep(const ParticleTravel path, const ParticleContact contact, mut Particle p, mut SparkState state, mut ParticleEvents<CameraShake> events)const override{
        if(path.start.y > 0.0f && path.end.y <= 0.0f)
            return ParticleAction::Retire;
        return ParticleAction::Keep;
    }
}
```

Register this response under its own program name. For example, `particles.registerInteractive<SparkState, CameraShake, Spark, RetireOnLanding>("project/landing_sparks")` retires the spark on the same crossing that emits the shake above. For silent effects use `NoParticleEvent` as the event type.

[Interactive programs](../impl/ecs_particles/interaction.adhd) stay on the host so they can query the world and reclaim capacity before the next tick. When a program has at least 2,048 particles to advance, CPU workers share the work across all of its emitters and birth groups. Responses run in particle order and can change position, custom state and events. The first emission from either callback wins. Natural expiration always retires the particle even when the response returns `Keep`. Both early and natural retirement preserve the final event.

An optional `UniquePtr<IParticleQuery>` passed by mutable reference to registration supplies a query implementation. Its `trace` method receives every segment in one batch. Write hits at the corresponding indices. Missing hits default to `hit == false`. Returning false rejects the step and its burst attachments. The system owns the query after successful registration.

### Query scene colliders

Link `nwb_particle_physics` and include [the physics adapter](../impl/ecs_particles/physics.adhd). Install `PhysicsSystem` and `ParticleSystem` in the same world. A project registers the response with `RegisterPhysicsParticles<SparkState, CameraShake, Spark, ImpactResponse>(name, settings, world)`. Use a separate registration name when sharing a program with a visual-only effect.

```cpp
class ImpactResponse : IParticleResponse<SparkState, CameraShake>{
    public ParticleAction afterStep(const ParticleTravel path, const ParticleContact contact, mut Particle p, mut SparkState state, mut ParticleEvents<CameraShake> events)const override{
        if(!contact.hit)
            return ParticleAction::Keep;
        CameraShake shake;
        shake.strength = 0.12f;
        shake.seconds = 0.08f;
        events.emit(shake);
        return ParticleAction::Retire;
    }
}
```

`ParticleCollisionSettings.radius` defaults to zero for a point ray. A positive radius sweeps a sphere in world units. The adapter tests the full movement segment, skips stationary particles and reports the closest hit. Sweeps in a batch share one sphere. The adapter uses conservative bounds to skip paths that cannot reach a collider. Rays and sphere sweeps share a list of up to eight colliders when their expanded bounds are disjoint. Each cast still returns its nearest hit. Overlapping bounds, larger sets of colliders and world filter callbacks use the full physics query. It supports `filter`, `ignoreBodyId`, `ignoreShapeId`, `hitSensors` and `useCustomFilter`. Invalid radii, invalid layers and missing systems fail registration.

A hit includes the contact point, unit normal, fraction along the movement and the entity ID when available. Use `contact.center(path)` to recover the center of the moving particle at impact. A sphere's surface contact point can be a full radius away. For a bounce, move the particle to that center and change its velocity in the custom state. The response owns restitution and any remaining motion. The query does not apply forces to rigid bodies. Check `world.alive` before acting on a stored entity ID in a later tick.

For sliding, `SlideParticleVelocity(velocity, normal)` removes only the component pointing into the surface. [Testbed smoke](../CoolStuff/Testbed/subsystems/testbed_particles.adhd) sweeps a 0.05-unit sphere, leaves a small separation at contact and converts some incoming motion into lateral spread. The next update projects buoyancy along the surface so the puff can escape at the edge of an overhang. The expanding visible cloud and the collision probe have independent radii. The [continuous smoke prefab](../CoolStuff/Testbed/assets/prefabs/smoke.nwb) configures the emission rate, initial count, speed, spread and lifetime. It shares collision behavior with the blast but does not send camera impulses.

Run `python -m launcher run nwb_particle_physics_tests --config dbg` for [batch ordering, sensor filters, terminal hits and bounce checks](../tests/unit/particles/physics/cases.adhd).

## Configure an emitter in a scene or prefab

Link `nwb_assets_particles` with the other asset registrations using `nwb_target_link_libraries_whole_archive`. Add a `particle_emitter_component` to an entity or prefab. More than one emitter may share the same entity. The [Testbed prefab](../CoolStuff/Testbed/assets/prefabs/explosion.nwb) groups four emitters on one entity. The [scene](../CoolStuff/Testbed/assets/scenes/main.nwb) supplies a cooked cube for the debris. Testbed triggers each preset from the Blast action. This standalone example plays its sparks on instantiation.

```cpp
prefab asset;

transform_component transform;

particle_emitter_component sparks;
sparks.program = "testbed/explosion_sparks";
sparks.capacity = 16384;
sparks.burst_count = 4096;
sparks.burst_on_start = 1;
sparks.speed = 8.0;
sparks.cone_angle = 2.4;
sparks.lifetime = 1.4;
sparks.seed = 1357;

asset.components = [transform, sparks];
```

| Field | Default | Meaning |
| --- | --- | --- |
| `program` | Required | Project registration name. The cooker rejects empty or padded text. Register it before the first simulation tick. |
| `enabled` | true | Allow new births. |
| `capacity` | 1024 | Positive integer limiting concurrent particles in this emitter. |
| `burst_count` | 1 | Positive 32-bit unsigned count for `trigger`, `triggerAt` and the startup burst. |
| `burst_on_start` | false | Request the preset automatically on the first enabled step. |
| `seed` | 0 | Unsigned 32-bit seed. |
| `rate` | 0 | Continuous births per second. A rate of zero allows explicit bursts. |
| `lifetime` | 1 | Positive duration in seconds, captured at birth. |
| `speed` | 1 | Nonnegative speed supplied to `spawn`. |
| `cone_angle` | 0 | Half-angle in radians, from 0 to π about local +Y. |

The [component codec](../impl/assets_particles/runtime.adhd) stores only these settings. Instantiating a prefab starts a new clock with empty queues. Use `entity.componentInstanceIdAt<ParticleEmitterComponent>(cast<usize>(0u))` to select its first emitter and pair that ID with the entity ID.

## Automatic execution and event timing

The system visits active programs in registration order, including a program's last step with events. Idle programs rejoin the list on demand. On each prepared step the scheduler checks the dispatch thresholds once per active program.

The [batch drivers](../impl/particles/batch.adhd) use the same ADHD spawn and update functions on both processors. On the CPU, each worker locates its first group once and walks the following groups in order. A single contiguous group can update particles and state in place when all slots survive unchanged. Each worker also shifts trail points in place if they are packed by particle and the trail length stays the same. Births, compaction and interactive responses use separate output buffers. Trail length and layout changes use a separate history buffer.

The CPU keeps fewer than 2,048 particles on one thread. From that minimum upward, ordinary updates can use workers at 10,240 particles. Rewriting or shifting history also qualifies at 40,960 surviving points. Updating a single row of a circular trail uses the particle count alone. Straight births can also use workers at 4,096 particles. Cone births, interactive programs and batches containing several groups qualify at 2,048. The thresholds below determine when a fresh batch can enter `GpuDispatchAuto`.

| Work in one program | Updates | Surviving sprites with a draw consumer |
| --- | ---: | ---: |
| Motion only | 48,000 | 6,144 |
| Direct readback with events up to 8 bytes and no live CPU particles | 56,000 | 8,192 |
| Other event programs | 64,000 | 8,192 |

Reaching either threshold makes a fresh batch eligible for automatic dispatch. Batches with live CPU particles use the higher event threshold to account for uploading their state and trails. For a batch that starts or keeps circular rows, the scheduler adds one update per seven surviving trails. If it must shift or rebuild history it adds one update per five surviving trail points. Each four surviving points add one sprite to the draw estimate. For example, 3,072 motion particles with four segments each reach the draw threshold. Expiring particles still update but contribute no trail points.

The subsystem detects the renderer. In a manually managed world, collecting draw streams signals demand for the next positive step. A custom renderer can call `expectDraw()` before a tick to include the first frame. These signals let the system account for the cost of uploading CPU sprites. A burst attachment alone adds no readback cost.

A fresh host batch uses the ADHD dispatch cost model to check the device profile against the input data and any event readback before allocating device buffers. If the profile selects the CPU, the same host range loop handles the step. Automatic dispatch still checks device features, invocation count, staged data, ownership and pending dependencies. CPU decisions complete inline without a graph submission. A batch with newer state on the GPU stays there across nonempty steps. There is no backend setting on the emitter.

When several programs qualify, the system can submit them together. Two programs can share a graph if each has at most 16,384 updates. With three or more, the limit is 32,768 updates per program. Larger workloads use independent submissions so the GPU can start while the CPU records later programs. Each program retains its own buffers, timestamps and event order. If a shared submission fails, its GPU batches are discarded together, including their uncommitted burst messages. Successful CPU work still publishes.

[Device buffers](../impl/particles/gpu.adhd) alternate between input and compacted output. A write-only destination can change size without copying its old contents back. Before rewriting an entire trail buffer, the batch calls `discardContents()` to cancel any upload of old data. This operation rejects pending graph access. The next write must initialize every live point before a reader uses the buffer. GPU output buffers without a CPU copy defer allocating it until a host operation needs the data. The overlap check uses the GPU span and any CPU storage that already exists. For an event-producing program the graph returns the typed payloads and counts. Integrated Vulkan GPUs can write directly into CPU-readable buffers. Other GPUs use a separate staging copy, as does the integrated path if it cannot allocate mapped storage. The step kernel always writes the count for each slot. For payloads larger than 16 bytes it skips the payload store for empty slots. Only occupied slots contain valid messages. Logical readback is `work × (sizeof(event) + 4)` bytes even for sparse events. Motion-only programs skip readback.

The CPU publishes events in particle order from host counts or completed GPU readback. It checks 64 counts at a time, skips empty blocks and passes a contiguous prefix of messages directly to the ECS queue. When the occupied slots have gaps, a bit mask selects the remaining payloads for compaction in the batch’s host storage. Repeated emissions still contribute to the excess count. The graph reuses compatible GPU and staging allocations until the batch goes idle or detaches. A change of destination or active length always creates a fresh binding. Calling `copyParticles` on a GPU batch synchronizes the particle data for inspection and resolves pending events into host storage for the next publication.

The subsystem resolves outstanding event work before [the world swaps its message buffers](../core/ecs/world.cpp). This can wait for the submitted graph if the device runs late. A burst attachment is committed once the batch succeeds. Attachment messages precede step events. The system compacts occupied slots in order and calls `World.postMessages` once per nonempty program. The [message bus](../core/ecs/message_bus.h) copies the range into world storage before returning, keeps it contiguous among other posts and makes it available to each consumer after the swap. A rejected submission discards the batch and its attachments. Removing an emitter cancels queued requests while committed value events survive. Clearing the world discards all pending messages.

A headless caller can install `world.addSystem<ParticleSystem>(world)` and use `world.tick(delta)` directly. If managing graphics outside the subsystem, supply a configured kernel cache to `attachGraphics`, call `prepareTick()` before every `world.tick`, then `detachGraphics()` before destroying the cache or device. Detaching preserves live particles, custom state and trail history on the host. Transfers between the CPU batch and GPU buffers reuse the existing host vectors when they belong to the same allocation arena. Without the pre-tick hook the system returns to CPU execution.

## Measuring a step

`ParticleSystem.statistics()` exposes the CPU and GPU work counts, admitted and rejected births, early retirements, contacts, event counts, excess writes, failed batches, logical simulation transfer bytes and completion wait time. After attaching graphics, enable `setGpuTimingEnabled(true)` to collect device timestamps. Read the previous step after `prepareTick()` and before the next world tick. `timedGpuBatches` counts valid samples contributing to `gpuNs`. Timing also resolves motion-only batches at the pre-tick boundary. Leave it disabled for ordinary playback.

The [particle benchmark](../tests/performance/particles/README.md) compares the automatic path with the CPU runner and produces per-workload CSV data.

## Rendering

The [particle renderer](../impl/ecs_particles/render/feature.adhd) registers with `RendererSystem` while particles are alive. It draws each instanced billboard as a four-vertex triangle strip after compositing, with opaque depth testing and no depth writes. Destination alpha is preserved.

A custom renderer can call `particles.collectDrawStreams(streams)` for all active streams in registration order. Pass `ParticleDrawLayer::Smoke` as the second argument for volumes or `ParticleDrawLayer::Geometry` for billboards, meshes, and trails. Each call replaces the contents of `streams`. The renderer releases its stream references after declaring the passes and reuses the empty lists on the next frame.

Additive blending is the default. Call `particles.setBillboardBlend(program, ParticleBlend::Alpha)` to use source-over blending with straight input colors. All alpha billboards in the world share one back-to-front order, using projected center depth in the current view. Ties keep stream and particle order. [The sorter](../impl/ecs_particles/render/alpha.adhd) orders indices, leaving particle state and message order intact. For host-only draws below 16,384 sprites, the CPU computes keys from the original streams. It skips sorting if the depths are already ordered and uses a stable radix sort for larger unsorted lists. Small streams can share one packed upload. Larger streams write directly into consecutive ranges. A resident stream or a larger draw selects GPU sorting. A single resident stream stays in its original buffer. One compute task sorts 256 sprites per workgroup and merges those runs without reading particle data back.

Additive billboards draw after the alpha pass. Up to 32 consecutive host billboard streams with at most 131,072 particles in total can share one draw. The renderer uploads the streams in order. Meshes, trails, other blends and device buffers end a group. Both modes depth-test against opaque surfaces and remain outside the scene's glass and refraction passes. Register the same compiled program under distinct names to give different emitters different appearances.

CPU batches stage the sprite data for drawing. Resident batches expose the existing instance buffer and its producer token to the frame graph. A frame retains its storage until all accepted draws finish. Once the last particles expire, the feature unregisters so the renderer can present directly again. Simulation and event delivery continue without a camera or a rendered frame.

### Volumetric smoke

Call `particles.setSmoke(program, density)` to render a motion, event or interactive program as smoke. Set `density` in (0, 16]. Use `p.size` for a spherical puff's world diameter, `p.color.xyz` for its scattering color and `p.color.w` for its density over time. A single isolated puff has an approximate optical depth of `density × alpha` through its center. Overlapping puffs add optical depth and mix their colors by density. The effect can change between smoke, billboards, trails and meshes without restarting the simulation. `hasActiveSmoke()` reports whether a live stream needs the volume.

[The smoke renderer](../impl/ecs_particles/render/smoke.adhd) gathers live CPU and GPU streams into a common 48 × 48 × 48 grid on the GPU. Neighboring host streams can share an upload and a dispatch if their densities match. Groups of 32 threads compute the cloud bounds in two stages. Each group combines its bounds in one wave when possible. On smaller waves one thread per group visits the full range. Each puff marks the 4 × 4 × 4 tiles that it can reach. Each tile shares masks across its 64 cells. When the first 32 lanes of a wave are active, they identify nonempty mask words together. Smaller waves scan the words directly. Both paths accumulate color and extinction in the same order. The renderer reuses those masks in batches of up to 65,536 puffs. All batches share the same bounds and contribute to one density field. Later batches skip trailing empty mask words and leave the accumulated field intact when they have no visible puffs. Lighting runs in two-cell slices and integrates the extinction above each slice. The grid follows the combined bounds of all active smoke in the world, so very distant plumes reduce spatial resolution. The [shaders](../impl/ecs_particles/render/smoke_kernel.adhd) integrate density along the strongest shadowed directional light. Smoke attenuates itself, and visible opaque surfaces in the G-buffer can shade it along that direction. Other directional, point and spot lights with assigned shadow layers trace their own paths through the volume. Local light rays stop at the light and respect its range and cone. The shadow pass multiplies each affected layer's visibility before deferred lighting, preserving existing surface shadows. A scene without direct lights still shows smoke under ambient illumination.

For moving density detail, call `particles.setSmokeTurbulence(0.92f, 0.48f, VectorSingle(-0.12f, 0.65f, 0.16f, 0.0f))` once on the world's particle system. The arguments are strength from 0 to 1, a positive wavelength in world units and the drift velocity in world units per second. The field moves on positive world steps while smoke is alive. It erodes the density before lighting, so the plume and its shadows share the same detail. This leaves particle positions and their collision trajectories unchanged. Wavelengths too small for the grid fade out. The final density calculation applies turbulence once, after all puffs have contributed. The default strength of zero skips noise sampling.

The GPU projects the smoke grid onto the screen and sizes three indirect dispatches in 8 × 8 pixel groups. The camera pass integrates scattering inside the projected rectangle up to the first opaque surface. The blocker and shadow passes cover the full view when needed so a surface outside that rectangle can still occlude light or receive a shadow. If the grid crosses the camera plane, it checks the entire view. Offscreen smoke still casts shadows when a light has an assigned shadow layer. The renderer skips color lighting for offscreen smoke and skips the density calculation when no shadow layer can use it. It runs after scene composition and before alpha and additive particles. The renderer retains two sets of volume resources for in-flight frames, retiring them when smoke is inactive. No smoke data is copied back for rendering. Collision is independent of appearance. Use `RegisterPhysicsParticles` with a response when the smoke needs to follow scene surfaces.

To create a colliding plume, link `nwb_particle_physics`, register the program after the physics and particle systems are installed, and set the emitter program to `"project/vapor"`. The [Testbed prefab](../CoolStuff/Testbed/assets/prefabs/smoke.nwb) supplies a working set of emission parameters. The program below uses a fixed collision radius and independent visual growth.

```cpp
#include <impl/ecs_particles/physics.adhd>

class VaporState{
    public f32x3u velocity = f32x3u(0.0f);
}

class Vapor : IParticleProgram<VaporState, NoParticleEvent>{
    public void spawn(mut Particle p, mut VaporState state, const ParticleSpawn birth)const override{
        state.velocity = f32x3u(VectorSingle(birth.direction) * birth.speed);
    }

    public void update(mut Particle p, mut VaporState state, const f32 dt, mut ParticleEvents<NoParticleEvent> events)const override{
        const VectorSingle velocity = VectorSingle(state.velocity, 0.0f);
        const VectorSingle rise(0.15f, 0.9f, 0.0f, 0.0f);
        const VectorSingle next = (velocity + rise * dt) / (1.0f + dt);
        state.velocity = f32x3u(next);
        p.position = f32x3u(VectorSingle(p.position, 1.0f) + (velocity + next) * (0.5f * dt));
        p.size = 0.15f + 0.7f * p.normalizedAge;
        p.color = f32x4(0.58f, 0.64f, 0.72f, 0.24f * (1.0f - p.normalizedAge));
    }
}

NWB_PARTICLE_MOTION(Vapor, VaporState)

class VaporResponse : IParticleResponse<VaporState, NoParticleEvent>{
    public ParticleAction afterStep(const ParticleTravel path, const ParticleContact contact, mut Particle p, mut VaporState state, mut ParticleEvents<NoParticleEvent> events)const override{
        if(contact.hit){
            const VectorSingle normal(contact.normal, 0.0f);
            p.position = f32x3u(contact.center(path) + normal * 0.003f);
            state.velocity = f32x3u(SlideParticleVelocity(VectorSingle(state.velocity, 0.0f), normal));
        }
        return ParticleAction::Keep;
    }
}

b8 RegisterVapor(mut World world){
    const Optional<mut ParticleSystem> particles = world.borrowSystem<ParticleSystem>();
    const Name program = "project/vapor";
    ParticleCollisionSettings sweep;
    sweep.radius = 0.05f;
    return particles.has_value() && RegisterPhysicsParticles<VaporState, NoParticleEvent, Vapor, VaporResponse>(program, sweep, world) && particles.value().setSmoke(program, 1.0f);
}
```

To use the same volume without collision queries, register `Vapor` with `particles.registerMotion<VaporState, Vapor>(program)` and call `particles.setSmoke(program, 1.0f)`. That form retains automatic CPU or GPU simulation. World queries run on the CPU. Both forms use the GPU volume for drawing and shadows.

### Trails

Call `particles.setTrail(program, segments)` with 1 to 32 segments. The first segment starts at the position set by the project's `spawn` callback. Each positive simulation step records the previous position, including steps without a draw. Changing the length retains the most recent points and extends missing history from the oldest available point. For ordered segment rows the GPU reads only the rows that can contain distinct history. It fills older rows with the oldest available point. The renderer limits the strip to the steps that surviving particles can use. The history buffers keep their configured length and layout. History retires with its particle. Select a mesh or billboard to disable trails.

The camera-facing strip tapers from the particle's `size` at the head to zero at the tail. It uses the current color, additive blending and opaque depth testing. History costs 12 bytes per segment per particle in each simulation frame. The [trail variants](../impl/particles/simulation.adhd) write history in the simulation kernel, sharing its group lookup and dispatch. Programs without active trails use the ordinary variant. A device-resident draw consumes the history buffer directly.

CPU batches can store a particle's points together or group the same segment of neighboring particles into a row. A single group of births with at least four segments and 2,048 points can start with rows. If all particles keep their slots, the CPU replaces the oldest row each step. Device buffers store one row per segment. After two consecutive steps with the same slots and length, a device batch with at least four segments can reuse the output from two frames ago. It stores the newest two rows and keeps the older points. An intervening birth, retirement or layout change triggers a full rewrite. Switching devices preserves the history without a separate host copy.

For a host draw stream, call `stream.hostTrailPoint(particle, segment)` with zero-based indices. Segment zero is the most recent point. When accessing host or device buffers directly, find the physical row with `ParticleTrailRow(stream.trailFirst, segment, stream.trailSegments)`. In either layout use `ParticleTrailBase(particle, segments, stride) + row * stride` with the stream's `trailSegments` and `trailStride`.

### Mesh particles

Call `particles.setMesh(program, positions, indices, rotationAxis)` with a span of local `f32x3u` positions, a span of `u32` triangle indices and a nonzero axis. The system owns a copy and validates the entire replacement before changing the program. An emitter can keep running while its geometry changes between frames.

For a cooked `Mesh`, include [the render helpers](../impl/ecs_particles/render/stream.adhd) and call `SetParticleMeshFromAsset(program, mesh, rotationAxis, particles)`. This decodes the position indices from the meshlets once. The renderer shares vertex and index storage across all instances of the program and uploads geometry on first use.

The mesh is unlit and additive. `size` scales its local coordinates, `aspectRatio` stretches local X, `rotation` turns the result around the chosen axis in radians, and `color` tints it. Each instance depth-tests against the opaque scene. Call `setBillboardBlend` to return to billboards.

## Simulation contract

- [Particle](../impl/particles/program.adhd) holds world position, linear color, size, aspect ratio, rotation in radians and lifecycle values. Size is the world-space diameter along the local Y axis. Multiply it by `aspectRatio` for the X diameter. Treat `id`, `seed`, `step`, `age`, `lifetime` and `normalizedAge` as inputs. `NwbParticleRandom(seed, id, step, stream)` produces a repeatable value in [0, 1) independent of the storage slot. To sample several streams for the same particle and step, create `const ParticleRandom random(p.seed, p.id, p.step);` once and call `random.sample(2u)`, `random.sample(3u)` and so on. The stream numbers select the values, so changing call order does not change the results.
- `spawn` receives an initial world position and a direction sampled around local +Y, rotated by the emitter orientation. `update` sees the new age and a time increment capped at the remaining lifetime. Events on the last update survive retirement.
- State and event types must be fixed-size, trivially copyable values with matching CPU and shader layout. Use storage vectors for fields and SIMD registers for calculations. Keep allocation, world access and other side effects in project systems.
- Each particle may emit once per step. The first payload wins and the count records excess writes. Separate payload and count buffers allow aligned project data without adding padding to every record.

[Simulation](../impl/particles/simulation.adhd) maps work to ordered ranges. Each lane reads the previous state or initializes a birth, runs the same program and writes to its range's compacted destination. An expired range has no destination. Source and destination buffers must be distinct.

Build and run `python -m launcher run nwb_particle_tests --config dbg` for [simulation edge cases](../tests/unit/particles/simulation_cases.adhd), [emitter ownership and delivery](../tests/unit/particles/ecs_cases.adhd) and [prefab playback](../tests/unit/particles/assets_cases.adhd). [Dispatch cases](../tests/unit/particles/runtime_cases.adhd) use the selected graphics device without a window to cover migration, rejected submissions and outstanding work during teardown. Run `python -m launcher run nwb_particle_draw_tests --config dbg` for [depth, alpha sorting, mesh, trail and resize checks](../tests/unit/particles/render/draw_cases.adhd) and [smoke transmission and clipping tests](../tests/unit/particles/render/smoke_cases.adhd).
