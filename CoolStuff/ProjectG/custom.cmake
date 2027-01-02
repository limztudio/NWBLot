set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_CANDIDATE_FILES
    "${CMAKE_CURRENT_LIST_DIR}/assets/shaders/curved_ms.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/assets/shaders/project_g_ps.adhd"
)
nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_LIST_DIR}/assets/shaders")
nwb_target_adhd_sources(project_g NO_SHADERS NAMESPACE "NWB::Projects::ProjectG" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/shaders/project_g_surface.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/shaders/project_g_sky_param.adhd"
)

if(TARGET nwb_crash_handler)
    add_custom_command(TARGET project_g POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:nwb_crash_handler>"
            "$<TARGET_FILE_DIR:project_g>/$<TARGET_FILE_NAME:nwb_crash_handler>"
        COMMENT "Copying crash_handler next to project_g"
        VERBATIM
    )
endif()
