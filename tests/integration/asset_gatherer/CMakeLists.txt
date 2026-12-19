set(NWB_ADHD_HEADER_BUNDLE "")
nwb_declare_static_library(nwb_project_gather_filesystem)
nwb_target_adhd_sources(nwb_project_gather_filesystem NAMESPACE "NWB::Tests::ProjectStorage" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/project_filesystem.adhd")
target_link_libraries(nwb_project_gather_filesystem PRIVATE nwb_assets_volume_cook)
target_compile_definitions(nwb_project_gather_filesystem PRIVATE NWB_COOK=1)

nwb_declare_asset_gatherer(nwb_project_asset_gatherer nwb_project_gather_filesystem)
add_test(NAME nwb_project_asset_gatherer_cli COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/project_cli_tests.py" "$<TARGET_FILE:nwb_project_asset_gatherer>")
set_tests_properties(nwb_project_asset_gatherer_cli PROPERTIES TIMEOUT 60)

nwb_declare_asset_gatherer(nwb_asset_gatherer_missing_filesystem)
add_test(NAME nwb_asset_gatherer_missing_filesystem COMMAND nwb_asset_gatherer_missing_filesystem --input missing.nwba --output "${CMAKE_CURRENT_BINARY_DIR}/unregistered")
set_tests_properties(nwb_asset_gatherer_missing_filesystem PROPERTIES
    PASS_REGULAR_EXPRESSION "AssetGatherer: no output filesystem is registered"
    TIMEOUT 30
)
