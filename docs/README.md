# NWBLot source guides

Start with [the project README](../readme.md) for prerequisites or [follow the Testbed floor through a frame](https://github.com/limztudio/NWBLot/wiki/Start-Here). Use these guides when you have a particular file, failure or feature in mind. Paths in command examples start at the repository root unless a guide specifies a different directory.

## Build and write code

| Task | Guides |
| --- | --- |
| Choose a build, create a project or launch a program | [Launcher](../launcher/README.md) · [Create or update a solution](../launcher/README.md#create-and-update-a-solution) · [Test selection](../tests/README.md) |
| Read or write a `.nwb` declaration | [MetaScript](../core/metascript/readme.md) · [Asset pipeline](../pipeline/readme.md) · [Filesystems](filesystem.md) |
| Write shared CPU and GPU code | [ADHD language](adhd_language_design.md) · [Authoring rules](../.helper/adhd.md) · [Numeric and bit conversions](adhd_language_design.md#numeric-conversion-and-bit-patterns) |
| Review an API or dependency | [Coding standard](../.helper/standard.md) · [Expected results](expected_results.md) · [Ownership boundaries](../.helper/exception.md) · [Engineering notes](../.helper/note.md) |
| Integrate a native library | [Third-party packages and bridges](../.helper/3rd_parties.md) |

## Follow the runtime

| Question | Guides |
| --- | --- |
| Where does work run? | [Execution domains](../core/task/README.md) · [CPU scheduling](cpu_task_scheduler.md) · [GPU graph and queues](../core/task/gpu/README.md) |
| How do I write a particle effect and trigger a project event? | [Particle programs](particle_system_plan.md) |
| Which GPU or window system did the engine select? | [Device selection](graphics_device_selection.md) · [Native services](../core/os/README.md) |
| How does a ray get its color? | [Shader assets](../impl/assets_shader/README.md) · [Surface lighting](../impl/ecs_render/raytrace/surface_lighting.md) · [Refraction](refraction.md) · [GPU data layout](gpu_payload_packing.md) |
| Where do I inspect a failure or memory cost? | [Logging](logger.md) · [Allocation telemetry](allocation_perf_telemetry.md) |

## Prepare assets

| Input | Workflow |
| --- | --- |
| Mesh, model, skin or collision source | [Mesh converter](../utilities/nwb_mesh/README.md) · [Model metadata](../impl/assets_model/README.md) |
| Image | [Texture converter](../utilities/tex_conv/README.md) · [Texture storage and loading](../impl/assets_texture/README.md) |
| Sound | [Audio tool](../utilities/audio_tool/README.md) · [Playback, mixing and device recovery](audio.md) |
| Typeface | [Font builder](../utilities/font_builder/README.md) · [Font asset](../impl/assets_font/README.md) · [Atlas asset](../impl/assets_font_atlas/README.md) · [Shipped fonts](../impl/assets/ui/fonts/default/README.md) |
| Particle emitter | [Scene and prefab settings](particle_system_plan.md#configure-an-emitter-in-a-scene-or-prefab) · [Testbed explosion](../CoolStuff/Testbed/assets/prefabs/explosion.nwb) |
| Widget artwork | [Skin generator](../utilities/ui_skin/README.md) · [Skin asset](../impl/assets_ui_skin/README.md) · [Default skin](../impl/assets/ui/skins/default/README.md) |

## Develop a UI

Start with the [UI design](custom_ui_plan.md) and [ECS integration](../impl/ecs_ui/README.md). For a misplaced control, follow [layout](../impl/ecs_ui/toolkit/layout/README.md), [widgets](../impl/ecs_ui/toolkit/widgets/README.md), [painting](../impl/ecs_ui/toolkit/README.md) and [GPU composition](../impl/ecs_ui/toolkit/gpu/README.md). For an input problem, follow [event routing](../impl/ecs_ui/toolkit/input/README.md), [editing](../impl/ecs_ui/toolkit/edit/README.md) and [text layout](../impl/ecs_ui/toolkit/text/README.md). The [font atlas design](font_atlas_plan.md) explains how glyphs reach the GPU.

## Verify output and measure cost

- Compare [reflection](../tests/smoke/REFLECTION.md), [refraction](../tests/smoke/REFRACTION.md) and [software ray tracing](../tests/smoke/software_raytracing.md) captures against the scene each harness selects.
- Check [UI frames and interactions](../tests/smoke/ui_layer/README.md), then measure [input processing](../tests/performance/ui_input/README.md) separately.
- Measure [renderer gathering](../tests/smoke/RENDERER_GATHER_BENCHMARK.md), [presentation under load](stress_rendering_performance.md) or [SIMD operations](../tests/performance/simd_optimization/README.md).
- Choose an [A/B workflow](../tests/ab/README.md) for [renderer baselines](../tests/ab/renderer_baseline/README.md), [async shadows](../tests/ab/async_shadow_m4/README.md), [frame-lagged lighting](../tests/ab/frame_lagged_async_lighting/README.md) or the [hardware shadow boundary](../tests/ab/hardware_shadow_boundary/README.md).
