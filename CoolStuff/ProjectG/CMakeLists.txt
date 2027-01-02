if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

nwb_declare_executable(project_g)
file(GLOB_RECURSE _nwb_project_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")
nwb_target_adhd_sources(project_g NAMESPACE "NWB::Projects::ProjectG" SOURCES ${_nwb_project_adhd_sources})
unset(_nwb_project_adhd_sources)
file(GLOB_RECURSE _nwb_project_native_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/source/*.c" "${CMAKE_CURRENT_LIST_DIR}/source/*.cc" "${CMAKE_CURRENT_LIST_DIR}/source/*.cxx" "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp")
if(_nwb_project_native_sources)
    target_sources(project_g PRIVATE ${_nwb_project_native_sources})
    target_include_directories(project_g PRIVATE "${CMAKE_CURRENT_LIST_DIR}/source")
endif()
unset(_nwb_project_native_sources)
set(_nwb_project_runtime_root "${NWB_OUTPUT_ROOT}/$<CONFIG>/project_g")
foreach(_nwb_cfg IN LISTS NWB_BUILD_CONFIGURATIONS)
    string(TOUPPER "${_nwb_cfg}" _nwb_cfg_upper)
    set_target_properties(project_g PROPERTIES "RUNTIME_OUTPUT_DIRECTORY_${_nwb_cfg_upper}" "${NWB_OUTPUT_ROOT}/${_nwb_cfg}/project_g")
endforeach()
unset(_nwb_cfg)
unset(_nwb_cfg_upper)
set_target_properties(project_g PROPERTIES WIN32_EXECUTABLE ON VS_DEBUGGER_WORKING_DIRECTORY "${_nwb_project_runtime_root}")
if(NOT WIN32)
    set_target_properties(project_g PROPERTIES BUILD_RPATH "$ORIGIN:$ORIGIN/..")
endif()
set(_nwb_project_whole_archive_libs
    nwb_assets_material
    nwb_assets_shader
    nwb_assets_texture
    nwb_assets_sampler
    nwb_assets_graphics
    nwb_subsystem_renderer
    nwb_assets_mesh
    nwb_assets_model
    nwb_subsystem_mesh
    nwb_assets_skeleton
    nwb_subsystem_skinning
    nwb_assets_physics
    nwb_subsystem_physics
    nwb_assets_scene
)
if("volume" STREQUAL "volume")
    list(PREPEND _nwb_project_whole_archive_libs nwb_fs_volume)
else()
    get_property(_nwb_project_filesystems GLOBAL PROPERTY "_NWB_PROJECT_FILESYSTEMS_${CMAKE_CURRENT_SOURCE_DIR}")
    set(_nwb_project_fs_target "")
    foreach(_nwb_fs_candidate IN LISTS _nwb_project_filesystems)
        if(_nwb_fs_candidate MATCHES "_fs_volume$")
            set(_nwb_project_fs_target "${_nwb_fs_candidate}")
            break()
        endif()
    endforeach()
    if(_nwb_project_fs_target)
        list(PREPEND _nwb_project_whole_archive_libs "${_nwb_project_fs_target}")
    endif()
    unset(_nwb_project_fs_target)
    unset(_nwb_project_filesystems)
endif()
nwb_target_link_libraries_whole_archive(project_g ${_nwb_project_whole_archive_libs})
unset(_nwb_project_whole_archive_libs)
target_link_libraries(project_g PRIVATE nwb_ecs_render nwb_ecs_mesh nwb_ecs_model nwb_ecs_model_renderer nwb_ecs_skeleton nwb_ecs_mesh_skinning nwb_ecs_physics nwb_ecs_mesh_soft_body nwb_common nwb_alloc nwb_loader nwb_ecs_scene)

nwb_enable_shader_hot_reload(project_g)
nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}")
nwb_register_shader_hot_reload_include_dir("${CMAKE_CURRENT_SOURCE_DIR}/shaders")

nwb_copy_aftermath_runtime(project_g)
if(WIN32)
    add_custom_command(TARGET project_g POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:project_g> "$<TARGET_FILE_DIR:project_g>"
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs next to project_g"
        VERBATIM
    )
endif()

if(TARGET nwb_logserver)
    add_dependencies(project_g nwb_logserver)
endif()

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/custom.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/custom.cmake")
endif()

if(TARGET nwb_asset_builder)
    file(GLOB_RECURSE _nwb_project_asset_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/assets/*" "${CMAKE_CURRENT_LIST_DIR}/assets/*")
    file(GLOB_RECURSE _nwb_project_logic_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/logics/*.adhd")
    file(GLOB_RECURSE _nwb_project_subsystem_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/subsystems/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/subsystems/*.adhd")
    file(GLOB_RECURSE _nwb_project_shader_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${NWB_ENGINE_ROOT}/impl/shaders/*.adhd" "${CMAKE_CURRENT_LIST_DIR}/shaders/*.adhd")

    set(_nwb_project_asset_stamp "${_nwb_project_runtime_root}/res/.nwb_project_g_assets.stamp")
    add_custom_command(OUTPUT "${_nwb_project_asset_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_nwb_project_runtime_root}/res"
        COMMAND "${Python3_EXECUTABLE}" "${NWB_ENGINE_ROOT}/pipeline/launch.py" --skip-build
            --tool-directory "$<COMMAND_CONFIG:$<TARGET_FILE_DIR:nwb_asset_builder>>"
            --repo-root "${NWB_ENGINE_ROOT}"
            --asset-root "${NWB_ENGINE_ROOT}/impl/assets" --asset-root "${CMAKE_CURRENT_LIST_DIR}/assets"
            --logic-root "${CMAKE_CURRENT_LIST_DIR}/logics"
            --subsystem-root "${NWB_ENGINE_ROOT}/impl/subsystems" --subsystem-root "${CMAKE_CURRENT_LIST_DIR}/subsystems"
            --shader-root "${NWB_ENGINE_ROOT}/impl/shaders" --shader-root "${CMAKE_CURRENT_LIST_DIR}/shaders"
            --shader-list "${CMAKE_BINARY_DIR}/adhd_shaders.list"
            --filesystem volume
            --output "${_nwb_project_runtime_root}/res"
            --configuration "$<OUTPUT_CONFIG:$<IF:$<CONFIG:tooldbg>,dbg,$<CONFIG>>>"
            --depfile "${_nwb_project_asset_stamp}.d"
            --depfile-target "${_nwb_project_asset_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${_nwb_project_asset_stamp}"
        DEPFILE "${_nwb_project_asset_stamp}.d"
        DEPENDS nwb_dependency_computer nwb_asset_builder nwb_asset_gatherer
            "${NWB_ENGINE_ROOT}/pipeline/launch.py" "${CMAKE_BINARY_DIR}/adhd_shaders.list"
            ${_nwb_project_asset_inputs} ${_nwb_project_logic_inputs} ${_nwb_project_subsystem_inputs} ${_nwb_project_shader_inputs}
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
        COMMENT "Cooking NWB assets for project_g ($<CONFIG>)..."
        VERBATIM
        USES_TERMINAL
    )
    add_custom_target(nwb_project_g_assets DEPENDS "${_nwb_project_asset_stamp}")
    set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_LIST_CONSUMERS nwb_project_g_assets)
    add_dependencies(project_g nwb_project_g_assets)
    unset(_nwb_project_asset_stamp)
    unset(_nwb_project_asset_inputs)
    unset(_nwb_project_logic_inputs)
    unset(_nwb_project_subsystem_inputs)
    unset(_nwb_project_shader_inputs)
endif()
unset(_nwb_project_runtime_root)
