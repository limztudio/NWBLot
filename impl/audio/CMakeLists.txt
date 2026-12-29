nwb_declare_static_library(nwb_audio_effects)
nwb_target_adhd_sources(nwb_audio_effects NAMESPACE "NWB::Impl" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/samples.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/filter.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/delay.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/reverb.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/limiter.adhd"
)
target_link_libraries(nwb_audio_effects PUBLIC nwb_audio)

nwb_declare_static_library(nwb_audio_spatial)
nwb_target_adhd_sources(nwb_audio_spatial NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/spatial.adhd")
target_link_libraries(nwb_audio_spatial PUBLIC nwb_audio)

nwb_declare_static_library(nwb_audio_acoustics)
nwb_target_adhd_sources(nwb_audio_acoustics NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/acoustics.adhd")
target_link_libraries(nwb_audio_acoustics PUBLIC nwb_audio_effects)

nwb_declare_static_library(nwb_audio_events)
nwb_target_adhd_sources(nwb_audio_events NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/events.adhd")
target_link_libraries(nwb_audio_events PUBLIC nwb_audio)

nwb_declare_static_library(nwb_audio_music)
nwb_target_adhd_sources(nwb_audio_music NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/music.adhd")
target_link_libraries(nwb_audio_music PUBLIC nwb_audio)

nwb_declare_static_library(nwb_audio_music_player)
nwb_target_adhd_sources(nwb_audio_music_player NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/music_player.adhd")
target_link_libraries(nwb_audio_music_player PUBLIC nwb_audio_music nwb_assets_audio)

nwb_declare_static_library(nwb_audio_streams)
nwb_target_adhd_sources(nwb_audio_streams NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/clip_stream.adhd")
target_link_libraries(nwb_audio_streams PUBLIC nwb_assets_audio_decoder nwb_filesystem)
