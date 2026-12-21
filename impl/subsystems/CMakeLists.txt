nwb_declare_static_library(nwb_subsystems)
nwb_target_adhd_sources(nwb_subsystems
    NAMESPACE "NWB::Impl"
    SUBSYSTEM_ROOTS "engine/subsystems=${CMAKE_CURRENT_LIST_DIR}"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_link_libraries(nwb_subsystems PUBLIC
    nwb_ecs
    nwb_assets
    nwb_assets_sampler
    nwb_assets_csg
    nwb_assets_font_atlas
    nwb_assets_ui_skin
)
