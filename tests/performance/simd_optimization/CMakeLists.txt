nwb_declare_static_library(nwb_simd_benchmark_support)
nwb_target_adhd_sources(nwb_simd_benchmark_support NAMESPACE "SimdOptimizationBenchmark" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/benchmark_support.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/benchmark_cli.adhd"
)
target_link_libraries(nwb_simd_benchmark_support PUBLIC nwb_test_common_names nwb_common nwb_alloc nwb_tool_cli)
target_compile_options(nwb_simd_benchmark_support PRIVATE
    "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)

function(nwb_simd_benchmark_entry target benchmark_source benchmark_function argument_capacity)
    cmake_parse_arguments(PARSE_ARGV 4 _bench "" "" "SOURCES")
    set(_bench_sources "${CMAKE_CURRENT_LIST_DIR}/${benchmark_source}.adhd" ${_bench_SOURCES})
    nwb_declare_executable(${target})
    nwb_target_adhd_sources(${target} NAMESPACE "SimdOptimizationBenchmark" SOURCES ${_bench_sources})
    set(entry "${CMAKE_CURRENT_BINARY_DIR}/${target}_entry.cpp")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/console_entry.cpp.in" "${entry}" @ONLY)
    target_sources(${target} PRIVATE "${entry}")
    target_link_libraries(${target} PRIVATE nwb_simd_benchmark_support)
    if(NOT benchmark_source STREQUAL "memory_storage_probe" AND NOT benchmark_source STREQUAL "pow_qualification")
        target_compile_options(${target} PRIVATE
            "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
        )
    endif()
endfunction()

nwb_simd_benchmark_entry(nwb_simd_vector_benchmark vector_benchmark RunVectorBenchmarkCli 8 SOURCES "${CMAKE_CURRENT_LIST_DIR}/binary_kernel_call.adhd")
set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_simd_vector_benchmark/tests/performance/simd_optimization/binary_kernel_call.adhd.cpp"
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

nwb_simd_benchmark_entry(nwb_simd_geometry_benchmark geometry_benchmark RunGeometryBenchmarkCli 4)

nwb_simd_benchmark_entry(nwb_simd_memory_storage_benchmark memory_storage_probe RunMemoryStorageProbeCli 4 SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/memory_probe_access.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/memory_probe_kernels.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/memory_measurement.adhd"
)
set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_simd_memory_storage_benchmark/tests/performance/simd_optimization/memory_storage_probe.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)

nwb_simd_benchmark_entry(nwb_simd_replicated_benchmark replicated_benchmark RunReplicatedBenchmarkCli 8 SOURCES "${CMAKE_CURRENT_LIST_DIR}/binary_kernel_call.adhd")
set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_simd_replicated_benchmark/tests/performance/simd_optimization/binary_kernel_call.adhd.cpp"
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

nwb_simd_benchmark_entry(nwb_simd_mask_benchmark mask_benchmark RunMaskBenchmarkCli 8)

nwb_simd_benchmark_entry(nwb_simd_box_normal_benchmark box_normal_benchmark RunBoxNormalBenchmarkCli 8)

nwb_simd_benchmark_entry(nwb_simd_pow_qualification pow_qualification RunPowQualificationCli 4 SOURCES "${CMAKE_CURRENT_LIST_DIR}/pow_packed_single.adhd")

set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_simd_pow_qualification/tests/performance/simd_optimization/pow_qualification.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=strict>"
)
set_source_files_properties(
    "${CMAKE_BINARY_DIR}/adhd_gen/nwb_simd_pow_qualification/tests/performance/simd_optimization/pow_packed_single.adhd.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-ffp-model=precise>"
)
