nwb_declare_static_library(nwb_physics)
nwb_target_adhd_sources(nwb_physics
    NAMESPACE "NWB::Impl::Physics"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/physics/gpu/constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shared/*.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_link_libraries(nwb_physics PUBLIC nwb_common nwb_alloc nwb_cpu_task)
set_target_properties(nwb_physics PROPERTIES UNITY_BUILD_BATCH_SIZE 32)

nwb_declare_static_library(nwb_physics_gpu)
nwb_target_adhd_sources(nwb_physics_gpu
    SHADERS
    NAMESPACE "NWB::Impl::Physics"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/dispatcher_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_kernel_helpers.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_dispatcher.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/broadphase_aabb_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/broadphase_update_aabbs_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/export_render_transforms_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_env_subsystems_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_resident_contact_build_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_resident_contact_finalize_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_resident_step_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_resident_toi_emit_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_resident_toi_resolve_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_soft_collide_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_soft_global_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/gpu_soft_step_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/lbvh_broadphase_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/narrowphase_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_contacts_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_finalize_bodies_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_integrate_positions_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_integrate_velocities_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_islands_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_joint_islands_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/solver_joints_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/spatial_query_cs.adhd"
)
target_link_libraries(nwb_physics_gpu PUBLIC nwb_assets_graphics_common nwb_physics nwb_gpu_task nwb_graphics nwb_assets_physics_types nwb_assets_scene nwb_assets_shader_loader)
