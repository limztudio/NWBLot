nwb_declare_adhd_binding(nwb_adhd_opus_decoder NAMESPACE "NWB::Bindings::OpusFile" SOURCES "${CMAKE_CURRENT_LIST_DIR}/opus_decoder.adhd")
target_sources(nwb_adhd_opus_decoder PRIVATE "${CMAKE_CURRENT_LIST_DIR}/opus_decoder.cpp")
target_link_libraries(nwb_adhd_opus_decoder PUBLIC nwb::opusfile nwb_audio)
