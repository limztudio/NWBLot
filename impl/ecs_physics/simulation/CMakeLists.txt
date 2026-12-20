nwb_declare_static_library(nwb_physics)
nwb_target_adhd_sources(nwb_physics
    NAMESPACE "NWB::Impl::Physics"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/shared/enums.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shared/*.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_link_libraries(nwb_physics PUBLIC nwb_xml nwb_common nwb_alloc nwb_cpu_task)
set_target_properties(nwb_physics PROPERTIES UNITY_BUILD_BATCH_SIZE 32)

file(GLOB _nwb_physics_gpu_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/gpu/*.adhd"
)
list(REMOVE_ITEM _nwb_physics_gpu_adhd_sources "${CMAKE_CURRENT_LIST_DIR}/gpu/constants.adhd")

nwb_declare_static_library(nwb_physics_gpu)
nwb_target_adhd_sources(nwb_physics_gpu
    NAMESPACE "NWB::Impl::Physics"
    SOURCES
        ${_nwb_physics_gpu_adhd_sources}
)
unset(_nwb_physics_gpu_adhd_sources)
target_link_libraries(nwb_physics_gpu PUBLIC nwb_assets_graphics_common nwb_physics nwb_gpu_task nwb_graphics nwb_assets_physics_types nwb_assets_scene nwb_assets_shader_loader)
