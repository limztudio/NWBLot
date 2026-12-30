nwb_declare_gtest_executable(nwb_particle_tests)
nwb_target_adhd_sources(nwb_particle_tests EMIT_SLANG NAMESPACE "NWB::Tests::Particles" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_particle_tests PRIVATE nwb_ecs_particles)
