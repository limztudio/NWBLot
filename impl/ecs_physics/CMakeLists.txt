add_subdirectory(simulation)

nwb_declare_static_library(nwb_ecs_physics_components)
nwb_target_adhd_sources(nwb_ecs_physics_components
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_components.adhd"
)
target_link_libraries(nwb_ecs_physics_components PUBLIC nwb_ecs nwb_ecs_scene nwb_physics nwb_assets nwb_assets_mesh_types nwb_assets_physics_data_types)

nwb_declare_static_library(nwb_ecs_physics)
nwb_target_adhd_sources(nwb_ecs_physics
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_bodies.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_environment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_labels.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_primitives.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_shapes.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_subsystems.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/debug_draw_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_articulations.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_bridges.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_controllers.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_environment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_fractures.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_gpu_export.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_ragdolls.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystem_skeleton.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_collider_signatures.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_colliders.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_compound.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_csg.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_joints.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_lifecycle.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_mesh_terrain.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_shape_attachment.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_shapes.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_skinning.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_state.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_transforms.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/sync_write_back.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_events.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_gpu.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_runtime.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_snapshot.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_sync.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system_update.adhd"
)
target_link_libraries(nwb_ecs_physics PUBLIC nwb_ecs_physics_components nwb_physics_gpu nwb_assets_physics_types nwb_assets_scene nwb_subsystems nwb_assets_mesh nwb_assets_shader_loader nwb_graphics nwb_cpu_task nwb_gpu_task nwb_ecs_skeleton nwb_ecs_mesh_components nwb_ecs_mesh nwb_ecs_model_components nwb_ecs_render_components nwb_ecs_csg)
