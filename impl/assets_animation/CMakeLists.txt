nwb_declare_static_library(nwb_assets_animation_types)
nwb_target_adhd_sources(nwb_assets_animation_types
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/clip_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/clip_validation.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/clip_asset.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/clip_binary_codec.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/mask_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/mask_asset.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/mask_binary_codec.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/graph_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/graph_validation.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/graph_asset.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/graph_binary_codec.adhd"
)
target_link_libraries(nwb_assets_animation_types PUBLIC nwb_assets nwb_alloc nwb_assets_skeleton_types)

nwb_declare_static_library(nwb_assets_animation)
nwb_target_adhd_sources(nwb_assets_animation
    NAMESPACE "NWB::Impl"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
)
target_link_libraries(nwb_assets_animation PUBLIC nwb_assets nwb_assets_animation_types)

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_animation_cook)
    nwb_target_adhd_sources(nwb_assets_animation_cook
        NAMESPACE "NWB::Impl"
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/cook/clip.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/mask.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/graph.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
    )
    target_link_libraries(nwb_assets_animation_cook PUBLIC nwb_assets nwb_assets_cook nwb_assets_animation_types)
    target_compile_definitions(nwb_assets_animation_cook PRIVATE NWB_COOK=1)

    nwb_declare_static_library(nwb_assets_animation_volume_entry)
    nwb_target_adhd_sources(nwb_assets_animation_volume_entry
        NAMESPACE "NWB::Impl"
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/cook/volume_entry.adhd"
    )
    target_link_libraries(nwb_assets_animation_volume_entry PRIVATE nwb_assets_animation_cook nwb_assets_cook)
    target_compile_definitions(nwb_assets_animation_volume_entry PRIVATE NWB_COOK=1)
endif()
