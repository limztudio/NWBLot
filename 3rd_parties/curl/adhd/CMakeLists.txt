nwb_declare_adhd_binding(nwb_adhd_curl NAMESPACE "NWB::Bindings::Curl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/curl.adhd")
target_link_libraries(nwb_adhd_curl PUBLIC nwb::curl)
