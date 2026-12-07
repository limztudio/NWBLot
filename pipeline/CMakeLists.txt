nwb_declare_static_library(nwb_pipeline_command_line)
target_sources(nwb_pipeline_command_line PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/command_line.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/command_line.h"
)
target_link_libraries(nwb_pipeline_command_line PUBLIC nwb_assets_cook nwb_common nwb::cli11_headers)
target_compile_definitions(nwb_pipeline_command_line PRIVATE NWB_COOK=1)

add_subdirectory(adhd_compiler)

if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

nwb_declare_static_library(nwb_pipeline_tools_common)
nwb_target_adhd_sources(nwb_pipeline_tools_common NAMESPACE "NWB::Pipeline" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_pipeline_tools_common PUBLIC nwb_assets_cook nwb_tool_cli)
target_compile_definitions(nwb_pipeline_tools_common PRIVATE NWB_COOK=1)

add_subdirectory(dependency_computer)
add_subdirectory(asset_builder)
add_subdirectory(asset_gatherer)

set(_nwb_pipeline_tools nwb_dependency_computer nwb_asset_builder nwb_asset_gatherer nwb_adhd_compiler)
if(TARGET nwb_vendor_slangc)
    list(APPEND _nwb_pipeline_tools nwb_vendor_slangc)
endif()
add_custom_target(nwb_pipeline ALL DEPENDS ${_nwb_pipeline_tools})
unset(_nwb_pipeline_tools)

