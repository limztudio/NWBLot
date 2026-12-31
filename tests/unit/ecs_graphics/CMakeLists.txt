nwb_declare_gtest_executable(nwb_ecs_graphics_tests)
file(GLOB _nwb_ecs_graphics_test_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
file(GLOB _nwb_dispatch_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/dispatch/*.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/dispatch/*.h"
)
file(RELATIVE_PATH _nwb_dispatch_root "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_LIST_DIR}/dispatch")
set(_nwb_dispatch_generated "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/${_nwb_dispatch_root}")
target_compile_definitions(nwb_ecs_graphics_tests PRIVATE
    NWB_ECS_GRAPHICS_TEST_SHADER_ROOT="${_nwb_dispatch_root}"
    NWB_ECS_GRAPHICS_TEST_SHADER_DIR="${_nwb_dispatch_generated}"
)
unset(_nwb_dispatch_root)

set(_nwb_ecs_graphics_shader_sources)
foreach(_nwb_dispatch_source IN LISTS _nwb_dispatch_sources)
    if(_nwb_dispatch_source MATCHES "/(gpu_[^/]+[.]adhd)$")
        nwb_skip_unity_build_sources("${_nwb_dispatch_generated}/${CMAKE_MATCH_1}.cpp")
        list(APPEND _nwb_ecs_graphics_shader_sources "${_nwb_dispatch_source}")
    elseif(_nwb_dispatch_source MATCHES "[.]adhd$")
        list(APPEND _nwb_ecs_graphics_test_adhd_sources "${_nwb_dispatch_source}")
    endif()
endforeach()
unset(_nwb_dispatch_generated)
nwb_target_adhd_sources(nwb_ecs_graphics_tests NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES ${_nwb_ecs_graphics_test_adhd_sources})
nwb_target_adhd_sources(nwb_ecs_graphics_tests EMIT_SLANG NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES ${_nwb_ecs_graphics_shader_sources})
unset(_nwb_ecs_graphics_test_adhd_sources)
set(_nwb_suite_generator "${PROJECT_SOURCE_DIR}/tests/integration/adhd_gpu_suite.py")
set(_nwb_suite_header "${CMAKE_CURRENT_BINARY_DIR}/adhd_gpu_suite.h")
add_custom_command(
    OUTPUT "${_nwb_suite_header}"
    COMMAND "${Python3_EXECUTABLE}" "${_nwb_suite_generator}" "${_nwb_suite_header}"
    DEPENDS "${_nwb_suite_generator}" ${_nwb_dispatch_sources}
    VERBATIM
)
unset(_nwb_dispatch_sources)
unset(_nwb_ecs_graphics_shader_sources)
add_custom_target(nwb_adhd_gpu_suite_header DEPENDS "${_nwb_suite_header}")
add_dependencies(nwb_ecs_graphics_tests nwb_adhd_gpu_suite_header)
target_include_directories(nwb_ecs_graphics_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(nwb_ecs_graphics_tests PRIVATE nwb_gpu_dispatch nwb_ecs_mesh_skinning nwb_ecs_skeleton nwb_ecs_scene nwb_ecs_mesh nwb_ecs_render nwb_test_common_gpu_task nwb_common nwb_alloc nwb::slang)

set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/optical_bounds_cases.adhd.cpp"
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/ecs_graphics_mesh_and_optics_cases.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)

nwb_add_python_unit(nwb_adhd_gpu_hardware_unit "${PROJECT_SOURCE_DIR}/tests" "test_adhd_gpu_hardware.py")
