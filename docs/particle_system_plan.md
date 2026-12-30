# Particle programs

Write a program in ADHD and add its file to the project target with `nwb_target_adhd_sources`. Link `nwb_particles`. A concrete program declaration gives the [ADHD compiler](adhd_language_design.md) the types needed for both the CPU runner and the [shader cooker](../impl/assets_shader/README.md).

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

## Simulation contract

- [Particle](../impl/particles/program.adhd) holds position, linear color, size, rotation in radians and lifecycle values. Treat `id`, `seed`, `step`, `age`, `lifetime` and `normalizedAge` as inputs. `NwbParticleRandom(seed, id, step, stream)` produces a repeatable value in [0, 1) independent of the storage slot.
- `spawn` receives an initial world position and a direction sampled around local +Y, rotated by the emitter orientation. `update` sees the new age and a time increment capped at the remaining lifetime. Events on the last update survive retirement.
- State and event types must be fixed-size, trivially copyable values with matching CPU and shader layout. Use storage vectors for fields and SIMD registers for calculations. Keep allocation, world access and other side effects in project systems.
- Each particle may emit once per step. The first payload wins and the count records excess writes. Separate payload and count buffers allow aligned project data without adding padding to every record.

[Simulation](../impl/particles/simulation.adhd) maps work to ordered ranges. Each lane reads the previous state or initializes a birth, runs the same program and writes to its range's compacted destination. An expired range has no destination. Source and destination buffers must be distinct.

Build and run `python -m launcher run nwb_particle_tests --config dbg` for [retirement, compaction and event overflow cases](../tests/unit/particles/simulation_cases.adhd).
