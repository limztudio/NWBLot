nwb_register_adhd_reserved_shader_define("NWB_CAUSTIC_PHOTON_TRANSPORT")
nwb_register_adhd_reserved_shader_define("NWB_CSG_ENABLED")
nwb_register_adhd_reserved_shader_define("NWB_MESH_SHADER_EMULATION_COMPUTE")
nwb_set_adhd_mesh_emulation_define("NWB_MESH_SHADER_EMULATION_COMPUTE")

set(_nwb_assets_shader_type_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/cook_constants.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/cook_types.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/shader_source_fingerprint.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/slang_compiler_request_validator.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/types.adhd"
)

nwb_declare_static_library(nwb_assets_shader_types)
nwb_target_adhd_sources(nwb_assets_shader_types
    NAMESPACE "NWB::Impl::ShaderBinaryPayload"
    SOURCES
        ${_nwb_assets_shader_type_adhd_sources}
)
target_link_libraries(nwb_assets_shader_types PUBLIC nwb_assets)

set(_nwb_assets_shader_runtime_only_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/asset.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/shader_types.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
)

nwb_declare_static_library(nwb_assets_shader)
nwb_target_adhd_sources(nwb_assets_shader
    NAMESPACE "NWB::Impl"
    SOURCES
        ${_nwb_assets_shader_runtime_only_adhd_sources}
)
target_link_libraries(nwb_assets_shader PUBLIC nwb_assets nwb_assets_shader_types PRIVATE nwb_shader_bytecode)

set(_nwb_assets_shader_loader_adhd_sources
    "${CMAKE_CURRENT_LIST_DIR}/loader.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_graph_resource_collector.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_readback.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_command_bindings.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_pipeline_options.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_descriptors.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_spill_allocator.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_owned_resources.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dual_sync.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dual_buffer.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dual_texture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dual_layered_texture.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_write_back.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_compute_pipeline.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_graphics_pipeline_cache.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_graphics_context.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_ray_tracing_pipeline_cache.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_ray_tracing_context.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_graph_direct_pass.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_graph_render_passes.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_kernel_dispatcher.adhd"
)

nwb_declare_static_library(nwb_assets_shader_loader)
nwb_target_adhd_sources(nwb_assets_shader_loader
    NAMESPACE "NWB::Impl::ShaderAssetLoader"
    SOURCES
        ${_nwb_assets_shader_loader_adhd_sources}
)
target_sources(nwb_assets_shader_loader PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/declared_pipeline_bridge.h"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_dual_view.h"
)
target_link_libraries(nwb_assets_shader_loader PUBLIC nwb_assets_graphics_common nwb_assets_shader nwb_graphics nwb_gpu_task)

if(NWB_BUILD_PIPELINE)
    file(GLOB _nwb_assets_shader_cook_adhd_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
    )
    list(REMOVE_ITEM _nwb_assets_shader_cook_adhd_sources
        ${_nwb_assets_shader_type_adhd_sources}
        ${_nwb_assets_shader_runtime_only_adhd_sources}
        ${_nwb_assets_shader_loader_adhd_sources}
        "${CMAKE_CURRENT_LIST_DIR}/shader_hot_reloader.adhd"
    )

    nwb_declare_static_library(nwb_assets_shader_cook)
    nwb_target_adhd_sources(nwb_assets_shader_cook
        NAMESPACE "NWB::Impl"
        SOURCES
            ${_nwb_assets_shader_cook_adhd_sources}
    )
    unset(_nwb_assets_shader_cook_adhd_sources)
    target_sources(nwb_assets_shader_cook PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/adhd_shader_bridge.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/adhd_shader_bridge.h"
    )
    target_link_libraries(nwb_assets_shader_cook PUBLIC nwb_assets nwb_assets_cook nwb_assets_shader nwb_assets_shader_types nwb_shader_archive nwb_metascript PRIVATE nwb_shader_bytecode nwb::slang)
    target_compile_definitions(nwb_assets_shader_cook PRIVATE NWB_COOK=1)

    nwb_declare_static_library(nwb_assets_shader_hot_reload)
    nwb_target_adhd_sources(nwb_assets_shader_hot_reload NAMESPACE "NWB::Impl" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/shader_hot_reloader.adhd")
    target_compile_definitions(nwb_assets_shader_hot_reload PRIVATE NWB_COOK=1)
    target_link_libraries(nwb_assets_shader_hot_reload PUBLIC nwb_assets_shader_cook)
endif()

function(nwb_enable_shader_hot_reload target)
    if(TARGET nwb_assets_shader_hot_reload)
        target_link_libraries(${target} PRIVATE "$<$<NOT:$<CONFIG:fin>>:$<LINK_LIBRARY:WHOLE_ARCHIVE,nwb_assets_shader_hot_reload>>")
        set_property(GLOBAL APPEND PROPERTY _NWB_ADHD_SHADER_LIST_CONSUMERS ${target})
    endif()
endfunction()

unset(_nwb_assets_shader_type_adhd_sources)
unset(_nwb_assets_shader_runtime_only_adhd_sources)
unset(_nwb_assets_shader_loader_adhd_sources)
