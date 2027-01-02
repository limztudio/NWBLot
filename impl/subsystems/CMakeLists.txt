nwb_declare_static_library(nwb_subsystem_audio)
nwb_target_adhd_sources(nwb_subsystem_audio NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/audio.adhd")
target_link_libraries(nwb_subsystem_audio PUBLIC nwb_ecs_audio nwb_frame)

nwb_declare_static_library(nwb_subsystem_mesh)
nwb_target_adhd_sources(nwb_subsystem_mesh
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/mesh.adhd"
)
target_link_libraries(nwb_subsystem_mesh PUBLIC
    nwb_ecs
    nwb_ecs_mesh
    nwb_ecs_model
    nwb_ecs_model_renderer
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_renderer)
nwb_target_adhd_sources(nwb_subsystem_renderer
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/renderer.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/deferred.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/bvh.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/shadow.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/gi.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/reflection.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/transparent.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/refractive.adhd"
)
target_link_libraries(nwb_subsystem_renderer PUBLIC
    nwb_ecs
    nwb_ecs_render
    nwb_assets_sampler
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_skinning)
nwb_target_adhd_sources(nwb_subsystem_skinning
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/skinning.adhd"
)
target_link_libraries(nwb_subsystem_skinning PUBLIC
    nwb_ecs
    nwb_ecs_mesh
    nwb_ecs_mesh_skinning
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_animation)
nwb_target_adhd_sources(nwb_subsystem_animation
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/animation.adhd"
)
target_link_libraries(nwb_subsystem_animation PUBLIC
    nwb_ecs
    nwb_ecs_animation
    nwb_ecs_model
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_particles)
nwb_target_adhd_sources(nwb_subsystem_particles NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/particles.adhd")
target_link_libraries(nwb_subsystem_particles PUBLIC nwb_particle_render nwb_frame)

nwb_declare_static_library(nwb_subsystem_physics)
nwb_target_adhd_sources(nwb_subsystem_physics
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/physics.adhd"
)
target_link_libraries(nwb_subsystem_physics PUBLIC
    nwb_ecs
    nwb_ecs_mesh
    nwb_ecs_mesh_soft_body
    nwb_ecs_physics
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_ui)
nwb_target_adhd_sources(nwb_subsystem_ui
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/ui.adhd"
)
target_link_libraries(nwb_subsystem_ui PUBLIC
    nwb_ecs
    nwb_ecs_ui
    nwb_assets_font_atlas
    nwb_assets_ui_skin
    nwb_assets_scene
    nwb_frame
)

nwb_declare_static_library(nwb_subsystem_csg)
nwb_target_adhd_sources(nwb_subsystem_csg
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/csg.adhd"
)
target_link_libraries(nwb_subsystem_csg PUBLIC
    nwb_ecs
    nwb_assets_scene
)
