file(GLOB _nwb_ui_gpu_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
list(REMOVE_ITEM _nwb_ui_gpu_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/output_ps.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/output_vs.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/ps.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/vs.adhd"
)
nwb_declare_static_library(nwb_ui_gpu)
nwb_target_adhd_sources(nwb_ui_gpu
    NAMESPACE "NWB::Impl::Ui"
    SOURCES
        ${_nwb_ui_gpu_adhd_sources}
    SHADERS
        "${CMAKE_CURRENT_LIST_DIR}/output_ps.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/output_vs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/ps.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/vs.adhd"
)
unset(_nwb_ui_gpu_adhd_sources)
target_link_libraries(nwb_ui_gpu PUBLIC nwb_assets_scene nwb_ui nwb_graphics nwb_assets_texture_loader nwb_assets_texture)
target_link_libraries(nwb_ui_gpu PRIVATE nwb_assets_shader_loader)
