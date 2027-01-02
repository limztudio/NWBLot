if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

nwb_declare_executable(testbed)
file(GLOB _nwb_testbed_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")
nwb_target_adhd_sources(testbed NAMESPACE "NWB::Testbed" SOURCES ${_nwb_testbed_adhd_sources})
unset(_nwb_testbed_adhd_sources)
set_target_properties(testbed PROPERTIES WIN32_EXECUTABLE ON VS_DEBUGGER_WORKING_DIRECTORY "${NWB_OUTPUT_ROOT}/$<CONFIG>")
nwb_target_link_libraries_whole_archive(testbed
    nwb_fs_volume
    nwb_assets_mesh nwb_assets_skeleton nwb_assets_animation nwb_assets_animation_components nwb_assets_model nwb_assets_material nwb_assets_shader nwb_assets_texture nwb_assets_ui_skin
    nwb_assets_audio nwb_assets_font nwb_assets_font_atlas nwb_assets_sampler
    nwb_subsystem_audio nwb_subsystem_mesh nwb_subsystem_renderer nwb_subsystem_skinning nwb_subsystem_animation nwb_subsystem_physics nwb_subsystem_ui nwb_subsystem_particles
    nwb_assets_scene nwb_assets_graphics nwb_assets_physics nwb_assets_particles
)
target_link_libraries(testbed PRIVATE nwb_common nwb_alloc nwb_audio_effects nwb_loader nwb_ecs_scene nwb_ecs_mesh nwb_ecs_skeleton nwb_ecs_animation nwb_ecs_model nwb_ecs_mesh_skinning nwb_ecs_mesh_soft_body nwb_ecs_render nwb_ecs_model_renderer nwb_ecs_physics nwb_particle_physics nwb_ecs_ui nwb_ui_widgets)

nwb_enable_shader_hot_reload(testbed)
nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}")
nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}/shaders")

nwb_copy_aftermath_runtime(testbed)

if(TARGET nwb_logserver)
    add_dependencies(testbed nwb_logserver)
endif()

if(TARGET nwb_asset_builder)
    file(GLOB_RECURSE _nwb_testbed_asset_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${PROJECT_SOURCE_DIR}/impl/assets/*" "${PROJECT_SOURCE_DIR}/CoolStuff/Testbed/assets/*")
    file(GLOB_RECURSE _nwb_testbed_logic_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd")
    file(GLOB_RECURSE _nwb_testbed_subsystem_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${PROJECT_SOURCE_DIR}/impl/subsystems/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")
    file(GLOB_RECURSE _nwb_testbed_shader_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${PROJECT_SOURCE_DIR}/impl/shaders/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/shaders/*.adhd")

    set(_nwb_testbed_asset_stamp "${NWB_OUTPUT_ROOT}/$<CONFIG>/res/.nwb_testbed_assets.stamp")
    add_custom_command(OUTPUT "${_nwb_testbed_asset_stamp}" COMMAND "${CMAKE_COMMAND}" -E make_directory "${NWB_OUTPUT_ROOT}/$<CONFIG>/res" COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/pipeline/launch.py" --skip-build
            --tool-directory "$<COMMAND_CONFIG:$<TARGET_FILE_DIR:nwb_asset_builder>>" --repo-root "${PROJECT_SOURCE_DIR}" --asset-root "impl/assets" --asset-root "CoolStuff/Testbed/assets"
            --logic-root "CoolStuff/Testbed/logics"
            --subsystem-root "impl/subsystems" --subsystem-root "CoolStuff/Testbed/subsystems"
            --shader-root "impl/shaders" --shader-root "CoolStuff/Testbed/shaders"
            --shader-list "${CMAKE_BINARY_DIR}/adhd_shaders.list" --filesystem volume --output "${NWB_OUTPUT_ROOT}/$<CONFIG>/res"
            --configuration "$<OUTPUT_CONFIG:$<IF:$<CONFIG:tooldbg>,dbg,$<CONFIG>>>" --depfile "${_nwb_testbed_asset_stamp}.d" --depfile-target "${_nwb_testbed_asset_stamp}" COMMAND "${CMAKE_COMMAND}" -E touch "${_nwb_testbed_asset_stamp}"
            DEPFILE "${_nwb_testbed_asset_stamp}.d"
            DEPENDS nwb_dependency_computer nwb_asset_builder nwb_asset_gatherer
            "${PROJECT_SOURCE_DIR}/pipeline/launch.py" "${CMAKE_BINARY_DIR}/adhd_shaders.list" ${_nwb_testbed_asset_inputs} ${_nwb_testbed_logic_inputs} ${_nwb_testbed_subsystem_inputs} ${_nwb_testbed_shader_inputs} WORKING_DIRECTORY "${NWB_OUTPUT_ROOT}/$<CONFIG>" COMMENT "Cooking NWB graphics assets for $<CONFIG>..." VERBATIM USES_TERMINAL)
    add_custom_target(nwb_testbed_assets DEPENDS "${_nwb_testbed_asset_stamp}")
    set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_LIST_CONSUMERS nwb_testbed_assets)
    add_dependencies(testbed nwb_testbed_assets)
    unset(_nwb_testbed_asset_stamp)
    unset(_nwb_testbed_asset_inputs)
    unset(_nwb_testbed_logic_inputs)
    unset(_nwb_testbed_subsystem_inputs)
    unset(_nwb_testbed_shader_inputs)
endif()
