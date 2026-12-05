nwb_declare_executable(testbed)
file(GLOB _nwb_testbed_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
list(REMOVE_ITEM _nwb_testbed_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/project_entry.adhd"
)
nwb_target_adhd_sources(testbed NAMESPACE "NWB::Testbed" SOURCES ${_nwb_testbed_adhd_sources})
unset(_nwb_testbed_adhd_sources)
nwb_target_adhd_sources(testbed NAMESPACE "NWB" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/project_entry.adhd"
)
set_target_properties(testbed PROPERTIES DEBUGGER_WORKING_DIRECTORY "${NWB_OUTPUT_ROOT}" WIN32_EXECUTABLE ON VS_DEBUGGER_WORKING_DIRECTORY "${NWB_OUTPUT_ROOT}")
nwb_target_link_libraries_whole_archive(testbed
    nwb_assets_mesh nwb_assets_skeleton nwb_assets_model nwb_assets_material nwb_assets_shader nwb_assets_texture nwb_assets_ui_skin
    nwb_assets_font nwb_assets_font_atlas nwb_assets_sampler nwb_assets_subsystem nwb_assets_scene nwb_assets_graphics nwb_assets_physics
)
target_sources(testbed PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shader_hot_reload_bridge.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/shader_hot_reload_bridge.h"
)
target_link_libraries(testbed PRIVATE nwb_common nwb_alloc nwb_loader nwb_ecs_scene nwb_ecs_mesh nwb_ecs_skeleton nwb_ecs_model nwb_ecs_mesh_skinning nwb_ecs_mesh_soft_body nwb_ecs_render nwb_ecs_model_renderer nwb_ecs_physics nwb_ecs_ui nwb_ui_widgets)

if(TARGET nwb_assets_shader_cook)
    target_link_libraries(testbed PRIVATE $<$<NOT:$<CONFIG:fin>>:nwb_assets_shader_cook>)
    target_compile_definitions(testbed PRIVATE
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_ENABLED=1>
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_REPO_ROOT="${PROJECT_SOURCE_DIR}">
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_LIST_PATH="${CMAKE_BINARY_DIR}/adhd_shaders.list">
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_CFG="$<CONFIG>">
    )
endif()

nwb_copy_aftermath_runtime(testbed)

if(TARGET nwb_logserver)
    add_dependencies(testbed nwb_logserver)
endif()

if(TARGET nwb_asset_builder)
    file(GLOB_RECURSE _nwb_testbed_asset_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false "${PROJECT_SOURCE_DIR}/impl/assets/*" "${PROJECT_SOURCE_DIR}/CoolStuff/Testbed/assets/*")

    set(_nwb_testbed_asset_stamp "${NWB_OUTPUT_ROOT}/res/.nwb_testbed_assets_$<CONFIG>.stamp")
    add_custom_command(OUTPUT "${_nwb_testbed_asset_stamp}" COMMAND "${CMAKE_COMMAND}" -E make_directory "${NWB_OUTPUT_ROOT}/res" COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/pipeline/launch.py" --skip-build
            --tool-directory "$<TARGET_FILE_DIR:nwb_asset_builder>" --repo-root "${PROJECT_SOURCE_DIR}" --asset-root "impl/assets" --asset-root "CoolStuff/Testbed/assets"
            --shader-list "${CMAKE_BINARY_DIR}/adhd_shaders.list" --output "${NWB_OUTPUT_ROOT}/res"
            --configuration "$<CONFIG>" --depfile "${_nwb_testbed_asset_stamp}.d" --depfile-target "${_nwb_testbed_asset_stamp}" COMMAND "${CMAKE_COMMAND}" -E touch "${_nwb_testbed_asset_stamp}"
            DEPFILE "${_nwb_testbed_asset_stamp}.d"
            DEPENDS nwb_dependency_computer nwb_asset_builder nwb_asset_gatherer
            "${PROJECT_SOURCE_DIR}/pipeline/launch.py" "${CMAKE_BINARY_DIR}/adhd_shaders.list" ${_nwb_testbed_asset_inputs} WORKING_DIRECTORY "${NWB_OUTPUT_ROOT}" COMMENT "Cooking NWB graphics assets for $<CONFIG>..." VERBATIM USES_TERMINAL)
    add_custom_target(nwb_testbed_assets DEPENDS "${_nwb_testbed_asset_stamp}")
    set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_LIST_CONSUMERS nwb_testbed_assets)
    add_dependencies(testbed nwb_testbed_assets)
    unset(_nwb_testbed_asset_stamp)
    unset(_nwb_testbed_asset_inputs)
endif()
