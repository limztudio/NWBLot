import importlib.util
import json
import subprocess
import unittest
from pathlib import Path
from unittest import mock

from repository_launcher_test_support import (
    LIT_ARCH,
    LIT_ARM64,
    LIT_BUILD_ENVIRONMENT,
    LIT_BUILTINS_PRINT,
    LIT_CMAKE_EXECUTABLE,
    LIT_CONFIG,
    LIT_DRY_RUN,
    LIT_FULL,
    LIT_HOST_PLATFORM_NAME,
    LIT_LAUNCH_PY,
    LIT_MAIN,
    LIT_OPT,
    LIT_PLATFORM,
    LIT_POPEN,
    LIT_REPO_ROOT,
    LIT_RESOLVE_EXECUTABLE_PATH,
    LIT_RUN,
    LIT_TESTBED,
    LIT_UTF_8,
    LIT_WINDOWS,
    LIT_WINDOWS_CLANG_ARM64,
    ROOT,
    LauncherTestCase,
)

from launcher import constants as launcher
from launcher.build import BuildController
from launcher.cmake_settings import CmakeSettings
from launcher.host import HostProbe
from launcher.models import LaunchSettings


LIT_CMAKE_FILE_API_METADATA_IS_REQUIRED = "CMake File API metadata is required"
LIT_RELEASE = "release"
LIT_CMAKE = "__cmake"
LIT_BUILD = "build"
LIT_DBG = "dbg"
LIT_NWB_ASSET_BUILDER = "nwb_asset_builder"
LIT_PIPELINE = "pipeline"
LIT_ASSET_ROOT = "--asset-root"
LIT_OUTPUT = "--output"
LIT_RUNTIME_RESOURCES = "runtime resources"
LIT_CUSTOM_ARTIFACTS = "custom artifacts"
LIT_DEPENDENCY_COMPUTER_EXE = "dependency_computer.exe"
LIT_ASSET_BUILDER_EXE = "asset_builder.exe"
LIT_ASSET_GATHERER_EXE = "asset_gatherer.exe"
LIT_METADATA_INDEX = "index-0001.json"
LIT_METADATA_CODEMODEL = "codemodel.json"
LIT_METADATA_TARGET = "target.json"
LIT_METADATA_LIBRARY = "STATIC_LIBRARY"
LIT_ACTUAL_EXECUTABLE = "actual-target.exe"
LIT_PREVIEW_EXECUTABLE = "preview-target"
LIT_EXPLICIT_EXECUTABLE = "explicit-target.exe"


