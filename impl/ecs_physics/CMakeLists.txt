add_subdirectory(simulation)

nwb_declare_static_library(nwb_ecs_physics_components)
nwb_target_adhd_sources(nwb_ecs_physics_components
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_components.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/soft_body_gpu_particles.adhd"
)
target_link_libraries(nwb_ecs_physics_components PUBLIC nwb_ecs nwb_ecs_scene nwb_physics nwb_assets nwb_assets_mesh_types nwb_assets_physics_data_types)

nwb_declare_static_library(nwb_ecs_physics)
nwb_target_adhd_sources(nwb_ecs_physics
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/draw.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/bodies.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/environment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/labels.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/primitives.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/shapes.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/subsystems.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw/types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/articulations.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/bridges.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/controllers.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/environment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/fractures.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/gpu_export.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/ragdolls.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/skeleton.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/collider_signatures.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/colliders.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/compound.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/csg.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/joints.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/lifecycle.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/mesh_terrain.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/shape_attachment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/shapes.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/skinning.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/state.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/transforms.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync/write_back.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_events.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_gpu.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_runtime.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_snapshot.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_sync.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_update.adhd"
)
target_link_libraries(nwb_ecs_physics PUBLIC nwb_ecs_physics_components nwb_physics_gpu nwb_assets_physics_types nwb_assets_scene nwb_assets_mesh nwb_gpu_dispatch nwb_graphics nwb_cpu_task nwb_gpu_task nwb_ecs_skeleton nwb_ecs_mesh_components nwb_ecs_model_components nwb_ecs_render_components nwb_ecs_csg)
