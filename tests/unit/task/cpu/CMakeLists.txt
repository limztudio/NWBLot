nwb_declare_adhd_binding(nwb_cpu_task_test_submission NAMESPACE "NWB::Tests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/sdk/submission.adhd")
target_link_libraries(nwb_cpu_task_test_submission PUBLIC nwb_cpu_task)

nwb_declare_static_library(nwb_cpu_task_cleanup_case_types)
nwb_target_adhd_sources(nwb_cpu_task_cleanup_case_types NAMESPACE "CpuTaskCleanupFailureTests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/cleanup_case_types.adhd")

nwb_declare_gtest_executable(nwb_cpu_task_tests)
nwb_target_adhd_sources(nwb_cpu_task_tests NAMESPACE "CpuTaskSchedulerTestSupport" SOURCES "${CMAKE_CURRENT_LIST_DIR}/scheduler_test_config.adhd")
nwb_target_adhd_sources(nwb_cpu_task_tests NAMESPACE "NWB::Tests::CpuTaskSuite" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/cpu_task_*.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/suite.adhd"
)
target_link_libraries(nwb_cpu_task_tests PRIVATE nwb_cpu_task_test_submission nwb_common nwb_cpu_task_cleanup_case_types nwb_perf nwb_loader_runtime_constants)

set(_nwb_cpu_task_tests_timeout_seconds 120)
set_tests_properties(nwb_cpu_task_tests PROPERTIES TIMEOUT ${_nwb_cpu_task_tests_timeout_seconds})
unset(_nwb_cpu_task_tests_timeout_seconds)
