add_test(NAME nwb_filesystem_discovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/discovery_tests.py" "${CMAKE_COMMAND}" "${CMAKE_GENERATOR}" "${PROJECT_SOURCE_DIR}")
set_tests_properties(nwb_filesystem_discovery PROPERTIES TIMEOUT 60)

nwb_configure_filesystems(nwb_fixture "NWB::Tests" _gather)
nwb_declare_asset_gatherer(nwb_project_asset_gatherer ${_gather})
add_test(NAME nwb_project_asset_gatherer_cli COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/project_cli_tests.py" "$<TARGET_FILE:nwb_project_asset_gatherer>")
set_tests_properties(nwb_project_asset_gatherer_cli PROPERTIES TIMEOUT 60)

nwb_declare_asset_gatherer(nwb_asset_gatherer_missing_filesystem)
add_test(NAME nwb_asset_gatherer_missing_filesystem COMMAND nwb_asset_gatherer_missing_filesystem --input missing.nwba --output "${CMAKE_CURRENT_BINARY_DIR}/unregistered")
set_tests_properties(nwb_asset_gatherer_missing_filesystem PROPERTIES
    PASS_REGULAR_EXPRESSION "AssetGatherer: no output filesystem is registered"
    TIMEOUT 30
)
