nwb_declare_gtest_executable(nwb_ecs_scene_tests)
nwb_target_adhd_sources(nwb_ecs_scene_tests NAMESPACE "NWB::Tests::SceneAssetCases"
    LOGIC_ROOTS "test/logics=${CMAKE_CURRENT_LIST_DIR}/logics"
    SUBSYSTEM_ROOTS "test/subsystems=${CMAKE_CURRENT_LIST_DIR}/subsystems"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/name_cases.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/suite.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/logic_cases.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/logics/test_types_helper.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/logics/test_counter_logic.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/logics/test_fixed_logic.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/test_subsystem_helpers.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/test_parent_subsystem.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/test_child_subsystem.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/test_cycle_a_subsystem.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/subsystems/test_cycle_b_subsystem.adhd"
)
nwb_target_adhd_sources(nwb_ecs_scene_tests NAMESPACE "NWB::Testbed" SOURCES "${PROJECT_SOURCE_DIR}/CoolStuff/Testbed/fly_camera_motion.adhd")
nwb_target_link_libraries_whole_archive(nwb_ecs_scene_tests
    nwb_assets_graphics
    nwb_assets_mesh
    nwb_assets_ui_skin
    nwb_subsystems
    nwb_assets_scene
)
target_link_libraries(nwb_ecs_scene_tests PRIVATE
    nwb_ecs_scene
    nwb_input
    nwb_assets
    nwb_ecs
    nwb_common
    nwb_alloc
)

if(NWB_BUILD_PIPELINE)
    nwb_declare_gtest_executable(nwb_ecs_scene_cook_tests)
    nwb_target_adhd_sources(nwb_ecs_scene_cook_tests NAMESPACE "NWB::Tests::SceneCookCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/cook_suite.adhd")
    target_compile_definitions(nwb_ecs_scene_cook_tests PRIVATE NWB_COOK=1 NWB_REPO_ROOT="${CMAKE_SOURCE_DIR}" NWB_TEST_SCENE_DIR="${CMAKE_CURRENT_LIST_DIR}")
    nwb_target_link_libraries_whole_archive(nwb_ecs_scene_cook_tests nwb_assets_scene_volume_entry nwb_assets_bunch_cook)
    target_link_libraries(nwb_ecs_scene_cook_tests PRIVATE
        nwb_assets_scene_cook
        nwb_assets_cook
        nwb_ecs_scene
        nwb_assets
        nwb_ecs
        nwb_common
        nwb_alloc
        nwb_cpu_task
    )
endif()
