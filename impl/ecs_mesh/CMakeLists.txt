nwb_declare_static_library(nwb_ecs_mesh_components)
nwb_target_adhd_sources(nwb_ecs_mesh_components
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/ecs_render/mesh/runtime_bounds_constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/buffer_names.adhd"
)
target_link_libraries(nwb_ecs_mesh_components PUBLIC nwb_ecs nwb_assets nwb_assets_skeleton_types nwb_assets_mesh_types)

nwb_declare_static_library(nwb_ecs_mesh)
nwb_target_adhd_sources(nwb_ecs_mesh
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/system.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/mesh.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/mesh_requests.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/graph_resource_uses.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/soft_body_gpu_particles.adhd"
)
nwb_target_adhd_sources(nwb_ecs_mesh
    NAMESPACE "NWB::Impl::RuntimeMeshBufferUpload"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/runtime/buffer_upload.adhd"
)
target_link_libraries(nwb_ecs_mesh PUBLIC nwb_ecs_mesh_components nwb_ecs nwb_assets nwb_assets_shader_loader nwb_graphics nwb_gpu_task nwb_assets_skeleton_types nwb_assets_mesh_types)

nwb_declare_static_library(nwb_ecs_mesh_runtime_shaders)
nwb_target_adhd_sources(nwb_ecs_mesh_runtime_shaders
    SHADERS
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/runtime/bounds_constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/meshlet_bounds_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/local_bounds_cs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime/repack_normals_cs.adhd"
)
target_link_libraries(nwb_ecs_mesh_runtime_shaders PUBLIC nwb_assets_graphics_common nwb_assets_mesh nwb_ecs_mesh nwb_ecs_render_components)

add_subdirectory(fracture)
add_subdirectory(skinning)
add_subdirectory(soft_body)
