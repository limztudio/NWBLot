set(NWB_ADHD_EXCLUDE_FROM_SHADER_DISCOVERY ON)

if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

nwb_declare_static_library(nwb_test_common_names)
nwb_target_adhd_sources(nwb_test_common_names NAMESPACE "NWB::Tests::CommonCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/common/name_cases.adhd")
nwb_target_adhd_sources(nwb_test_common_names NAMESPACE "NWB::Tests" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/common/memory.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/name_symbols.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/backend_allocation.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/integration/asset_fixture_paths.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/input_service_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/threads.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/posix_child.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/process_capture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/value_storage.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/gtest_macros.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/test_helpers.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/arena_owner_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/capturing_logger.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/ecs_test_world.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/filesystem_platform.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/filesystem_helpers.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/floating_point_control.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/floating_point_environment_guard.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/font_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/platform_features.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/simd_memory_guard_fixture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/common/test_context.adhd"
)
nwb_target_adhd_sources(nwb_test_common_names NAMESPACE "NWB::Tests::Smoke" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/common/frame_graph_snapshot_validation.adhd"
)
nwb_target_adhd_sources(nwb_test_common_names NAMESPACE "NWB::UiWidgetTests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/unit/ui/arithmetic_fixture_rows.adhd")
if(WIN32)
    nwb_target_adhd_sources(nwb_test_common_names NAMESPACE "NWB::Tests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/common/win32_window_styles.adhd")
endif()
target_link_libraries(nwb_test_common_names PUBLIC nwb_adhd_googletest nwb_common nwb_alloc PRIVATE nwb_assets_font_types)

if(TARGET nwb_gpu_task)
    nwb_declare_static_library(nwb_test_common_gpu_task)
    nwb_target_adhd_sources(nwb_test_common_gpu_task NAMESPACE "NWB::Tests" SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/common/gpu_task_test_helpers.adhd"
    )
    target_link_libraries(nwb_test_common_gpu_task PUBLIC nwb_gpu_task nwb_common nwb_alloc)
endif()

if(TARGET nwb_physics)
    nwb_declare_static_library(nwb_test_common_physics)
    nwb_target_adhd_sources(nwb_test_common_physics NAMESPACE "NWB::Tests" SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/common/physics_mesh_fixture.adhd"
    )
    target_link_libraries(nwb_test_common_physics PUBLIC nwb_physics nwb_common nwb_alloc)
endif()

nwb_declare_static_library(nwb_test_common_audio)
nwb_target_adhd_sources(nwb_test_common_audio NAMESPACE "NWB::Tests::AudioCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/common/audio_stream.adhd")
target_link_libraries(nwb_test_common_audio PUBLIC nwb_audio)

function(nwb_declare_gtest_executable target)
    nwb_declare_executable(${target})
    target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/tests/common/gtest_entry.cpp")
    nwb_target_adhd_sources(${target} NAMESPACE "NWB::Tests::GTestMain" SOURCES "${CMAKE_SOURCE_DIR}/tests/common/gtest_nwb_main.adhd")
    target_link_libraries(${target} PRIVATE nwb_common nwb_alloc nwb_test_common_names)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(NWB_TEST_SKIP_RETURN_CODE 77)
set(NWB_TEST_DISPLAY_RESOURCE_LOCK nwb_display)

add_subdirectory(unit)
add_subdirectory(integration)
add_subdirectory(smoke)
add_subdirectory(name_symbols)
add_subdirectory(performance)
