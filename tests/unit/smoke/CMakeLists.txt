nwb_declare_gtest_executable(nwb_presentation_fps_probe_tests)
nwb_target_adhd_sources(nwb_presentation_fps_probe_tests NAMESPACE "NWB::Tests::SmokeFixtures" SOURCES "${CMAKE_CURRENT_LIST_DIR}/presentation_fps_probe_tests.adhd")
target_link_libraries(nwb_presentation_fps_probe_tests PRIVATE nwb_common nwb_test_common_timing)

nwb_declare_gtest_executable(nwb_skinning_benchmark_pose_tests)
nwb_target_adhd_sources(nwb_skinning_benchmark_pose_tests NAMESPACE "NWB::Tests::SmokeFixtures" SOURCES "${CMAKE_CURRENT_LIST_DIR}/skinning_benchmark_pose_tests.adhd")
target_link_libraries(nwb_skinning_benchmark_pose_tests PRIVATE nwb_ecs_skeleton nwb_ecs nwb_common nwb_alloc nwb_test_common_scenes)

nwb_declare_gtest_executable(nwb_csg_shadow_mode_tests)
nwb_target_adhd_sources(nwb_csg_shadow_mode_tests NAMESPACE "NWB::Tests::SmokeFixtures" SOURCES "${CMAKE_CURRENT_LIST_DIR}/csg_shadow_mode_tests.adhd")
target_link_libraries(nwb_csg_shadow_mode_tests PRIVATE nwb_common nwb_alloc nwb_test_common_scenes)

nwb_add_python_unit(nwb_stress_timing_unit "${PROJECT_SOURCE_DIR}/tests/smoke" "test_*.py")
