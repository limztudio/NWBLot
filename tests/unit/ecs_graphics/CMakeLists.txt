nwb_declare_gtest_executable(nwb_ecs_graphics_tests)
file(GLOB _nwb_ecs_graphics_test_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
set(_nwb_ecs_graphics_shader_sources
    "${CMAKE_CURRENT_LIST_DIR}/gpu_kernel_dispatcher_cases.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_numeric_parity_cases.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dispatch_calibration.adhd"
)
list(REMOVE_ITEM _nwb_ecs_graphics_test_adhd_sources ${_nwb_ecs_graphics_shader_sources})
nwb_target_adhd_sources(nwb_ecs_graphics_tests NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES ${_nwb_ecs_graphics_test_adhd_sources})
nwb_target_adhd_sources(nwb_ecs_graphics_tests EMIT_SLANG NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES ${_nwb_ecs_graphics_shader_sources})
unset(_nwb_ecs_graphics_test_adhd_sources)
set(_nwb_suite_generator "${PROJECT_SOURCE_DIR}/tests/integration/adhd_gpu_suite.py")
set(_nwb_suite_header "${CMAKE_CURRENT_BINARY_DIR}/adhd_gpu_suite.h")
add_custom_command(
    OUTPUT "${_nwb_suite_header}"
    COMMAND "${Python3_EXECUTABLE}" "${_nwb_suite_generator}" "${_nwb_suite_header}"
    DEPENDS "${_nwb_suite_generator}" ${_nwb_ecs_graphics_shader_sources}
        "${CMAKE_CURRENT_LIST_DIR}/hot_reload_test_helpers.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/hot_reload_test_helpers.h"
    VERBATIM
)
unset(_nwb_ecs_graphics_shader_sources)
target_sources(nwb_ecs_graphics_tests PRIVATE "${_nwb_suite_header}")
target_include_directories(nwb_ecs_graphics_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(nwb_ecs_graphics_tests PRIVATE
    NWB_ECS_GRAPHICS_TEST_SHADER_DIR="${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics"
)
target_link_libraries(nwb_ecs_graphics_tests PRIVATE nwb_assets_shader_loader nwb_ecs_mesh_skinning nwb_ecs_skeleton nwb_ecs_scene nwb_ecs_mesh nwb_ecs_render nwb_test_common_gpu_task nwb_common nwb_alloc nwb::slang)

set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/optical_bounds_cases.adhd.cpp"
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/ecs_graphics_mesh_and_optics_cases.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)
