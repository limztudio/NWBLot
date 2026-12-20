if(NWB_BUILD_UTILITIES)
    nwb_declare_adhd_binding(nwb_adhd_miniz NAMESPACE "NWB::Bindings::Miniz" SOURCES "${CMAKE_CURRENT_LIST_DIR}/miniz.adhd")
    target_link_libraries(nwb_adhd_miniz PUBLIC nwb::miniz)
endif()
