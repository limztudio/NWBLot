nwb_declare_gtest_executable(nwb_mesh_tests)
nwb_target_adhd_sources(nwb_mesh_tests NAMESPACE "NWB::Tests::SkinningCases" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/skinning_name_cases.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/mesh_suite.adhd"
)
target_link_libraries(nwb_mesh_tests PRIVATE nwb_ecs_mesh_skinning nwb_ecs_skeleton nwb_ecs_mesh nwb_core_mesh nwb_test_common_gpu_task nwb_common nwb_alloc)
if(NWB_BUILD_PIPELINE)
    nwb_declare_gtest_executable(nwb_mesh_cook_tests)
    nwb_target_adhd_sources(nwb_mesh_cook_tests NAMESPACE "NWB::Tests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/solid_*.adhd")
    target_compile_definitions(nwb_mesh_cook_tests PRIVATE NWB_COOK=1)
    target_link_libraries(nwb_mesh_cook_tests PRIVATE nwb_assets_mesh_cook nwb_common nwb_alloc)
endif()