class LauncherExecutableMetadataTests(LauncherTestCase):
    def setUp(self):
        self.root = self.make_temp_root()
        self.settings = LaunchSettings(root=self.root, platform_name=LIT_WINDOWS, arch=LIT_ARM64, domain=LIT_FULL, config=LIT_OPT, configure_preset=LIT_WINDOWS_CLANG_ARM64, build_dir=self.root / LIT_CMAKE / LIT_BUILD, cmake=(LIT_CMAKE_EXECUTABLE,),)
        self.reply = self.settings.build_dir / launcher.FILE_API_DIR_CMAKE / launcher.FILE_API_DIR_API / launcher.FILE_API_DIR_V1 / launcher.FILE_API_DIR_REPLY
        self.reply.mkdir(parents=True)
        self.actual = self.settings.build_dir / LIT_ACTUAL_EXECUTABLE

    def write_target_metadata(self, target_type, artifacts):
        documents = { LIT_METADATA_INDEX: { launcher.FILE_API_OBJECTS_KEY: [{ launcher.FILE_API_KIND_KEY: launcher.FILE_API_KIND_CODEMODEL, launcher.FILE_API_VERSION_KEY: {launcher.FILE_API_VERSION_MAJOR: launcher.FILE_API_CODEMODEL_VERSION},
                    launcher.FILE_API_JSON_FILE_KEY: LIT_METADATA_CODEMODEL, }], }, LIT_METADATA_CODEMODEL: { launcher.FILE_API_CONFIGURATIONS_KEY: [{ launcher.FILE_API_NAME_KEY: self.settings.config, launcher.FILE_API_TARGETS_KEY: [{
                        launcher.FILE_API_NAME_KEY: LIT_TESTBED, launcher.FILE_API_JSON_FILE_KEY: LIT_METADATA_TARGET, }], }], }, LIT_METADATA_TARGET: { launcher.FILE_API_NAME_KEY: LIT_TESTBED, launcher.FILE_API_TYPE_KEY: target_type,
                launcher.FILE_API_ARTIFACTS_KEY: [{launcher.FILE_API_PATH_KEY: str(path)} for path in artifacts], }, }
        for name, document in documents.items():
            (self.reply / name).write_text(json.dumps(document), encoding=LIT_UTF_8)

    def test_missing_metadata_rejects_guess_but_keeps_explicit_and_preview_paths(self):
        predicted = BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, LIT_PREVIEW_EXECUTABLE, True)
        predicted.parent.mkdir(parents=True)
        predicted.touch()
        with self.assertRaisesRegex(SystemExit, LIT_CMAKE_FILE_API_METADATA_IS_REQUIRED):
            BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, LIT_PREVIEW_EXECUTABLE, False)
        explicit = Path(LIT_EXPLICIT_EXECUTABLE)
        self.assertEqual(self.root / explicit, BuildController.resolve_executable_path(self.settings, LIT_TESTBED, explicit, None, False))
        self.assertEqual(predicted, BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, LIT_PREVIEW_EXECUTABLE, True))

        self.write_target_metadata(launcher.FILE_API_TARGET_EXECUTABLE, [self.actual])
        self.assertEqual(self.actual, BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, LIT_PREVIEW_EXECUTABLE, False))

    def test_unmatched_single_configuration_cannot_supply_the_selected_executable(self):
        codemodel_path = self.reply / LIT_METADATA_CODEMODEL
        for other_config in (LIT_DBG, LIT_RELEASE, launcher.EMPTY_STRING):
            with self.subTest(configuration=other_config):
                self.write_target_metadata(launcher.FILE_API_TARGET_EXECUTABLE, [self.actual])
                codemodel = json.loads(codemodel_path.read_text(encoding=LIT_UTF_8))
                codemodel[launcher.FILE_API_CONFIGURATIONS_KEY][0][launcher.FILE_API_NAME_KEY] = other_config
                codemodel_path.write_text(json.dumps(codemodel), encoding=LIT_UTF_8)
                with self.assertRaisesRegex(SystemExit, LIT_CMAKE_FILE_API_METADATA_IS_REQUIRED):
                    BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, LIT_PREVIEW_EXECUTABLE, False)

    def test_executable_metadata_without_artifact_or_with_library_type_is_rejected(self):
        self.write_target_metadata(launcher.FILE_API_TARGET_EXECUTABLE, [])
        with self.assertRaisesRegex(SystemExit, "has no executable artifact"):
            BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, None, False)
        self.write_target_metadata(LIT_METADATA_LIBRARY, [self.actual])
        with self.assertRaisesRegex(SystemExit, "CMake target is not executable"):
            BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, None, False)
        self.write_target_metadata(launcher.FILE_API_TARGET_EXECUTABLE, [Path(LIT_ACTUAL_EXECUTABLE)])
        self.assertEqual(self.actual, BuildController.resolve_executable_path(self.settings, LIT_TESTBED, None, None, False))


