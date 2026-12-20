if(NWB_BUILD_TESTS)
    nwb_declare_adhd_binding(nwb_adhd_googletest NAMESPACE "NWB::Bindings::GoogleTest" SOURCES "${CMAKE_CURRENT_LIST_DIR}/gtest.adhd")
    target_link_libraries(nwb_adhd_googletest PUBLIC nwb::gtest)
endif()
