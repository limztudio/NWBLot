nwb_declare_gtest_executable(nwb_physics_tests)
nwb_target_adhd_sources(nwb_physics_tests NAMESPACE "NWB::Tests::PhysicsCases"
    LOGIC_ROOTS "test=${CMAKE_CURRENT_LIST_DIR}/assets"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/suite.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/physics_*_cases.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/assets/logics/test_physics_fixed_logic.adhd"
)
nwb_target_adhd_sources(nwb_physics_tests NAMESPACE "NWB::Testbed" SOURCES "${PROJECT_SOURCE_DIR}/CoolStuff/Testbed/physics_controls.adhd")
target_link_libraries(nwb_physics_tests PRIVATE nwb_physics nwb_physics_gpu nwb_ecs_physics nwb_ecs_scene nwb_ecs_mesh_soft_body nwb_ecs_mesh_fracture nwb_assets_physics nwb_test_common_physics nwb_common nwb_alloc nwb_cpu_task nwb_ecs)

if(NWB_BUILD_PIPELINE)
    nwb_declare_gtest_executable(nwb_physics_cook_tests)
    nwb_target_adhd_sources(nwb_physics_cook_tests NAMESPACE "NWB::Tests::PhysicsCookCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/cook_suite.adhd")
    target_compile_definitions(nwb_physics_cook_tests PRIVATE NWB_COOK=1)
    nwb_target_link_libraries_whole_archive(nwb_physics_cook_tests nwb_assets_physics_volume_entry)
    target_link_libraries(nwb_physics_cook_tests PRIVATE nwb_assets_physics_cook nwb_assets_cook nwb_physics nwb_common nwb_alloc nwb_cpu_task nwb_ecs)
endif()
