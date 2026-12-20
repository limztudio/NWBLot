nwb_declare_adhd_binding(nwb_adhd_basis_transcoder NAMESPACE "NWB::Bindings::Basis" SOURCES "${CMAKE_CURRENT_LIST_DIR}/basis_transcoder.adhd")
target_link_libraries(nwb_adhd_basis_transcoder PUBLIC nwb::basis_universal)

if(NWB_BUILD_UTILITIES)
    nwb_declare_adhd_binding(nwb_adhd_basis_image NAMESPACE "NWB::Bindings::Basis" SOURCES "${CMAKE_CURRENT_LIST_DIR}/basis_image.adhd")
    target_link_libraries(nwb_adhd_basis_image PUBLIC nwb::basis_universal nwb_alloc)

    nwb_declare_adhd_binding(nwb_adhd_basis_encoder NAMESPACE "NWB::Bindings::Basis" SOURCES "${CMAKE_CURRENT_LIST_DIR}/basis_encoder.adhd")
    target_sources(nwb_adhd_basis_encoder PRIVATE "${CMAKE_CURRENT_LIST_DIR}/basis_encoder.cpp")
    target_link_libraries(nwb_adhd_basis_encoder PUBLIC nwb_adhd_basis_image)
endif()
