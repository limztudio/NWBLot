nwb_declare_static_library(nwb_ecs_mesh_skinning)
nwb_target_adhd_sources(nwb_ecs_mesh_skinning
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/ecs_mesh/skinning/gpu/constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/bindless_resource_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/local_bounds_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/meshlet_bounds_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/repack_normals_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gpu/skinning_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_link_libraries(nwb_ecs_mesh_skinning PUBLIC nwb_assets_graphics_common nwb_ecs_mesh nwb_ecs_skeleton nwb_graphics nwb_assets_mesh nwb_assets_scene nwb_assets_shader_loader)
