nwb_declare_gtest_executable(nwb_particle_tests)
nwb_target_adhd_sources(nwb_particle_tests EMIT_SLANG NAMESPACE "NWB::Tests::Particles" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
nwb_target_adhd_sources(nwb_particle_tests NAMESPACE "NWB::Tests::EcsGraphicsCases" SOURCES
    "${PROJECT_SOURCE_DIR}/tests/unit/ecs_graphics/dispatch/headless_runtime.adhd"
    "${PROJECT_SOURCE_DIR}/tests/unit/ecs_graphics/dispatch/shader_library.adhd"
)
target_include_directories(nwb_particle_tests PRIVATE "${CMAKE_BINARY_DIR}/tests/unit/ecs_graphics")
target_compile_definitions(nwb_particle_tests PRIVATE
    NWB_ECS_GRAPHICS_TEST_SHADER_ROOT="tests/unit/particles"
    NWB_ECS_GRAPHICS_TEST_SHADER_DIR="${CMAKE_BINARY_DIR}/adhd_gen/nwb_particle_tests/tests/unit/particles"
)
add_dependencies(nwb_particle_tests nwb_adhd_gpu_suite_header)
target_link_libraries(nwb_particle_tests PRIVATE nwb_ecs_particles nwb::slang)
