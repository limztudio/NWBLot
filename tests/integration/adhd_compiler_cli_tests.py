#!/usr/bin/env python3

import argparse
import concurrent.futures
import os
import pathlib
import sys
import tempfile

from adhd import (
    cpp_imports,
    cpu_execution,
    cpu_gpu_dispatch,
    dependencies,
    dispatch_parity,
    execution_parity,
    gpu_bindings,
    gpu_loops,
    graphics_stages,
    hardware_features,
    kernel_regressions,
    language,
    material_dispatch,
    mesh_and_tessellation,
    numeric_parity,
    pipeline_state,
    publication,
    ray_tracing,
    resource_coherence,
    shader_discovery,
    shader_variants,
    slang,
    toolchain,
    wave_parity,
)


def main() -> None:
    parser = argparse.ArgumentParser(description="ADHD compiler CLI integration test suite")
    parser.add_argument("compiler", type=pathlib.Path, help="Path to nwb_adhd_compiler executable")
    parser.add_argument("--cxx-compiler", default=None, help="Explicit C++ compiler executable path")
    parser.add_argument("--require-cxx-compiler", action="store_true", help="Fail instead of skipping if no C++ compiler is available")
    parser.add_argument("--spirv-val", default=None, help="Explicit spirv-val executable path")
    parser.add_argument("--require-spirv-val", action="store_true", help="Fail instead of skipping if no spirv-val executable is available")
    parsed = parser.parse_args()
    compiler = toolchain.configure_tools(parsed)

    with tempfile.TemporaryDirectory(prefix="nwb_adhd_include_") as name:
        root = pathlib.Path(name)
        language.run_layout_cli_tests(compiler, root)
        if sys.platform == "win32":
            publication.run_windows_output_publication_tests(compiler, root)
        publication.check_output_collisions(compiler, root)
        dependencies.check_namespace_includes(compiler, root)
        dependencies.check_ninja_depfiles(compiler, root)

        parallel_cases = (
            dispatch_parity.run_dispatch_parity_cli_tests,
            wave_parity.run_mask_parity_cli_tests,
            numeric_parity.run_numeric_parity_cli_tests,
            wave_parity.run_wave_parity_cli_tests,
            execution_parity.run_execution_parity_cli_tests,
            publication.check_unchanged_output_mtime_preserved,
            language.check_asset_cook_roles,
            language.check_conditional_exception_spec,
            cpu_execution.run_simd_lane_cli_tests,
            slang.run_slang_cli_tests,
            shader_variants.run_shared_specialization_cli_test,
            cpp_imports.run_cpp_sibling_cli_test,
            cpp_imports.run_cpp_import_cli_tests,
            shader_discovery.run_slang_extern_cli_tests,
            shader_discovery.run_shader_list_cli_tests,
            gpu_bindings.run_seamless_gpu_end_to_end_cli_tests,
            graphics_stages.run_seamless_wave4_end_to_end_cli_tests,
            graphics_stages.run_seamless_wave5_end_to_end_cli_tests,
            gpu_bindings.run_seamless_high_leverage_end_to_end_cli_tests,
            resource_coherence.run_seamless_wave1_extensions_e2e_cli_tests,
            resource_coherence.run_seamless_coherence_e2e_cli_tests,
            cpu_execution.run_language_cpu_ergonomics_e2e_cli_tests,
            dependencies.run_canonical_include_regression_test,
            shader_variants.run_optimized_descriptor_indexing_test,
            shader_variants.run_gpu_diagnostics_e2e_cli_tests,
            language.run_wave1a_serialize_reflect_operators_e2e_cli_tests,
            shader_variants.run_wave1b_per_stage_and_typed_variants_e2e_cli_tests,
            shader_variants.run_wave1c_templated_gpu_kernels_and_pipelines_e2e_cli_tests,
            pipeline_state.run_wave2_declarative_pipeline_state_e2e_cli_tests,
            ray_tracing.run_wave3a_raytracing_intrinsics_and_indirect_e2e_cli_tests,
            mesh_and_tessellation.run_wave3b_mesh_amp_perprimitive_e2e_cli_tests,
            mesh_and_tessellation.run_wave3c_tess_geometry_e2e_cli_tests,
            gpu_loops.run_wave4_gpu_for_enhancements_e2e_cli_tests,
            hardware_features.run_wave5a_gpu_hardware_features_e2e_cli_tests,
            hardware_features.run_wave5b_textures_and_multi_tlas_e2e_cli_tests,
            hardware_features.run_wave5c_spec_constants_and_wavesize_e2e_cli_tests,
            material_dispatch.run_wave_a_material_host_e2e_cli_tests,
            material_dispatch.run_wave_c1_interface_dispatch_and_instantiation_e2e_cli_tests,
            language.run_const_fields_and_auto_attributes_cli_tests,
            language.run_colocation_and_boundary_cli_tests,
            cpu_gpu_dispatch.run_group2_cpu_gpu_unification_e2e_cli_tests,
            ray_tracing.run_group3_attributes_ergonomics_and_rt_sbt_e2e_cli_tests,
            cpu_gpu_dispatch.run_group4_parity_runcpu_and_dispatch_auto_e2e_cli_tests,
            kernel_regressions.run_buckets1_to_3_regressions_e2e_cli_tests,
        )
        max_workers = min(8, os.cpu_count() or 4)
        with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as executor:
            future_to_name = {}
            for idx, case_fn in enumerate(parallel_cases):
                case_root = root / f"case_{idx:02d}"
                case_root.mkdir(parents=True, exist_ok=True)
                future_to_name[executor.submit(case_fn, compiler, case_root)] = case_fn.__name__
            for future in concurrent.futures.as_completed(future_to_name):
                case_name = future_to_name[future]
                try:
                    future.result()
                except Exception as exc:
                    raise AssertionError(f"CLI integration case {case_name} failed: {exc}") from exc


if __name__ == "__main__":
    main()
