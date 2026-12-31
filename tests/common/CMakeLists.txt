function(nwb_attach_dispatch_fixture target shader_target shader_root)
    nwb_target_adhd_sources(${target} NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES
        "${PROJECT_SOURCE_DIR}/tests/unit/ecs_graphics/dispatch/headless_runtime.adhd"
        "${PROJECT_SOURCE_DIR}/tests/unit/ecs_graphics/dispatch/shader_library.adhd"
    )
    target_include_directories(${target} PRIVATE "${CMAKE_BINARY_DIR}/tests/unit/ecs_graphics")
    target_compile_definitions(${target} PRIVATE
        NWB_ECS_GRAPHICS_TEST_SHADER_ROOT="${shader_root}"
        NWB_ECS_GRAPHICS_TEST_SHADER_DIR="${CMAKE_BINARY_DIR}/adhd_gen/${shader_target}/${shader_root}"
    )
    add_dependencies(${target} nwb_adhd_gpu_suite_header)
    target_link_libraries(${target} PRIVATE nwb::slang)
endfunction()

nwb_declare_static_library(nwb_test_common)
nwb_target_adhd_sources(nwb_test_common NAMESPACE "NWB::Tests::CommonCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/name_cases.adhd")
nwb_target_adhd_sources(nwb_test_common NAMESPACE "NWB::Tests" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/memory.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/name_symbols.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/backend_allocation.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/asset_fixture_paths.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/input_service_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/threads.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/posix_child.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/process_capture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/value_storage.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gtest_macros.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/test_helpers.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/arena_owner_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/capturing_logger.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/ecs_test_world.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/filesystem_platform.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/filesystem_helpers.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/floating_point_control.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/floating_point_environment_guard.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/font_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/platform_features.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/simd_memory_guard_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/test_context.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/smoke_environment.adhd"
)
nwb_target_adhd_sources(nwb_test_common NAMESPACE "NWB::Tests::Smoke" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/frame_graph_snapshot_validation.adhd"
)
nwb_target_adhd_sources(nwb_test_common NAMESPACE "NWB::UiWidgetTests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/arithmetic_fixture_rows.adhd")
if(WIN32)
    nwb_target_adhd_sources(nwb_test_common NAMESPACE "NWB::Tests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/win32_window_styles.adhd")
endif()
target_link_libraries(nwb_test_common PUBLIC nwb_adhd_googletest nwb_common nwb_alloc PRIVATE nwb_assets_font_types)

if(TARGET nwb_gpu_task)
    nwb_declare_static_library(nwb_test_common_gpu_task)
    nwb_target_adhd_sources(nwb_test_common_gpu_task NAMESPACE "NWB::Tests" SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/gpu_task_test_helpers.adhd"
    )
    target_link_libraries(nwb_test_common_gpu_task PUBLIC nwb_gpu_task nwb_common nwb_alloc)
endif()

if(TARGET nwb_physics)
    nwb_declare_static_library(nwb_test_common_physics)
    nwb_target_adhd_sources(nwb_test_common_physics NAMESPACE "NWB::Tests" SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/physics_mesh_fixture.adhd"
    )
    target_link_libraries(nwb_test_common_physics PUBLIC nwb_physics nwb_common nwb_alloc)
endif()

nwb_declare_static_library(nwb_test_common_audio)
nwb_target_adhd_sources(nwb_test_common_audio NAMESPACE "NWB::Tests::AudioCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/audio_stream.adhd")
target_link_libraries(nwb_test_common_audio PUBLIC nwb_audio)

nwb_declare_static_library(nwb_test_common_timing)
nwb_target_adhd_sources(nwb_test_common_timing NAMESPACE "NWB::Tests::Timing" SOURCES "${CMAKE_CURRENT_LIST_DIR}/timing/*.adhd")
target_link_libraries(nwb_test_common_timing PUBLIC nwb_common nwb_alloc nwb_perf nwb_test_common)

nwb_declare_static_library(nwb_test_common_scenes)
nwb_target_adhd_sources(nwb_test_common_scenes NAMESPACE "NWB::Tests::SceneFixtures" SOURCES "${CMAKE_CURRENT_LIST_DIR}/scenes/*.adhd")
target_link_libraries(nwb_test_common_scenes PUBLIC nwb_common nwb_alloc)
