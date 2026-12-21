option(NWB_BUILD_RENDERER_GATHER_BENCHMARK "Build the fixed renderer CPU gathering benchmark" OFF)
if(NWB_BUILD_RENDERER_GATHER_BENCHMARK)
    set(_nwb_gather_runtime_root "${CMAKE_BINARY_DIR}/Testing/gather_benchmark_runtime/$<CONFIG>")
    set(_nwb_gather_generated_root "${CMAKE_BINARY_DIR}/Testing/gather_benchmark_generated/$<CONFIG>")
    nwb_add_fixture_smoke_assets(nwb_renderer_gather_benchmark_assets gather_benchmark "${_nwb_gather_runtime_root}" "renderer gathering benchmark"
        ASSET_ROOTS "impl/assets"
        EXTRA_ASSET_ROOTS "${_nwb_gather_generated_root}"
        PRE_COMMANDS COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/generate_gather_benchmark_assets.py" --output-root "${_nwb_gather_generated_root}" --source-root "${CMAKE_CURRENT_LIST_DIR}/assets"
            --mesh-template "${CMAKE_CURRENT_LIST_DIR}/assets/meshes/octahedron.nwb" --surface-template "${CMAKE_CURRENT_LIST_DIR}/gather_benchmark_assets/shaders/gather_benchmark_glass_provider.adhd"
        EXTRA_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/generate_gather_benchmark_assets.py" "${CMAKE_CURRENT_LIST_DIR}/gather_benchmark_assets/shaders/gather_benchmark_glass_provider.adhd"
            ${_nwb_transparent_multi_asset_inputs}
        COMMENT "Generating and cooking optional renderer gathering benchmark assets...")
    nwb_declare_executable(nwb_renderer_gather_benchmark)
    nwb_target_adhd_sources(nwb_renderer_gather_benchmark NAMESPACE "NWB::Tests::Smoke" SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/renderer_gather_benchmark_probes.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/renderer_gather_benchmark_scene_and_runtime.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/subsystems/renderer_gather_benchmark_subsystem.adhd"
        )
    nwb_configure_runtime_smoke_target(nwb_renderer_gather_benchmark "${_nwb_gather_runtime_root}" "project/project"
        SUBSYSTEM_LIBS nwb_subsystem_renderer nwb_subsystem_mesh nwb_subsystem_skinning
        EXTRA_LIBS nwb_ecs_model nwb_ecs_mesh_skinning)
    add_dependencies(nwb_renderer_gather_benchmark nwb_renderer_gather_benchmark_assets)
endif()
