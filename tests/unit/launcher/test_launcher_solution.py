import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path
from unittest import mock

from launcher_support import (
    LIT_ARCH,
    LIT_ARM64,
    LIT_BUILD_ENVIRONMENT,
    LIT_BUILTINS_PRINT,
    LIT_CMAKE_COMMAND,
    LIT_CMAKE_EXECUTABLE,
    LIT_CONFIG,
    LIT_CONFIGURE_PRESET,
    LIT_DRY_RUN,
    LIT_ENSURE_FILE_API_QUERY,
    LIT_HOST_PLATFORM_NAME,
    LIT_LAUNCH_PY,
    LIT_OPT,
    LIT_PLATFORM,
    LIT_POPEN,
    LIT_REPO_ROOT,
    LIT_RUN,
    LIT_UTF_8,
    LIT_WINDOWS,
    LauncherTestCase,
)

from launcher.build import BuildController
from launcher.cli import LauncherCli
from launcher.cmake_file_api import CmakeFileApi
from launcher.cmake_settings import CmakeSettings
from launcher.constants import SOLUTION_MANIFEST_NAME
from launcher.discovery import LauncherDiscovery
from launcher.host import HostProbe

LIT_SOLUTION = "solution"
LIT_COOLSTUFF = "CoolStuff"
LIT_X64 = "x64"
LIT_WINDOWS_CLANG_X64 = "windows-clang-x64"


