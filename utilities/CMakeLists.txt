if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

nwb_declare_static_library(nwb_utilities_global)
nwb_target_adhd_sources(nwb_utilities_global NAMESPACE "NWB::Utilities" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_utilities_global PRIVATE nwb_common nwb_alloc)

nwb_declare_static_library(nwb_sdk_basis_image)
nwb_target_adhd_sources(nwb_sdk_basis_image NAMESPACE "NWB::Utilities" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/sdk/basis_image.adhd")
target_link_libraries(nwb_sdk_basis_image PUBLIC nwb::basis_universal nwb_alloc)

add_subdirectory(nwb_mesh)
add_subdirectory(tex_conv)
add_subdirectory(font_builder)

add_custom_target(nwb_utilities ALL DEPENDS nwb_mesh nwb_font_builder nwb_tex_conv)
