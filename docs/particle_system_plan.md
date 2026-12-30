# Particle programs

Write a program in ADHD and add its file to the project target with `nwb_target_adhd_sources`. Link `nwb_ecs_particles` for the world integration or `nwb_particles` for the standalone kernels. A concrete program declaration gives the [ADHD compiler](adhd_language_design.md) the types needed for both the CPU runner and the [shader cooker](../impl/assets_shader/README.md).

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
        p.position = f32x4(VectorSingle(p.position) + VectorSingle(state.velocity) * dt);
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

For motion alone, implement `IParticleProgram<State, NoParticleEvent>` and declare `NWB_PARTICLE_MOTION(Program, State)`. This removes both event buffers from the kernel. Define each specialization once in the file that owns the project program.

## Run emitters in a world

Install [ParticleSystem](../impl/ecs_particles/system.adhd) once per world. During project initialization, register each program under a unique name. The name identifies the compiled program in that world. Use `registerMotion<State, Program>` for the motion-only form.

```cpp
mut ParticleSystem particles = world.addSystem<ParticleSystem>(world);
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
const ParticleEmitterHandle emitter(entity.id(), instance);
CameraShake shake;
shake.strength = 0.8f;
shake.seconds = 0.18f;
return particles.burst(emitter, 10000u, shake);
```

Keep the handle across component additions and removals. A stale entity or component generation fails admission. Queue bursts from the world owner or declare write access to `ParticleEmitterComponent` in a producing system. Requests queued after the particle update are processed on the next positive tick.

- A successful `burst` queues a request. The system admits bursts in request order, then emits at `rate` particles per second, retaining fractional credit. Capacity includes particles on their last update. The optional message posts once when at least one birth succeeds. It is independent of the program's per-particle output.
- An emitter takes its world position and rotation from the entity's transform when present. Set `coneAngle` in radians from 0 to π, `lifetime` in seconds, and `speed` in world units per second. Disabling emission lets existing particles finish. Changing the program clears its old particles and cancels requests for the previous program.
- [The system](../impl/ecs_particles/system_update.adhd) batches emitters sharing a program and captures lifetime per birth group. Each program has a budget of 65,535 groups of 64 invocations per tick, reserving space for the previous survivors. `statistics()` reports excess births and duplicate emissions. `copyParticles` takes an explicit snapshot in current batch order.
- [World messages](../core/ecs/message_bus.h) become readable on the tick after admission or simulation, even when the emitting particle has expired. Each consumer reads the same buffer. A camera system can combine simultaneous impulses once per tick.

```cpp
f32 strength = 0.0f;
world.consumeMessages<CameraShake>(lambda[mut strength](const CameraShake shake) -> void{
    strength = Max(strength, shake.strength);
});
```

## Simulation contract

- [Particle](../impl/particles/program.adhd) holds position, linear color, size, rotation in radians and lifecycle values. Treat `id`, `seed`, `step`, `age`, `lifetime` and `normalizedAge` as inputs. `NwbParticleRandom(seed, id, step, stream)` produces a repeatable value in [0, 1) independent of the storage slot.
- `spawn` receives an initial world position and a direction sampled around local +Y, rotated by the emitter orientation. `update` sees the new age and a time increment capped at the remaining lifetime. Events on the last update survive retirement.
- State and event types must be fixed-size, trivially copyable values with matching CPU and shader layout. Use storage vectors for fields and SIMD registers for calculations. Keep allocation, world access and other side effects in project systems.
- Each particle may emit once per step. The first payload wins and the count records excess writes. Separate payload and count buffers allow aligned project data without adding padding to every record.

[Simulation](../impl/particles/simulation.adhd) maps work to ordered ranges. Each lane reads the previous state or initializes a birth, runs the same program and writes to its range's compacted destination. An expired range has no destination. Source and destination buffers must be distinct.

Build and run `python -m launcher run nwb_particle_tests --config dbg` for [simulation edge cases](../tests/unit/particles/simulation_cases.adhd) and [emitter ownership and delivery tests](../tests/unit/particles/ecs_cases.adhd).
