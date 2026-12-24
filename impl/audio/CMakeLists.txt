nwb_declare_static_library(nwb_audio_effects)
nwb_target_adhd_sources(nwb_audio_effects NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_audio_effects PUBLIC nwb_audio)
