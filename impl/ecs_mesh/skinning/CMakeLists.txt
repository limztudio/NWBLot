file(GLOB _nwb_ecs_mesh_skinning_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)

nwb_declare_static_library(nwb_ecs_mesh_skinning)
nwb_target_adhd_sources(nwb_ecs_mesh_skinning
    NAMESPACE "NWB::Impl"
    SOURCES
        ${_nwb_ecs_mesh_skinning_adhd_sources}
)
unset(_nwb_ecs_mesh_skinning_adhd_sources)
target_link_libraries(nwb_ecs_mesh_skinning PUBLIC nwb_impl_graphics_common nwb_ecs_mesh nwb_ecs_mesh_runtime_shaders nwb_ecs_model_components nwb_ecs_skeleton nwb_graphics nwb_assets_mesh nwb_assets_scene nwb_gpu_dispatch)