class LauncherSolutionTests(LauncherTestCase):
    def setUp(self):
        self.temp_root = self.make_temp_root()
        self.engine_root = self.make_engine_root(self.temp_root / "engine")
        self.base_arguments = [
            LIT_REPO_ROOT,
            str(self.engine_root),
            LIT_PLATFORM,
            LIT_WINDOWS,
            LIT_ARCH,
            LIT_X64,
            LIT_CONFIGURE_PRESET,
            LIT_WINDOWS_CLANG_X64,
            LIT_CONFIG,
            LIT_OPT,
        ]
        self.patch(CmakeSettings, "repo_root", return_value=self.engine_root)
        self.patch(HostProbe, LIT_HOST_PLATFORM_NAME, return_value=LIT_WINDOWS)
        self.patch(CmakeSettings, LIT_CMAKE_COMMAND, return_value=(LIT_CMAKE_EXECUTABLE,))
        self.patch(BuildController, LIT_BUILD_ENVIRONMENT, return_value={})
        self.process = self.patch(subprocess, LIT_RUN, return_value=mock.Mock(returncode=0))
        self.query = self.patch(CmakeFileApi, LIT_ENSURE_FILE_API_QUERY, wraps=CmakeFileApi.ensure_file_api_query)
        self.popen = self.patch(subprocess, LIT_POPEN, side_effect=AssertionError("unexpected Popen during solution command"))
        output_patch = mock.patch(LIT_BUILTINS_PRINT)
        self.output = output_patch.start()
        self.addCleanup(output_patch.stop)

    def make_engine_root(self, path: Path) -> Path:
        (path / "configuration").mkdir(parents=True, exist_ok=True)
        (path / "CMakeLists.txt").write_text("project(NWBLot LANGUAGES C CXX)\r\n", encoding=LIT_UTF_8)
        (path / "configuration" / "Project.cmake").write_text("macro(nwb_configure_project)\nendmacro()\r\n", encoding=LIT_UTF_8)
        return path.resolve()

    def load_launch_module(self, launch_path: Path):
        spec = importlib.util.spec_from_file_location(f"test_solution_launch_{id(launch_path)}", launch_path)
        self.assertIsNotNone(spec)
        self.assertIsNotNone(spec.loader)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_reserved_solution_command_cannot_be_shadowed_by_a_project_leaf(self):
        category = self.engine_root / LIT_COOLSTUFF
        leaf = category / LIT_SOLUTION
        leaf.mkdir(parents=True)
        (category / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)
        (leaf / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)
        destination = self.temp_root / "MyApp"

        with self.assertRaisesRegex(SystemExit, "conflicts with a built-in launcher command"):
            LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments])

        self.assertFalse(destination.exists())
        self.query.assert_not_called()
        self.process.assert_not_called()
        self.popen.assert_not_called()

    def test_forbidden_destination_and_invalid_engine_root_fail_without_side_effects(self):
        existing_file = self.temp_root / "regular_file"
        existing_file.write_text("occupied", encoding=LIT_UTF_8)
        nested_inside_engine = self.engine_root / "NestedSolution"
        coolstuff_root = self.engine_root / LIT_COOLSTUFF
        coolstuff_project = coolstuff_root / "ProjectG"

        for bad_dest in (self.engine_root, nested_inside_engine, existing_file, coolstuff_project):
            with self.subTest(destination=bad_dest):
                with self.assertRaises(SystemExit):
                    LauncherCli.main([LIT_SOLUTION, str(bad_dest), *self.base_arguments])
                self.query.assert_not_called()
                self.process.assert_not_called()
                self.popen.assert_not_called()
        self.assertFalse(nested_inside_engine.exists())
        self.assertFalse(coolstuff_project.exists())
        self.assertEqual("occupied", existing_file.read_text(encoding=LIT_UTF_8))

        coolstuff_root.mkdir(parents=True, exist_ok=True)
        (coolstuff_root / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)
        testbed_root = coolstuff_root / "Testbed"
        testbed_root.mkdir(parents=True, exist_ok=True)
        (testbed_root / "CMakeLists.txt").write_text("add_executable(testbed)\n", encoding=LIT_UTF_8)
        (testbed_root / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)
        manual_coolstuff = coolstuff_root / "ManualProject"
        manual_coolstuff.mkdir(parents=True, exist_ok=True)
        (manual_coolstuff / "CMakeLists.txt").write_text("add_executable(manual_project)\n", encoding=LIT_UTF_8)
        unmanaged_external = self.temp_root / "UnmanagedExternal"
        unmanaged_external.mkdir(parents=True, exist_ok=True)
        (unmanaged_external / "CMakeLists.txt").write_text("project(Manual)\n", encoding=LIT_UTF_8)
        tests_root = self.engine_root / "tests"
        (tests_root / "smoke").mkdir(parents=True, exist_ok=True)
        (tests_root / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)
        (tests_root / "smoke" / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)

        preexisting_unmanaged = {
            testbed_root,
            coolstuff_root / "testbed",
            manual_coolstuff,
            unmanaged_external,
        }
        forbidden_destinations = (
            coolstuff_root,
            testbed_root,
            coolstuff_root / "testbed",
            manual_coolstuff,
            unmanaged_external,
            coolstuff_root / "Group" / "ProjectG",
            coolstuff_root / "__cmake",
            coolstuff_root / "build",
            coolstuff_root / "Bad Name!",
            coolstuff_root / "smoke",
        )
        for bad_dest in forbidden_destinations:
            with self.subTest(forbidden_destination=bad_dest):
                with self.assertRaises(SystemExit):
                    LauncherCli.main([LIT_SOLUTION, str(bad_dest), *self.base_arguments])
                self.query.assert_not_called()
                self.process.assert_not_called()
                self.popen.assert_not_called()
                if bad_dest != coolstuff_root and bad_dest not in preexisting_unmanaged:
                    self.assertFalse(bad_dest.exists())
                if bad_dest in preexisting_unmanaged:
                    self.assertFalse((bad_dest / SOLUTION_MANIFEST_NAME).exists())

        self.assertEqual("add_executable(testbed)\n", (testbed_root / "CMakeLists.txt").read_text(encoding=LIT_UTF_8))
        self.assertEqual("add_executable(manual_project)\n", (manual_coolstuff / "CMakeLists.txt").read_text(encoding=LIT_UTF_8))
        self.assertEqual("project(Manual)\n", (unmanaged_external / "CMakeLists.txt").read_text(encoding=LIT_UTF_8))

        for bad_project_dir in ("nested", "."):
            with self.subTest(bad_project_dir=bad_project_dir):
                with self.assertRaisesRegex(SystemExit, "flat layout"):
                    LauncherCli.main([LIT_SOLUTION, str(coolstuff_project), "--project-dir", bad_project_dir, *self.base_arguments])
                self.assertFalse(coolstuff_project.exists())

        invalid_engine = self.temp_root / "broken_engine"
        invalid_engine.mkdir()
        destination = self.temp_root / "CleanDest"
        with self.assertRaisesRegex(SystemExit, "invalid NWBLot engine root"):
            LauncherCli.main([LIT_SOLUTION, str(destination), LIT_REPO_ROOT, str(invalid_engine), LIT_PLATFORM, LIT_WINDOWS, LIT_ARCH, LIT_X64])
        self.assertFalse(destination.exists())
        self.query.assert_not_called()
        self.process.assert_not_called()

    def test_malformed_options_and_corrupt_manifest_fail_before_creating_files(self):
        destination = self.temp_root / "BadOptionApp"
        bad_invocations = (
            [LIT_SOLUTION, str(destination), "--", "unexpected_arg"],
            [LIT_SOLUTION, str(destination), "--name", "1Invalid"],
            [LIT_SOLUTION, str(destination), "--target", "nwb_custom"],
            [LIT_SOLUTION, str(destination), "--target", "testbed"],
            [LIT_SOLUTION, str(destination), "--namespace", "Bad::123"],
            [LIT_SOLUTION, str(destination), "--filesystem", "BadName"],
            [LIT_SOLUTION, str(destination), "--subsystems", "nonexistent"],
            [LIT_SOLUTION, str(destination), "--project-dir", "impl"],
            [LIT_SOLUTION, str(destination), "--project-dir", "../escape"],
            [LIT_SOLUTION, str(destination), "--window-title", 'Bad"Title'],
            [LIT_SOLUTION, str(destination), "-D", "MISSING_EQUALS"],
            [LIT_SOLUTION, str(destination), LIT_ARCH, LIT_ARM64, LIT_CONFIGURE_PRESET, LIT_WINDOWS_CLANG_X64],
            [LIT_SOLUTION, str(destination), "--domain", "testbed"],
        )
        with mock.patch.object(sys, "stderr"):
            for invocation in bad_invocations:
                with self.subTest(invocation=invocation):
                    with self.assertRaises(SystemExit) as failure:
                        LauncherCli.main([invocation[0], invocation[1], LIT_REPO_ROOT, str(self.engine_root), *invocation[2:]])
                    self.assertNotEqual(0, failure.exception.code)
                    self.assertFalse(destination.exists())
                    self.query.assert_not_called()
                    self.process.assert_not_called()

        manifest_dest = self.temp_root / "CorruptManifestApp"
        manifest_dest.mkdir()
        manifest_path = manifest_dest / SOLUTION_MANIFEST_NAME
        bad_manifests = (
            "{not json",
            json.dumps([]),
            json.dumps({"name": "App", "unknown_field": 1}),
            json.dumps({"name": "App"}),
        )
        for raw_manifest in bad_manifests:
            with self.subTest(raw_manifest=raw_manifest):
                manifest_path.write_text(raw_manifest, encoding=LIT_UTF_8)
                before = sorted(p.relative_to(manifest_dest) for p in manifest_dest.rglob("*"))
                with self.assertRaises(SystemExit):
                    LauncherCli.main([LIT_SOLUTION, str(manifest_dest), *self.base_arguments])
                self.assertEqual(before, sorted(p.relative_to(manifest_dest) for p in manifest_dest.rglob("*")))
                self.query.assert_not_called()
                self.process.assert_not_called()

    def test_dry_run_creates_no_files_directories_queries_or_subprocesses(self):
        destination = self.temp_root / "DryRunApp"
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments, LIT_DRY_RUN]))
        self.assertFalse(destination.exists())
        self.query.assert_not_called()
        self.process.assert_not_called()
        self.popen.assert_not_called()

    def test_update_preserves_user_edits_does_not_resurrect_deleted_files_and_skips_unchanged_rewrites(self):
        destination = self.temp_root / "GameWorkspace"
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments]))

        root_cmake = destination / "CMakeLists.txt"
        project_cmake = destination / "project" / "CMakeLists.txt"
        presets_json = destination / "CMakePresets.json"
        manifest_path = destination / SOLUTION_MANIFEST_NAME
        project_nwb = destination / "project" / "assets" / "project.nwb"
        lambert_bxdf = destination / "project" / "shaders" / "lambert_bxdf.adhd"

        self.assertTrue(root_cmake.is_file())
        self.assertTrue(project_cmake.is_file())
        self.assertTrue(presets_json.is_file())
        self.assertTrue(manifest_path.is_file())
        self.assertTrue(project_nwb.is_file())
        self.assertTrue(lambert_bxdf.is_file())
        self.assertIn(b"\r\n", root_cmake.read_bytes())
        self.assertIn(b"\r\n", project_nwb.read_bytes())

        project_nwb.write_text('project asset;\r\nasset.window_title = "Custom User Title";\r\n', encoding=LIT_UTF_8)
        lambert_bxdf.unlink()

        old_mtime = root_cmake.stat().st_mtime_ns - 10_000_000_000
        os.utime(root_cmake, ns=(old_mtime, old_mtime))
        recorded_mtime = root_cmake.stat().st_mtime_ns

        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments]))
        self.assertEqual(recorded_mtime, root_cmake.stat().st_mtime_ns)
        self.assertIn("Custom User Title", project_nwb.read_text(encoding=LIT_UTF_8))
        self.assertFalse(lambert_bxdf.exists())

        new_engine = self.make_engine_root(self.temp_root / "engine_v2")
        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([
            LIT_SOLUTION,
            str(destination),
            LIT_REPO_ROOT,
            str(new_engine),
            LIT_PLATFORM,
            LIT_WINDOWS,
            LIT_ARCH,
            LIT_X64,
            "--subsystems",
            "renderer",
            "mesh",
            "physics",
        ]))
        root_cmake_text = root_cmake.read_text(encoding=LIT_UTF_8)
        updated_manifest = json.loads(manifest_path.read_text(encoding=LIT_UTF_8))
        updated_presets = json.loads(presets_json.read_text(encoding=LIT_UTF_8))
        windows_base = next(item for item in updated_presets["configurePresets"] if item["name"] == "windows-clang-base")
        self.assertIn("${CMAKE_CURRENT_LIST_DIR}/../engine_v2", root_cmake_text)
        self.assertNotIn(new_engine.as_posix(), root_cmake_text)
        self.assertEqual("../engine_v2", updated_manifest["engine_dir"])
        self.assertEqual("${sourceDir}/../engine_v2/configuration/toolchains/windows-clang.cmake", windows_base["toolchainFile"])
        project_cmake_text = project_cmake.read_text(encoding=LIT_UTF_8)
        self.assertIn("nwb_subsystem_physics", project_cmake_text)
        self.assertIn("nwb_ecs_physics", project_cmake_text)
        self.assertIn("Custom User Title", project_nwb.read_text(encoding=LIT_UTF_8))
        self.assertFalse(lambert_bxdf.exists())

    def test_degenerate_directory_names_and_reserved_nicknames_sanitize_cleanly(self):
        cases = (
            ("123 My-Cool App!", "App123MyCoolApp", "app123_my_cool_app", "app123_my_cool_app"),
            ("renderer", "Renderer", "renderer", "renderer_app"),
            ("project", "Project", "project", "project_app"),
            ("nwb_test", "NwbTest", "app_nwb_test", "app_nwb_test"),
        )
        for index, (folder_name, expected_name, expected_target, expected_nickname) in enumerate(cases):
            with self.subTest(folder_name=folder_name):
                destination = self.temp_root / f"case_{index}" / folder_name
                self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments]))
                manifest = json.loads((destination / SOLUTION_MANIFEST_NAME).read_text(encoding=LIT_UTF_8))
                self.assertEqual(expected_name, manifest["name"])
                self.assertEqual(expected_target, manifest["target"])
                self.assertEqual(expected_nickname, manifest["subsystem_nickname"])
                self.assertTrue((destination / "project" / "subsystems" / f"{expected_target}_subsystem.adhd").is_file())
                scene_text = (destination / "project" / "assets" / "scenes" / "main.nwb").read_text(encoding=LIT_UTF_8)
                self.assertIn(f'"{expected_nickname}"', scene_text)

    def test_submodule_vs_external_engine_paths_and_cmake_defines(self):
        submodule_solution = self.temp_root / "SubmoduleSolution"
        submodule_engine = self.make_engine_root(submodule_solution / "deps" / "NWBLot")
        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([
            LIT_SOLUTION,
            str(submodule_solution),
            LIT_REPO_ROOT,
            str(submodule_engine),
            LIT_PLATFORM,
            LIT_WINDOWS,
            LIT_ARCH,
            LIT_X64,
        ]))
        sub_manifest = json.loads((submodule_solution / SOLUTION_MANIFEST_NAME).read_text(encoding=LIT_UTF_8))
        sub_root_cmake = (submodule_solution / "CMakeLists.txt").read_text(encoding=LIT_UTF_8)
        sub_presets = json.loads((submodule_solution / "CMakePresets.json").read_text(encoding=LIT_UTF_8))
        sub_launch = (submodule_solution / LIT_LAUNCH_PY).read_text(encoding=LIT_UTF_8)
        self.assertEqual("deps/NWBLot", sub_manifest["engine_dir"])
        self.assertIn("${CMAKE_CURRENT_LIST_DIR}/deps/NWBLot", sub_root_cmake)
        windows_base = next(item for item in sub_presets["configurePresets"] if item["name"] == "windows-clang-base")
        self.assertEqual("${sourceDir}/deps/NWBLot/configuration/toolchains/windows-clang.cmake", windows_base["toolchainFile"])
        self.assertIn('(SOLUTION_ROOT / "deps/NWBLot").resolve()', sub_launch)

        external_solution = self.temp_root / "ExternalSolution"
        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([
            LIT_SOLUTION,
            str(external_solution),
            *self.base_arguments,
        ]))
        ext_manifest = json.loads((external_solution / SOLUTION_MANIFEST_NAME).read_text(encoding=LIT_UTF_8))
        ext_root_cmake = (external_solution / "CMakeLists.txt").read_text(encoding=LIT_UTF_8)
        ext_presets = json.loads((external_solution / "CMakePresets.json").read_text(encoding=LIT_UTF_8))
        ext_launch = (external_solution / LIT_LAUNCH_PY).read_text(encoding=LIT_UTF_8)
        ext_windows_base = next(item for item in ext_presets["configurePresets"] if item["name"] == "windows-clang-base")
        self.assertEqual("../engine", ext_manifest["engine_dir"])
        self.assertIn("${CMAKE_CURRENT_LIST_DIR}/../engine", ext_root_cmake)
        self.assertNotIn(self.engine_root.as_posix(), ext_root_cmake)
        self.assertEqual("${sourceDir}/../engine/configuration/toolchains/windows-clang.cmake", ext_windows_base["toolchainFile"])
        self.assertIn('(SOLUTION_ROOT / "../engine").resolve()', ext_launch)
        self.assertNotIn(self.engine_root.as_posix(), ext_launch)
        cmd = self.process.call_args.args[0]
        self.assertIn(f"-DNWB_ENGINE_DIR={self.engine_root.as_posix()}", cmd)

        cross_drive_solution = self.temp_root / "CrossDriveSolution"
        self.process.reset_mock()
        with mock.patch("launcher.solution.os.path.relpath", side_effect=ValueError("different mount")):
            self.assertEqual(0, LauncherCli.main([
                LIT_SOLUTION,
                str(cross_drive_solution),
                *self.base_arguments,
            ]))
        cross_manifest = json.loads((cross_drive_solution / SOLUTION_MANIFEST_NAME).read_text(encoding=LIT_UTF_8))
        cross_root_cmake = (cross_drive_solution / "CMakeLists.txt").read_text(encoding=LIT_UTF_8)
        cross_presets = json.loads((cross_drive_solution / "CMakePresets.json").read_text(encoding=LIT_UTF_8))
        cross_launch = (cross_drive_solution / LIT_LAUNCH_PY).read_text(encoding=LIT_UTF_8)
        cross_windows_base = next(item for item in cross_presets["configurePresets"] if item["name"] == "windows-clang-base")
        self.assertEqual(self.engine_root.as_posix(), cross_manifest["engine_dir"])
        self.assertIn(f'set(NWB_ENGINE_DIR "{self.engine_root.as_posix()}" CACHE PATH', cross_root_cmake)
        self.assertEqual(f"{self.engine_root.as_posix()}/configuration/toolchains/windows-clang.cmake", cross_windows_base["toolchainFile"])
        self.assertIn(f'Path("{self.engine_root.as_posix()}")', cross_launch)

        for overlapping_dir in ("deps", "deps/NWBLot/nested"):
            with self.subTest(overlapping_dir=overlapping_dir), self.assertRaisesRegex(SystemExit, "overlaps engine directory"):
                LauncherCli.main([
                    LIT_SOLUTION,
                    str(submodule_solution),
                    LIT_REPO_ROOT,
                    str(submodule_engine),
                    "--project-dir",
                    overlapping_dir,
                    LIT_PLATFORM,
                    LIT_WINDOWS,
                    LIT_ARCH,
                    LIT_X64,
                ])

    def test_coolstuff_catalog_project_layout_relative_paths_and_launch_py_binding(self):
        coolstuff_root = self.engine_root / LIT_COOLSTUFF
        coolstuff_root.mkdir(parents=True, exist_ok=True)
        (coolstuff_root / LIT_LAUNCH_PY).write_text("", encoding=LIT_UTF_8)

        destination = coolstuff_root / "ProjectG"
        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments]))

        manifest_path = destination / SOLUTION_MANIFEST_NAME
        project_cmake = destination / "CMakeLists.txt"
        launch_py = destination / LIT_LAUNCH_PY
        project_nwb = destination / "assets" / "project.nwb"
        scene_nwb = destination / "assets" / "scenes" / "main.nwb"
        surface_adhd = destination / "shaders" / "surface.adhd"
        lambert_bxdf = destination / "shaders" / "lambert_bxdf.adhd"
        subsystem_adhd = destination / "subsystems" / "project_g_subsystem.adhd"

        self.assertTrue(manifest_path.is_file())
        self.assertTrue(project_cmake.is_file())
        self.assertTrue(launch_py.is_file())
        self.assertTrue(project_nwb.is_file())
        self.assertTrue(scene_nwb.is_file())
        self.assertTrue(surface_adhd.is_file())
        self.assertTrue(lambert_bxdf.is_file())
        self.assertTrue(subsystem_adhd.is_file())
        self.assertFalse((destination / "CMakePresets.json").exists())
        self.assertFalse((destination / ".gitignore").exists())
        self.assertFalse((destination / "project").exists())

        manifest = json.loads(manifest_path.read_text(encoding=LIT_UTF_8))
        self.assertEqual("ProjectG", manifest["name"])
        self.assertEqual("project_g", manifest["target"])
        self.assertEqual("NWB::Projects::ProjectG", manifest["namespace"])
        self.assertEqual("../..", manifest["engine_dir"])
        self.assertNotIn("project_dir", manifest)

        cmake_text = project_cmake.read_text(encoding=LIT_UTF_8)
        self.assertIn('set(_nwb_project_runtime_root "${NWB_OUTPUT_ROOT}/$<CONFIG>/project_g")', cmake_text)
        self.assertIn('"RUNTIME_OUTPUT_DIRECTORY_${_nwb_cfg_upper}" "${NWB_OUTPUT_ROOT}/${_nwb_cfg}/project_g"', cmake_text)
        self.assertIn("$<TARGET_RUNTIME_DLLS:project_g>", cmake_text)
        self.assertIn('--output "${_nwb_project_runtime_root}/res"', cmake_text)

        launch_text = launch_py.read_text(encoding=LIT_UTF_8)
        self.assertIn('(PROJECT_ROOT / "../..").resolve()', launch_text)
        for generated_file in (manifest_path, project_cmake, launch_py, project_nwb, scene_nwb, surface_adhd, subsystem_adhd):
            self.assertNotIn(self.engine_root.as_posix(), generated_file.read_text(encoding=LIT_UTF_8))

        self.process.assert_called_once()
        configure_call = self.process.call_args
        self.assertEqual(self.engine_root, configure_call.kwargs["cwd"])
        self.assertIn("-DNWB_BUILD_COOLSTUFF_PROJECTS=ON", configure_call.args[0])
        self.assertFalse(any(arg.startswith("-DNWB_ENGINE_DIR=") for arg in configure_call.args[0]))

        direct = LauncherDiscovery.discover_directory_launchers(Path(LIT_COOLSTUFF), self.engine_root)
        repo = LauncherDiscovery.discover_repo_launchers(self.engine_root)
        self.assertIn("projectg", direct)
        self.assertIn("projectg", repo)
        self.assertEqual(Path(LIT_COOLSTUFF) / "ProjectG" / LIT_LAUNCH_PY, direct["projectg"].script)
        self.assertEqual(Path(LIT_COOLSTUFF) / "ProjectG" / LIT_LAUNCH_PY, repo["projectg"].script)
        self.assertEqual((Path(LIT_COOLSTUFF) / LIT_LAUNCH_PY,), repo["projectg"].route)

        launch_module = self.load_launch_module(launch_py)
        resolved_dest = str(destination.resolve())
        self.assertEqual(self.engine_root, launch_module.ENGINE_ROOT)
        with mock.patch.object(LauncherCli, "main", return_value=0) as cli_main:
            self.assertEqual(0, launch_module.main(["--config", "dbg", "--build-only"]))
            cli_main.assert_called_once_with([
                "run",
                "project_g",
                "--config",
                "dbg",
                "--build-only",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["update", "--subsystems", "renderer", "mesh", "ui"]))
            cli_main.assert_called_once_with([
                "solution",
                resolved_dest,
                "--repo-root",
                str(self.engine_root),
                "--subsystems",
                "renderer",
                "mesh",
                "ui",
            ])

        project_nwb.write_text('project asset;\r\nasset.window_title = "Catalog Custom Title";\r\n', encoding=LIT_UTF_8)
        lambert_bxdf.unlink()
        self.process.reset_mock()
        self.assertEqual(0, LauncherCli.main([
            LIT_SOLUTION,
            str(destination),
            *self.base_arguments,
            "--subsystems",
            "renderer",
            "mesh",
            "physics",
        ]))
        self.assertIn("nwb_subsystem_physics", project_cmake.read_text(encoding=LIT_UTF_8))
        self.assertIn("Catalog Custom Title", project_nwb.read_text(encoding=LIT_UTF_8))
        self.assertFalse(lambert_bxdf.exists())

        saved_manifest = manifest_path.read_bytes()
        manifest_with_project_dir = dict(json.loads(saved_manifest.decode(LIT_UTF_8)))
        manifest_with_project_dir["project_dir"] = "."
        manifest_path.write_text(json.dumps(manifest_with_project_dir, indent=2) + "\n", encoding=LIT_UTF_8)
        self.process.reset_mock()
        with self.assertRaisesRegex(SystemExit, "unknown keys project_dir"):
            LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments])
        self.process.assert_not_called()
        manifest_path.write_bytes(saved_manifest)

    def test_configure_never_skips_and_configure_failure_propagates_exit_code(self):
        destination = self.temp_root / "ConfigureControlApp"
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments, "--configure", "never"]))
        self.query.assert_not_called()
        self.process.assert_not_called()
        self.assertTrue((destination / "CMakeLists.txt").is_file())

        self.process.side_effect = [mock.Mock(returncode=42)]
        with self.assertRaises(SystemExit) as failure:
            LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments])
        self.assertEqual(42, failure.exception.code)
        self.query.assert_called_once()
        self.process.assert_called_once()

    def test_generated_launch_py_routing(self):
        destination = self.temp_root / "LaunchRoutingApp"
        self.assertEqual(0, LauncherCli.main([LIT_SOLUTION, str(destination), *self.base_arguments, "--configure", "never"]))
        launch_module = self.load_launch_module(destination / LIT_LAUNCH_PY)
        resolved_dest = str(destination.resolve())
        resolved_engine = str(self.engine_root.resolve())

        with mock.patch.object(LauncherCli, "main", return_value=0) as cli_main:
            self.assertEqual(0, launch_module.main(["--config", "dbg", "--build-only", "--", "--gpudbg"]))
            cli_main.assert_called_once_with([
                "run",
                "--repo-root",
                resolved_dest,
                "launch_routing_app",
                "--config",
                "dbg",
                "--build-only",
                "--",
                "--gpudbg",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["build", "launch_routing_app", "nwb_common", "--config", "opt"]))
            cli_main.assert_called_once_with([
                "build",
                "--repo-root",
                resolved_dest,
                "launch_routing_app",
                "nwb_common",
                "--config",
                "opt",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["run", "launch_routing_app", "--config", "fin"]))
            cli_main.assert_called_once_with([
                "run",
                "--repo-root",
                resolved_dest,
                "launch_routing_app",
                "--config",
                "fin",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["update", "--subsystems", "renderer", "mesh", "ui"]))
            cli_main.assert_called_once_with([
                "solution",
                resolved_dest,
                "--repo-root",
                resolved_engine,
                "--subsystems",
                "renderer",
                "mesh",
                "ui",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["--repo-root", "C:/Custom", "--config", "dbg"]))
            cli_main.assert_called_once_with([
                "run",
                "launch_routing_app",
                "--repo-root",
                "C:/Custom",
                "--config",
                "dbg",
            ])

            cli_main.reset_mock()
            self.assertEqual(0, launch_module.main(["--", "--repo-root", "ignored_after_separator"]))
            cli_main.assert_called_once_with([
                "run",
                "--repo-root",
                resolved_dest,
                "launch_routing_app",
                "--",
                "--repo-root",
                "ignored_after_separator",
            ])
