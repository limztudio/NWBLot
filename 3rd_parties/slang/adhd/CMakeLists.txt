if(NWB_BUILD_PIPELINE)
    nwb_declare_adhd_binding(nwb_adhd_slang NAMESPACE "NWB::Bindings::Slang" SOURCES "${CMAKE_CURRENT_LIST_DIR}/compilation_session.adhd")
    target_link_libraries(nwb_adhd_slang PUBLIC nwb_alloc nwb::slang)
endif()
