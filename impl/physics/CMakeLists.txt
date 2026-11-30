nwb_declare_static_library(nwb_physics)
nwb_target_adhd_sources(nwb_physics
    NAMESPACE "NWB::Impl::Physics"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/physics/gpu/shaders/constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shared/*.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_link_libraries(nwb_physics PUBLIC nwb_common nwb_alloc nwb_cpu_task)
set_target_properties(nwb_physics PROPERTIES UNITY_BUILD_BATCH_SIZE 32)

nwb_declare_static_library(nwb_physics_gpu)
nwb_target_adhd_sources(nwb_physics_gpu
    NAMESPACE "NWB::Impl::Physics"
    SHADER_IDS_PATH "impl/physics/gpu/shader_ids.adhd"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/physics/gpu/shaders/gpu_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/*.adhd"
    SHADERS
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/broadphase_aabb_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/export_render_transforms_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/gpu_resident_contact_prep_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/gpu_resident_step_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/gpu_subsystems_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/lbvh_broadphase_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/narrowphase_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_contacts_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_finalize_bodies_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_integrate_positions_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_integrate_velocities_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_islands_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_joint_islands_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/solver_joints_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/shaders/spatial_query_cs.adhd"
)
target_link_libraries(nwb_physics_gpu PUBLIC nwb_physics nwb_gpu_task nwb_graphics nwb_assets_physics_types nwb_assets_scene nwb_assets_shader_loader)
