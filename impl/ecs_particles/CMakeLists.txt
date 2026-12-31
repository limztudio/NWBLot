nwb_declare_static_library(nwb_ecs_particles_components)
nwb_target_adhd_sources(nwb_ecs_particles_components NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/components.adhd")
target_link_libraries(nwb_ecs_particles_components PUBLIC nwb_ecs)

nwb_declare_static_library(nwb_ecs_particles)
nwb_target_adhd_sources(nwb_ecs_particles NAMESPACE "NWB::Impl" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/batch.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/interaction.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/system.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/system_update.adhd"
)
target_link_libraries(nwb_ecs_particles PUBLIC nwb_particles nwb_ecs_particles_components nwb_ecs_scene)

nwb_declare_static_library(nwb_particle_physics)
nwb_target_adhd_sources(nwb_particle_physics NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/physics.adhd")
target_link_libraries(nwb_particle_physics PUBLIC nwb_ecs_particles nwb_ecs_physics)
