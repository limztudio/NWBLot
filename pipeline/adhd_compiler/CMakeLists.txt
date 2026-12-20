nwb_declare_static_library(nwb_pipeline_adhd_compiler)
nwb_target_sources(nwb_pipeline_adhd_compiler PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/compile.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/module.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/output_transaction.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/*.hh"
    "${CMAKE_CURRENT_LIST_DIR}/*.hxx"
    "${CMAKE_CURRENT_LIST_DIR}/*.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.inl"
    "${CMAKE_CURRENT_LIST_DIR}/*.ipp"
)
target_link_libraries(nwb_pipeline_adhd_compiler PUBLIC nwb_metascript_adhd nwb_common PRIVATE nwb_assets_input_list nwb::cli11_headers)
target_compile_definitions(nwb_pipeline_adhd_compiler PRIVATE __TBB_NO_IMPLICIT_LINKAGE=1 __TBBMALLOC_NO_IMPLICIT_LINKAGE=1)

nwb_declare_executable(nwb_adhd_bootstrap)
nwb_mark_tool_executable(nwb_adhd_bootstrap)
target_sources(nwb_adhd_bootstrap PRIVATE "${CMAKE_CURRENT_LIST_DIR}/bootstrap.cpp")
target_link_libraries(nwb_adhd_bootstrap PRIVATE nwb_pipeline_adhd_compiler)

nwb_declare_executable(nwb_adhd_compiler)
nwb_mark_tool_executable(nwb_adhd_compiler)
target_sources(nwb_adhd_compiler PRIVATE "${CMAKE_CURRENT_LIST_DIR}/main.cpp")
target_link_libraries(nwb_adhd_compiler PRIVATE nwb_pipeline_adhd_compiler nwb_logstandalone)

