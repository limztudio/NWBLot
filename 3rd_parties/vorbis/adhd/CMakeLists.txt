nwb_declare_adhd_binding(nwb_adhd_vorbis_decoder NAMESPACE "NWB::Bindings::Vorbis" SOURCES "${CMAKE_CURRENT_LIST_DIR}/vorbis_decoder.adhd")
target_sources(nwb_adhd_vorbis_decoder PRIVATE "${CMAKE_CURRENT_LIST_DIR}/vorbis_decoder.cpp")
target_link_libraries(nwb_adhd_vorbis_decoder PUBLIC nwb::vorbis nwb_audio)
