nwb_declare_static_library(nwb_assets_animation_components_types)
nwb_target_adhd_sources(nwb_assets_animation_components_types
    NAMESPACE "NWB::Impl"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
)
target_link_libraries(nwb_assets_animation_components_types PUBLIC nwb_assets_scene_types nwb_assets_animation_types nwb_ecs_animation_components)

nwb_declare_static_library(nwb_assets_animation_components)
nwb_target_adhd_sources(nwb_assets_animation_components
    NAMESPACE "NWB::Impl"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
)
target_link_libraries(nwb_assets_animation_components PUBLIC nwb_assets_animation_components_types nwb_assets_scene)

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_animation_components_volume_entry)
    nwb_target_adhd_sources(nwb_assets_animation_components_volume_entry
        NAMESPACE "NWB::Impl"
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/volume_entry.adhd"
    )
    target_link_libraries(nwb_assets_animation_components_volume_entry PRIVATE nwb_assets_animation_components_types nwb_assets_scene_cook nwb_assets_cook)
    target_compile_definitions(nwb_assets_animation_components_volume_entry PRIVATE NWB_COOK=1)
endif()
