nwb_declare_adhd_binding(nwb_adhd_flac_decoder NAMESPACE "NWB::Bindings::DrFlac" SOURCES "${CMAKE_CURRENT_LIST_DIR}/flac_decoder.adhd")
target_sources(nwb_adhd_flac_decoder PRIVATE "${CMAKE_CURRENT_LIST_DIR}/flac_decoder.cpp")
target_link_libraries(nwb_adhd_flac_decoder PUBLIC nwb::dr_flac nwb_audio)
