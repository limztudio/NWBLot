function(nwb_particle_test_target target shader_target shader_root)
    nwb_declare_gtest_executable(${target})
    nwb_target_adhd_sources(${target} EMIT_SLANG NAMESPACE "NWB::Tests::Particles" SOURCES ${ARGN})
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
    target_link_libraries(${target} PRIVATE nwb_ecs_particles nwb::slang)
endfunction()

nwb_particle_test_target(nwb_particle_tests nwb_particle_tests tests/unit/particles "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
nwb_target_adhd_sources(nwb_particle_tests NAMESPACE "NWB::Testbed" SOURCES "${PROJECT_SOURCE_DIR}/CoolStuff/Testbed/subsystems/testbed_particles.adhd")
target_link_libraries(nwb_particle_tests PRIVATE nwb_assets_particles)
nwb_particle_test_target(nwb_particle_draw_tests nwb_particle_render impl/ecs_particles/render "${CMAKE_CURRENT_LIST_DIR}/render/*.adhd")
target_link_libraries(nwb_particle_draw_tests PRIVATE nwb_particle_render)
