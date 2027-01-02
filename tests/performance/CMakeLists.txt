add_subdirectory(particles)

nwb_declare_executable(nwb_physics_benchmark)
set_target_properties(nwb_physics_benchmark PROPERTIES EXCLUDE_FROM_ALL TRUE)
nwb_target_adhd_sources(nwb_physics_benchmark NAMESPACE "NWB::Tests::PhysicsPerformance" SOURCES "${CMAKE_CURRENT_LIST_DIR}/physics/benchmark.adhd")
target_link_libraries(nwb_physics_benchmark PRIVATE nwb_physics nwb_tool_cli)
nwb_target_console_entry(nwb_physics_benchmark "tests/performance/physics/benchmark.adhd.h" "NWB::Tests::PhysicsPerformance::RunConsole" "physics_benchmark" "1")

nwb_declare_executable(nwb_audio_benchmark)
set_target_properties(nwb_audio_benchmark PROPERTIES EXCLUDE_FROM_ALL TRUE)
nwb_target_adhd_sources(nwb_audio_benchmark NAMESPACE "NWB::Tests::AudioCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/audio/benchmark.adhd")
target_link_libraries(nwb_audio_benchmark PRIVATE nwb_test_common_audio nwb_audio_acoustics nwb_tool_cli nwb_cpu_task)
nwb_target_console_entry(nwb_audio_benchmark "tests/performance/audio/benchmark.adhd.h" "NWB::Tests::AudioCases::RunConsole" "audio_benchmark" "1")

option(NWB_BUILD_UI_INPUT_BENCHMARK "Build opt-in public UI input CPU benchmark" OFF)

if(NWB_BUILD_UI_INPUT_BENCHMARK)
    nwb_declare_executable(nwb_ui_input_benchmark)
    nwb_target_adhd_sources(nwb_ui_input_benchmark NAMESPACE "NWB::Tests::UiInputBenchmarkCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/ui_input/*.adhd")
    target_sources(nwb_ui_input_benchmark PRIVATE "${CMAKE_CURRENT_LIST_DIR}/ui_input/entry.cpp")
    target_link_libraries(nwb_ui_input_benchmark PRIVATE nwb_ui_widgets nwb_ecs_ui nwb_ui nwb_common nwb_alloc nwb_tool_cli nwb_test_common)
endif()

option(NWB_BUILD_SIMD_BENCHMARKS "Build opt-in SIMD microbenchmarks" OFF)

if(NWB_BUILD_SIMD_BENCHMARKS)
    add_subdirectory(simd_optimization)
endif()
