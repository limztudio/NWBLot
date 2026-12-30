nwb_declare_static_library(nwb_ecs_particles)
nwb_target_adhd_sources(nwb_ecs_particles NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_ecs_particles PUBLIC nwb_particles nwb_ecs_scene)
