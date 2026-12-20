nwb_declare_adhd_binding(nwb_adhd_rgd NAMESPACE "NWB::Bindings::Rgd" SOURCES "${CMAKE_CURRENT_LIST_DIR}/rgd.adhd")
target_sources(nwb_adhd_rgd PRIVATE "${CMAKE_CURRENT_LIST_DIR}/rgd.cpp")
target_link_libraries(nwb_adhd_rgd PUBLIC nwb_alloc PRIVATE nwb::rgd_backend nwb::dev_driver_headers)
