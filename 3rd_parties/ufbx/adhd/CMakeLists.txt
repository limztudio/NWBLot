if(NWB_BUILD_UTILITIES)
    nwb_declare_adhd_binding(nwb_adhd_ufbx NAMESPACE "NWB::Bindings::Ufbx" SOURCES "${CMAKE_CURRENT_LIST_DIR}/ufbx.adhd")
    target_link_libraries(nwb_adhd_ufbx PUBLIC nwb::ufbx)
endif()
