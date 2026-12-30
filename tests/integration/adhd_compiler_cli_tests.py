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
            gpu_bindings.run_gpu_resource_bindings_e2e_cli_tests,
            graphics_stages.run_tiled_compute_and_graphics_e2e_cli_tests,
            graphics_stages.run_depth_and_amplification_mesh_e2e_cli_tests,
            gpu_bindings.run_cpu_lanes_and_pipeline_dispatch_e2e_cli_tests,
            resource_coherence.run_staged_span_and_dual_resource_e2e_cli_tests,
            resource_coherence.run_dual_resource_coherence_e2e_cli_tests,
            cpu_execution.run_language_cpu_ergonomics_e2e_cli_tests,
            dependencies.run_canonical_include_regression_test,
            shader_variants.run_optimized_descriptor_indexing_test,
            shader_variants.run_gpu_diagnostics_e2e_cli_tests,
            language.run_serialization_reflection_and_operators_e2e_cli_tests,
            shader_variants.run_per_stage_and_typed_variants_e2e_cli_tests,
            shader_variants.run_templated_gpu_kernels_and_pipelines_e2e_cli_tests,
            pipeline_state.run_declarative_pipeline_state_e2e_cli_tests,
            ray_tracing.run_ray_tracing_intrinsics_and_indirect_e2e_cli_tests,
            mesh_and_tessellation.run_mesh_amplification_and_per_primitive_e2e_cli_tests,
            mesh_and_tessellation.run_tessellation_and_geometry_e2e_cli_tests,
            gpu_loops.run_gpu_for_launch_and_resources_e2e_cli_tests,
            hardware_features.run_gpu_hardware_features_e2e_cli_tests,
            hardware_features.run_textures_and_multiple_tlas_e2e_cli_tests,
            hardware_features.run_specialization_constants_and_wave_size_e2e_cli_tests,
            material_dispatch.run_material_host_e2e_cli_tests,
            material_dispatch.run_interface_dispatch_and_instantiation_e2e_cli_tests,
            language.run_const_fields_and_auto_attributes_cli_tests,
            language.run_colocation_and_boundary_cli_tests,
            cpu_gpu_dispatch.run_cpu_gpu_task_dependencies_e2e_cli_tests,
            ray_tracing.run_attributes_and_shader_binding_tables_e2e_cli_tests,
            cpu_gpu_dispatch.run_cpu_portability_and_auto_dispatch_e2e_cli_tests,
            kernel_regressions.run_kernel_dispatch_and_draw_regressions_e2e_cli_tests,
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
