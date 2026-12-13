nwb_declare_gtest_executable(nwb_ecs_graphics_tests)
file(GLOB _nwb_ecs_graphics_test_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
list(REMOVE_ITEM _nwb_ecs_graphics_test_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/gpu_kernel_dispatcher_cases.adhd"
)
nwb_target_adhd_sources(nwb_ecs_graphics_tests NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES ${_nwb_ecs_graphics_test_adhd_sources})
nwb_target_adhd_sources(nwb_ecs_graphics_tests EMIT_SLANG NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/gpu_kernel_dispatcher_cases.adhd")
unset(_nwb_ecs_graphics_test_adhd_sources)
target_compile_definitions(nwb_ecs_graphics_tests PRIVATE
    NWB_ECS_GRAPHICS_TEST_SLANGI_PATH="${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/gpu_kernel_dispatcher_cases.adhd.slangi"
)
target_link_libraries(nwb_ecs_graphics_tests PRIVATE nwb_assets_shader_loader nwb_ecs_mesh_skinning nwb_ecs_skeleton nwb_ecs_scene nwb_ecs_mesh nwb_ecs_render nwb_test_common_gpu_task nwb_common nwb_alloc nwb::slang)

set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/optical_bounds_cases.adhd.cpp"
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_ecs_graphics_tests/tests/unit/ecs_graphics/ecs_graphics_mesh_and_optics_cases.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)
