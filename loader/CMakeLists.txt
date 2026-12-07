if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

file(GLOB _nwb_loader_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
list(REMOVE_ITEM _nwb_loader_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/project_entry.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_constants.adhd"
)

nwb_declare_static_library(nwb_loader_runtime_constants)
nwb_target_adhd_sources(nwb_loader_runtime_constants NAMESPACE "NWB::LoaderDetail" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/runtime_constants.adhd"
)
nwb_target_adhd_sources(nwb_loader_runtime_constants NAMESPACE "NWB" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/project_entry.adhd"
)

nwb_declare_static_library(nwb_loader)
nwb_target_adhd_sources(nwb_loader NAMESPACE "NWB::LoaderDetail" SOURCES ${_nwb_loader_adhd_sources})
target_sources(nwb_loader PRIVATE "${CMAKE_CURRENT_LIST_DIR}/main.cpp")
unset(_nwb_loader_adhd_sources)
nwb_target_sources_standalone_runtime(nwb_loader)
target_link_libraries(nwb_loader PUBLIC nwb_perf nwb_telemetry nwb_loader_runtime_constants)
target_link_libraries(nwb_loader PRIVATE nwb_assets nwb_common nwb_crash nwb_alloc nwb_filesystem nwb_frame nwb_graphics nwb_shader_archive nwb_logclient nwb::cli11_headers)

if(TARGET nwb_assets_shader_cook)
    target_link_libraries(nwb_loader PRIVATE $<$<NOT:$<CONFIG:fin>>:nwb_assets_shader_cook>)
    target_compile_definitions(nwb_loader PRIVATE
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_ENABLED=1>
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_REPO_ROOT="${PROJECT_SOURCE_DIR}">
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_LIST_PATH="${CMAKE_BINARY_DIR}/adhd_shaders.list">
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_INCLUDES_PATH="${CMAKE_BINARY_DIR}/adhd_shader_includes.list">
        $<$<NOT:$<CONFIG:fin>>:NWB_SHADER_HOT_RELOAD_PLANNED_MACROS_PATH="${CMAKE_BINARY_DIR}/adhd_shader_planned_macros.list">
    )
endif()

if(TARGET nwb_crash_handler)
    add_dependencies(nwb_loader nwb_crash_handler)
endif()
