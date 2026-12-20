if(NWB_BUILD_PIPELINE OR NWB_BUILD_UTILITIES)
    nwb_declare_static_library(nwb_sdk_ufbx)
    nwb_target_adhd_sources(nwb_sdk_ufbx NAMESPACE "NWB::Core::Ufbx" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/ufbx.adhd")
    target_link_libraries(nwb_sdk_ufbx PUBLIC nwb::ufbx)

    nwb_declare_static_library(nwb_sdk_basis_image)
    nwb_target_adhd_sources(nwb_sdk_basis_image NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/basis_image.adhd")
    target_link_libraries(nwb_sdk_basis_image PUBLIC nwb::basis_universal nwb_alloc)
endif()
