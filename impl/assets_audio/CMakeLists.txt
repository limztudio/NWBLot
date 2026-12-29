nwb_declare_static_library(nwb_assets_audio_types)
nwb_target_adhd_sources(nwb_assets_audio_types NAMESPACE "NWB::Impl" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/asset.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/music.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/control_assets.adhd"
)
target_link_libraries(nwb_assets_audio_types PUBLIC nwb_assets nwb_audio_events nwb_audio_music)

nwb_declare_static_library(nwb_assets_audio_components)
nwb_target_adhd_sources(nwb_assets_audio_components NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/components.adhd")
target_link_libraries(nwb_assets_audio_components PUBLIC nwb_assets_audio_types nwb_assets_scene_types nwb_ecs_audio_components)

nwb_declare_static_library(nwb_assets_audio_decoder)
nwb_target_adhd_sources(nwb_assets_audio_decoder NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/clip_decoder.adhd")
target_link_libraries(nwb_assets_audio_decoder PUBLIC nwb_assets_audio_types nwb_audio nwb_adhd_flac_decoder nwb_adhd_vorbis_decoder nwb_adhd_opus_decoder)

set(_nwb_audio_codec_sources
    "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_controls.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_music.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_components.adhd"
)
nwb_declare_static_library(nwb_assets_audio)
nwb_target_adhd_sources(nwb_assets_audio NAMESPACE "NWB::Impl" SOURCES ${_nwb_audio_codec_sources})
target_link_libraries(nwb_assets_audio PUBLIC nwb_assets_audio_decoder nwb_assets_audio_components nwb_assets_scene)

if(NWB_BUILD_UTILITIES OR NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_audio_import)
    nwb_target_adhd_sources(nwb_assets_audio_import NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/import.adhd")
    target_link_libraries(nwb_assets_audio_import PUBLIC nwb_assets_audio_decoder nwb_adhd_ogg_container)
endif()

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_audio_cook)
    nwb_target_adhd_sources(nwb_assets_audio_cook NAMESPACE "NWB::Impl" SOURCES
        ${_nwb_audio_codec_sources}
        "${CMAKE_CURRENT_LIST_DIR}/cook/clip.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook/controls.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook/music.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/cook/components.adhd"
    )
    target_link_libraries(nwb_assets_audio_cook PUBLIC nwb_assets_audio_import nwb_assets_audio_components nwb_assets_cook nwb_assets_scene_cook)
    target_compile_definitions(nwb_assets_audio_cook PRIVATE NWB_COOK=1)

    nwb_declare_static_library(nwb_assets_audio_volume_entry)
    nwb_target_adhd_sources(nwb_assets_audio_volume_entry NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/cook/volume_entry.adhd")
    target_link_libraries(nwb_assets_audio_volume_entry PRIVATE nwb_assets_audio_cook nwb_assets_cook)
    target_compile_definitions(nwb_assets_audio_volume_entry PRIVATE NWB_COOK=1)
endif()
unset(_nwb_audio_codec_sources)
