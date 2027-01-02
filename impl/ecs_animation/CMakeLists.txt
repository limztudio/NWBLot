nwb_declare_static_library(nwb_ecs_animation_components)
nwb_target_adhd_sources(nwb_ecs_animation_components
    NAMESPACE "NWB::Impl"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
)
target_link_libraries(nwb_ecs_animation_components PUBLIC nwb_ecs nwb_assets nwb_assets_animation_types)

nwb_declare_static_library(nwb_ecs_animation)
nwb_target_adhd_sources(nwb_ecs_animation
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/pose_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/pose_eval.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime_state.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/system.adhd"
)
target_link_libraries(nwb_ecs_animation PUBLIC nwb_ecs_animation_components nwb_assets_animation nwb_assets_skeleton nwb_ecs_skeleton nwb_ecs_mesh_components nwb_ecs_model_components nwb_ecs_scene nwb_assets_model)
