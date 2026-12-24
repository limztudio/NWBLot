nwb_declare_static_library(nwb_audio_effects)
nwb_target_adhd_sources(nwb_audio_effects NAMESPACE "NWB::Impl" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/samples.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/filter.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/delay.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/reverb.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/limiter.adhd"
)
target_link_libraries(nwb_audio_effects PUBLIC nwb_audio)

nwb_declare_static_library(nwb_audio_pcm)
nwb_target_adhd_sources(nwb_audio_pcm NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/pcm_stream.adhd")
target_link_libraries(nwb_audio_pcm PUBLIC nwb_assets_audio nwb_filesystem)
