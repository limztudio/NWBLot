nwb_declare_static_library(nwb_assets_audio)
nwb_target_adhd_sources(nwb_assets_audio NAMESPACE "NWB::Impl" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/asset.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/music.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/control_assets.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/components.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_controls.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_music.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_components.adhd"
)
target_link_libraries(nwb_assets_audio PUBLIC nwb_audio nwb_adhd_flac_decoder nwb_adhd_vorbis_decoder nwb_adhd_opus_decoder nwb_assets nwb_assets_scene nwb_ecs_audio_components)

if(NWB_BUILD_UTILITIES)
    nwb_declare_static_library(nwb_assets_audio_import)
    nwb_target_adhd_sources(nwb_assets_audio_import NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/import.adhd")
    target_link_libraries(nwb_assets_audio_import PUBLIC nwb_assets_audio nwb_adhd_ogg_container)
endif()

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_audio_cook)
    nwb_target_adhd_sources(nwb_assets_audio_cook NAMESPACE "NWB::Impl" SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime_controls.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime_music.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime_components.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/import.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook_controls.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook_music.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook_components.adhd"
    )
    target_link_libraries(nwb_assets_audio_cook PUBLIC nwb_audio nwb_adhd_flac_decoder nwb_adhd_vorbis_decoder nwb_adhd_opus_decoder nwb_adhd_ogg_container nwb_assets_cook nwb_assets_scene_cook nwb_ecs_audio_components)
    target_compile_definitions(nwb_assets_audio_cook PRIVATE NWB_COOK=1)

    nwb_declare_static_library(nwb_assets_audio_volume_entry)
    nwb_target_adhd_sources(nwb_assets_audio_volume_entry NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/volume_entry.adhd")
    target_link_libraries(nwb_assets_audio_volume_entry PRIVATE nwb_assets_audio_cook nwb_assets_cook)
    target_compile_definitions(nwb_assets_audio_volume_entry PRIVATE NWB_COOK=1)
endif()
