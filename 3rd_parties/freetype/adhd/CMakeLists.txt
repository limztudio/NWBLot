nwb_declare_adhd_binding(nwb_adhd_freetype NAMESPACE "NWB::Bindings::FreeType" SOURCES "${CMAKE_CURRENT_LIST_DIR}/freetype.adhd")
target_link_libraries(nwb_adhd_freetype PUBLIC nwb_alloc nwb::freetype)