class PipelineLauncherTests(LauncherTestCase):
    def setUp(self):
        specification = importlib.util.spec_from_file_location("nwb_test_pipeline_launcher", ROOT / LIT_PIPELINE / LIT_LAUNCH_PY)
        self.assertIsNotNone(specification)
        self.assertIsNotNone(specification.loader)
        self.pipeline = importlib.util.module_from_spec(specification)
        specification.loader.exec_module(self.pipeline)
        self.root = self.make_temp_root()
        self.settings = LaunchSettings(root=self.root, platform_name=LIT_WINDOWS, arch=LIT_ARM64, domain=LIT_FULL, config=LIT_OPT, configure_preset=LIT_WINDOWS_CLANG_ARM64, build_dir=self.root / LIT_CMAKE / LIT_BUILD / LIT_WINDOWS_CLANG_ARM64,
            cmake=(LIT_CMAKE_EXECUTABLE,),)
        self.environment = {"NWB_TEST_ENVIRONMENT": LIT_PIPELINE}
        self.asset_roots = [self.root / "first assets", self.root / "second assets"]
        for index, asset_root in enumerate(self.asset_roots):
            asset_root.mkdir()
            (asset_root / f"asset-{index}.nwb").write_text("", encoding=LIT_UTF_8)
        self.cache = self.root / "__asset_cache"
        self.output = self.root / LIT_RUNTIME_RESOURCES
        self.arguments = [LIT_REPO_ROOT, str(self.root), LIT_PLATFORM, LIT_WINDOWS, LIT_ARCH, LIT_ARM64, LIT_CONFIG, LIT_OPT, LIT_ASSET_ROOT, *(str(path) for path in self.asset_roots),
            LIT_OUTPUT, str(self.output),]
        self.tool_paths = { "nwb_dependency_computer": self.root / LIT_CUSTOM_ARTIFACTS / LIT_DEPENDENCY_COMPUTER_EXE, LIT_NWB_ASSET_BUILDER: self.root / LIT_CUSTOM_ARTIFACTS / LIT_ASSET_BUILDER_EXE,
            "nwb_asset_gatherer": self.root / LIT_CUSTOM_ARTIFACTS / LIT_ASSET_GATHERER_EXE, }
        for path in self.tool_paths.values():
            path.parent.mkdir(exist_ok=True)
            path.touch()
        self.settings_resolver = self.patch(CmakeSettings, "resolve_launch_settings", return_value=self.settings)
        self.refresh = self.patch(CmakeSettings, "refresh_launch_settings", return_value=self.settings)
        self.patch(BuildController, LIT_BUILD_ENVIRONMENT, return_value=self.environment)
        self.patch(HostProbe, LIT_HOST_PLATFORM_NAME, return_value=LIT_WINDOWS)
        self.process = self.patch(subprocess, LIT_RUN, return_value=mock.Mock(returncode=0))
        self.stage = self.patch(self.pipeline, "run_stage")

    def prepare_pipeline_build(self):
        configure = self.patch(CmakeSettings, "maybe_configure")
        build = self.patch(BuildController, "build_target")
        resolve = self.patch(BuildController, LIT_RESOLVE_EXECUTABLE_PATH, side_effect=lambda settings, target, override, base_name, dry_run: override or self.tool_paths[target],)
        return configure, build, resolve

    def test_build_failure_propagates_without_resolving_or_launching_tools(self):
        _, build, resolve = self.prepare_pipeline_build()
        build.side_effect = SystemExit(21)

        with self.assertRaises(SystemExit) as failure:
            self.pipeline.main(self.arguments)

        self.assertEqual(21, failure.exception.code)
        resolve.assert_not_called()
        self.stage.assert_not_called()
        self.process.assert_not_called()
        self.assertFalse(self.cache.exists())

    def test_project_gatherer_does_not_require_or_fall_back_to_the_stock_tool(self):
        target = "project_gatherer"
        project = self.root / LIT_CUSTOM_ARTIFACTS / "project_gatherer.exe"
        project.touch()
        self.tool_paths.pop("nwb_asset_gatherer").unlink()
        self.tool_paths[target] = project
        _, stock_build, _ = self.prepare_pipeline_build()
        selected_build = self.patch(BuildController, "build_targets")
        for selection in (["--asset-gatherer-target", target], ["--asset-gatherer", str(project)]):
            with self.subTest(selection=selection), mock.patch(LIT_BUILTINS_PRINT) as report:
                self.stage.reset_mock()
                selected_build.reset_mock()
                self.stage.side_effect = [None, None, subprocess.CalledProcessError(19, [str(project)])]
                self.assertEqual(self.pipeline.EXIT_FAILURE, self.pipeline.main([*self.arguments, *selection, "--filesystem", "project"]))
                self.assertIn("project_gatherer failed with exit code 19", report.call_args.args[0])
                stock_build.assert_not_called()
                expected = ["nwb_dependency_computer", LIT_NWB_ASSET_BUILDER]
                if selection[0] == "--asset-gatherer-target":
                    expected.append(target)
                selected_build.assert_called_once()
                self.assertEqual(expected, selected_build.call_args.args[2])
                self.assertEqual(3, self.stage.call_count)
                executable, arguments, _ = self.stage.call_args.args
                self.assertEqual(project, executable)
                self.assertEqual("project", arguments[arguments.index("--filesystem") + 1])

    def test_project_target_can_use_prebuilt_dependency_and_builder_tools(self):
        target = "project_gatherer"
        folder = self.root / LIT_CUSTOM_ARTIFACTS
        self.tool_paths.pop("nwb_asset_gatherer").unlink()
        self.tool_paths[target] = self.root / "custom.exe"
        self.tool_paths[target].touch()
        _, stock_build, _ = self.prepare_pipeline_build()
        selected_build = self.patch(BuildController, "build_targets")
        self.assertEqual(0, self.pipeline.main([*self.arguments, "--tool-directory", str(folder), "--asset-gatherer-target", target]))
        stock_build.assert_not_called()
        selected_build.assert_called_once()
        self.assertEqual([target], selected_build.call_args.args[2])
        self.assertEqual(list(self.tool_paths.values()), [call.args[0] for call in self.stage.call_args_list])

    def test_list_filesystems_only_builds_and_runs_the_gatherer(self):
        _, aggregate, resolve = self.prepare_pipeline_build()
        build = self.patch(BuildController, "build_targets")
        self.assertEqual(0, self.pipeline.main(["--list-filesystems"]))
        aggregate.assert_not_called()
        build.assert_called_once()
        self.assertEqual(["nwb_asset_gatherer"], build.call_args.args[2])
        resolve.assert_called_once()
        self.stage.assert_called_once_with(self.tool_paths["nwb_asset_gatherer"], ["--list-filesystems"], self.root)
        self.assertFalse(self.cache.exists())
        self.assertFalse(self.output.exists())

    def test_list_filesystems_from_existing_tool_does_not_build_or_check_other_tools(self):
        configure, aggregate, resolve = self.prepare_pipeline_build()
        build = self.patch(BuildController, "build_targets")
        gatherer = self.tool_paths["nwb_asset_gatherer"]
        self.assertEqual(0, self.pipeline.main(["--list-filesystems", "--asset-gatherer", str(gatherer)]))
        configure.assert_not_called()
        aggregate.assert_not_called()
        build.assert_not_called()
        resolve.assert_called_once()
        self.stage.assert_called_once_with(gatherer, ["--list-filesystems"], self.root)

    def test_list_filesystems_rejects_asset_writes(self):
        with mock.patch("sys.stderr"):
            for selection in (["--filesystem", "single"], self.arguments):
                with self.subTest(selection=selection), self.assertRaises(SystemExit):
                    self.pipeline.main(["--list-filesystems", *selection])
        self.stage.assert_not_called()
        self.assertFalse(self.output.exists())

    def test_pipeline_dry_run_has_no_subprocess_or_output_side_effects(self):
        with mock.patch(LIT_BUILTINS_PRINT), mock.patch.object(subprocess, LIT_POPEN) as popen:
            self.assertEqual(0, self.pipeline.main([*self.arguments, LIT_DRY_RUN]))

        self.process.assert_not_called()
        self.stage.assert_not_called()
        popen.assert_not_called()
        self.assertFalse(self.settings.build_dir.exists())
        self.assertFalse(self.cache.exists())
        self.assertFalse(self.output.exists())

    def test_stage_failure_reports_failure_and_prevents_later_stages(self):
        self.prepare_pipeline_build()
        for failed_index, executable in enumerate(self.tool_paths.values()):
            with self.subTest(stage=executable.name):
                self.stage.reset_mock()
                self.stage.side_effect = [None] * failed_index + [subprocess.CalledProcessError(23, [str(executable)])]
                with mock.patch(LIT_BUILTINS_PRINT):
                    self.assertEqual(1, self.pipeline.main(self.arguments))
                self.assertEqual(failed_index + 1, self.stage.call_count)

    def test_logic_root_forwarded_to_dependency_and_builder_and_validated(self):
        self.prepare_pipeline_build()
        logic_dir = str(self.root / "logics")
        self.assertEqual(0, self.pipeline.main([*self.arguments, "--logic-root", "logics"]))
        self.assertEqual(3, self.stage.call_count)
        dep_args = self.stage.call_args_list[0].args[1]
        builder_args = self.stage.call_args_list[1].args[1]
        gatherer_args = self.stage.call_args_list[2].args[1]
        self.assertEqual(logic_dir, dep_args[dep_args.index("--logic-root") + 1])
        self.assertEqual(logic_dir, builder_args[builder_args.index("--logic-root") + 1])
        self.assertNotIn("--logic-root", gatherer_args)

        self.stage.reset_mock()
        with mock.patch("sys.stderr"):
            with self.assertRaises(SystemExit):
                self.pipeline.main(["--list-filesystems", "--logic-root", "logics"])
        self.stage.assert_not_called()

        with mock.patch(LIT_BUILTINS_PRINT):
            self.assertEqual(self.pipeline.EXIT_FAILURE, self.pipeline.main([*self.arguments, "--logic-root", "project/logics=logics"]))

    def test_subsystem_root_forwarded_to_dependency_and_builder_and_validated(self):
        self.prepare_pipeline_build()
        subsystem_dir = str(self.root / "subsystems")
        self.assertEqual(0, self.pipeline.main([*self.arguments, "--subsystem-root", "subsystems"]))
        self.assertEqual(3, self.stage.call_count)
        dep_args = self.stage.call_args_list[0].args[1]
        builder_args = self.stage.call_args_list[1].args[1]
        gatherer_args = self.stage.call_args_list[2].args[1]
        self.assertEqual(subsystem_dir, dep_args[dep_args.index("--subsystem-root") + 1])
        self.assertEqual(subsystem_dir, builder_args[builder_args.index("--subsystem-root") + 1])
        self.assertNotIn("--subsystem-root", gatherer_args)

        self.stage.reset_mock()
        with mock.patch("sys.stderr"):
            with self.assertRaises(SystemExit):
                self.pipeline.main(["--list-filesystems", "--subsystem-root", "subsystems"])
        self.stage.assert_not_called()

        with mock.patch(LIT_BUILTINS_PRINT):
            self.assertEqual(self.pipeline.EXIT_FAILURE, self.pipeline.main([*self.arguments, "--subsystem-root", "project/subsystems=subsystems"]))

    def test_shader_root_forwarded_to_dependency_and_builder_and_validated(self):
        self.prepare_pipeline_build()
        shader_dir = str(self.root / "shaders")
        self.assertEqual(0, self.pipeline.main([*self.arguments, "--shader-root", "shaders"]))
        self.assertEqual(3, self.stage.call_count)
        dep_args = self.stage.call_args_list[0].args[1]
        builder_args = self.stage.call_args_list[1].args[1]
        gatherer_args = self.stage.call_args_list[2].args[1]
        self.assertEqual(shader_dir, dep_args[dep_args.index("--shader-root") + 1])
        self.assertEqual(shader_dir, builder_args[builder_args.index("--shader-root") + 1])
        self.assertNotIn("--shader-root", gatherer_args)

        self.stage.reset_mock()
        with mock.patch("sys.stderr"):
            with self.assertRaises(SystemExit):
                self.pipeline.main(["--list-filesystems", "--shader-root", "shaders"])
        self.stage.assert_not_called()

        with mock.patch(LIT_BUILTINS_PRINT):
            self.assertEqual(self.pipeline.EXIT_FAILURE, self.pipeline.main([*self.arguments, "--shader-root", "project/shaders=shaders"]))


if __name__ == LIT_MAIN:
    unittest.main()
