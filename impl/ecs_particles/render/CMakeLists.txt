nwb_declare_static_library(nwb_particle_render)
nwb_target_adhd_sources(nwb_particle_render EMIT_SLANG NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_particle_render PUBLIC nwb_ecs_particles nwb_ecs_render nwb_assets_mesh_types)
