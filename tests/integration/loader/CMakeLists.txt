set(NWB_ADHD_HEADER_BUNDLE "")
nwb_declare_executable(nwb_loader_missing_filesystem)
nwb_target_adhd_sources(nwb_loader_missing_filesystem NAMESPACE "NWB" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/missing_filesystem.adhd")
target_link_libraries(nwb_loader_missing_filesystem PRIVATE nwb_loader)
add_test(NAME nwb_loader_missing_filesystem COMMAND nwb_loader_missing_filesystem --logport 0)
set_tests_properties(nwb_loader_missing_filesystem PROPERTIES
    PASS_REGULAR_EXPRESSION "Loader: the project must supply an asset filesystem factory"
    FAIL_REGULAR_EXPRESSION "Loader: frame initialized"
    TIMEOUT 30
)
