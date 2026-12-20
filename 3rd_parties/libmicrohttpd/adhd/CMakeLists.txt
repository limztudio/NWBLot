if(NWB_BUILD_LOGSERVER AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND TARGET nwb::microhttpd)
    nwb_declare_adhd_binding(nwb_adhd_microhttpd NAMESPACE "NWB::Bindings::MicroHttpd" SOURCES "${CMAKE_CURRENT_LIST_DIR}/loopback_http.adhd")
    target_link_libraries(nwb_adhd_microhttpd PUBLIC nwb_alloc nwb::microhttpd)
endif()
