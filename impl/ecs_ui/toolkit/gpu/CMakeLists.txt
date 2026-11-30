nwb_declare_static_library(nwb_ui_gpu)
nwb_target_adhd_sources(nwb_ui_gpu
    NAMESPACE "NWB::Impl::Ui"
    SOURCES
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/binding_slots.adhd"
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/effect_records.adhd"
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/push_constants.adhd"
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/output_push_constants.adhd"
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/glyph_coverage.adhd"
        "${CMAKE_SOURCE_DIR}/impl/ecs_ui/toolkit/gpu/shaders/glyph_sdf.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
    SHADERS
        "${CMAKE_CURRENT_LIST_DIR}/shaders/output_ps.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shaders/output_vs.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shaders/ps.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shaders/vs.adhd"
)
target_link_libraries(nwb_ui_gpu PUBLIC nwb_assets_scene nwb_ui nwb_graphics nwb_assets_texture_loader nwb_assets_texture)
target_link_libraries(nwb_ui_gpu PRIVATE nwb_assets_shader_loader)
