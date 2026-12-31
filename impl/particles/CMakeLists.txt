nwb_declare_static_library(nwb_particles)
nwb_target_adhd_sources(nwb_particles EMIT_SLANG NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_particles PUBLIC nwb_impl_graphics_common nwb_gpu_dispatch)
