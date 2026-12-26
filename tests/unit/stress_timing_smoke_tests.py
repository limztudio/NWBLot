import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "smoke"))
import smoke_cpu_gpu_timing as timing
import stress_timing_smoke as smoke
from stress_presentation_evidence import HARDWARE_GI_TRACE, HARDWARE_OPTICAL_ROUTES, HARDWARE_RT_DISABLED, SOFTWARE_GI_TRACE, SOFTWARE_OPTICAL_ROUTES, START, SHUTDOWN


REQUIRE_HARDWARE = "--require-hardware-ray-tracing"
DISABLE_HARDWARE = "--application-arg=--disable-hardware-ray-tracing"
CSG_ARGS = ("--csg-profile", "waist_bands")
DEVICE = "StressTestSmokeProject: device capability meshlets=0 rayquery=1 raypipeline=0 accelstruct=1 wavelanes=32 renderer=Test GPU"
SHADOW = "RendererSystem: dispatched hardware transparent shadow traversal (1280x900, 25 instances)"
CSG_PROFILE = "StressTestSmokeProject: CSG profile=waist_bands receivers=22 transparent=11 opaque=11 cutters=8 half_x=4.5 half_y=0.08 half_z=0.65 center_y=0.9 amplitude_y=0.1 front_z=-0.55 back_z=0.55 motion=crowd_yaw_physics_bounce"
CSG_SHADOW = "RendererSystem: dispatched CSG light-space shadows (hardware_compose=1, 27 instances)"
CAUSTICS = "RendererSystem: dispatched hardware caustic producer (131072 photons/frame, 2 temporal phases, 262144 full-grid budget, 1 caustic lights, 10 refractive instances)"
INTERVAL = "StressTestSmokeProject: presentation fps avg=10 presentations=300 seconds=30 first=20 last=320"
LOG = "\n".join((
    "GraphicsRuntime: created device 'Test GPU'",
    "RendererSystem: material 'glass' selected indexed",
    "RendererSystem: deferred rendering targets ready (1280x900, albedo 1)",
    "SoftwareShadowSmoke: requested backend=0 directional_resolution=512 point_resolution=256 budget_bytes=268435456 coverage=0 blocker_search=0 capture_cadence=0",
    "ShadowQualitySmoke: requested transparent_sampling=0 receiver_factor=4",
    "RendererSystem: created shadow receiver grid factor=4 full=1280x900 receiver=320x225",
    "SurfelGiQualitySmoke: requested resolve_factor=4",
    "CausticQualitySmoke: requested photon_grid_divisor=1",
    "ReflectionQualitySmoke: requested screen_max_steps=96",
    "AvboitTimingProbe: in-flight ranges 32",
    "AvboitTimingProbe: render unfocused 1",
    "AvboitTimingProbe: caustic in-flight ranges 32",
    START, DEVICE,
    "StressTestSmokeProject: spawned 20 spinning characters (10 transparent + 10 opaque) over ground, directional + point light",
    "StressTestSmokeProject: workload characters_per_class=10 total=20 transparent=10 opaque=10 layout=two_rows_v1 rows=2 columns=10 row_spacing_x=0.72 row_stagger_x=0.18 front_z=-0.55 back_z=0.55 "
    "body_scale=1 camera_x=0 camera_y=2.7 camera_z=-7.2 camera_pitch=0.25 vertical_fov=1.0471976 near_plane=0.001 far_plane=10000 aspect=0 directional_angular_radius=0.03 point_source_radius=0.15",
    "Reflection resolve: screen-space",
    "AVBOIT refraction resolve: screen-space",
    SHADOW, CAUSTICS, HARDWARE_GI_TRACE,
    "RendererSystem: dispatched surfel GI resolve (factor=4, source=1280x900, resolve=320x225)",
    *HARDWARE_OPTICAL_ROUTES,
    INTERVAL,
    "StressTestSmokeProject: presentation pacing samples=300 p50ms=100 p95ms=100 maxms=100 stalls50ms=300",
    "StressTestSmokeProject: presentation measurement complete fps=10 presentations=300 seconds=30 first=20 last=320",
    SHUTDOWN,
))


class StressTimingTests(unittest.TestCase):
    def parse(self, *options):
        return smoke.parse_args(["--executable", sys.executable, "--working-directory", str(Path(__file__).parent), "--no-logserver", *options])

    def acquire(self, text, *options):
        def collect(*_args, on_collected, **_kwargs):
            return on_collected(0, "", text)

        args = self.parse(*options)
        with (tempfile.TemporaryDirectory() as directory, mock.patch.object(smoke, "build_launch_environment", return_value={}), mock.patch.object(smoke.RendererBenchmarkIdentity, "collect_runtime_identities", return_value={}),
            mock.patch.object(smoke, "run_self_exiting_smoke_process", side_effect=collect)):
            output = Path(directory)
            result = smoke.acquire(args, output)
            launch = json.loads((output / "launch.json").read_text(encoding="utf-8"))
            self.assertEqual(args.require_hardware_ray_tracing, launch["require_hardware_ray_tracing"])
            return result

    def test_ray_queries_do_not_require_ray_pipeline_and_allow_early_screen_resolves(self):
        result = self.acquire(LOG, REQUIRE_HARDWARE, "--csg-profile", "none")
        self.assertTrue(result["hardware_ray_tracing"]["verified"])
        self.assertEqual("hardware", result["hardware_ray_tracing"]["shadows"])

    def test_all_csg_glass_uses_hardware_composition_without_ordinary_glass_dispatch(self):
        text = LOG.replace(SHADOW, CSG_PROFILE + "\n" + CSG_SHADOW).replace("10 refractive instances", "11 refractive instances")
        result = self.acquire(text, REQUIRE_HARDWARE)
        self.assertEqual("hardware_compose", result["hardware_ray_tracing"]["shadows"])
        for altered in (text.replace(CSG_SHADOW, ""), text.replace("hardware_compose=1", "hardware_compose=0")):
            with self.subTest(altered=altered), self.assertRaises(smoke.SmokeFailure):
                self.acquire(altered, REQUIRE_HARDWARE, *CSG_ARGS)

    def test_every_hardware_marker_must_precede_the_first_interval(self):
        for marker in (DEVICE, SHADOW, CAUSTICS, HARDWARE_GI_TRACE, *HARDWARE_OPTICAL_ROUTES):
            with self.subTest(marker=marker), self.assertRaises(smoke.SmokeFailure):
                self.acquire(LOG.replace(marker, "").replace(INTERVAL, INTERVAL + "\n" + marker), REQUIRE_HARDWARE, "--csg-profile", "none")

    def test_missing_capability_software_dispatch_incomplete_crowd_or_late_fallback_fails(self):
        cases = (
            ("rayquery=1", "rayquery=0"),
            ("accelstruct=1", "accelstruct=0"),
            ("25 instances", "12 instances"),
            ("10 refractive instances", "1 refractive instances"),
            ("hardware caustic producer", "software caustic producer"),
            (SHADOW, SHADOW + "\nRendererSystem: dispatched software shadow traversal (1280x900, 25 instances)"),
            (HARDWARE_GI_TRACE, "RendererSystem: created surfel hardware trace compute pipeline"),
            (INTERVAL, INTERVAL + "\nAVBOIT refraction resolve: screen-space"),
            (INTERVAL, INTERVAL + "\nReflection resolve: screen-space"),
        )
        for original, replacement in cases:
            with self.subTest(replacement=replacement), self.assertRaises(smoke.SmokeFailure):
                self.acquire(LOG.replace(original, replacement), REQUIRE_HARDWARE, "--csg-profile", "none")

    def test_forced_software_requires_software_dispatch_and_both_screen_resolves(self):
        text = HARDWARE_RT_DISABLED + "\n" + LOG.replace("rayquery=1", "rayquery=0").replace("accelstruct=1", "accelstruct=0").replace("hardware caustic producer", "software caustic producer")
        shadow = "RendererSystem: dispatched software shadow traversal (1280x900, 25 instances)"
        text = text.replace(SHADOW, shadow).replace(HARDWARE_GI_TRACE, SOFTWARE_GI_TRACE)
        for route in HARDWARE_OPTICAL_ROUTES:
            text = text.replace(route, "")
        options = (DISABLE_HARDWARE, "--csg-profile", "none")
        result = self.acquire(text, *options)
        self.assertNotIn("hardware_ray_tracing", result)
        self.assertTrue(result["software_ray_tracing"]["verified"])
        self.assertFalse(result["software_ray_tracing"]["ray_query"])
        with self.assertRaises(smoke.SmokeFailure):
            self.acquire(text, REQUIRE_HARDWARE, "--csg-profile", "none")
        for marker in (HARDWARE_RT_DISABLED, shadow, SOFTWARE_GI_TRACE, *SOFTWARE_OPTICAL_ROUTES):
            with self.subTest(marker=marker), self.assertRaises(smoke.SmokeFailure):
                self.acquire(text.replace(marker, ""), *options)
        for marker in (SHADOW, HARDWARE_GI_TRACE, *HARDWARE_OPTICAL_ROUTES):
            with self.subTest(marker=marker), self.assertRaises(smoke.SmokeFailure):
                self.acquire(text.replace(INTERVAL, INTERVAL + "\n" + marker), *options)

        csg = text.replace(shadow, CSG_PROFILE + "\n" + CSG_SHADOW.replace("hardware_compose=1", "hardware_compose=0")).replace("10 refractive instances", "11 refractive instances")
        self.assertEqual("software_compose", self.acquire(csg, DISABLE_HARDWARE)["software_ray_tracing"]["shadows"])
        for bad in (csg.replace("software caustic producer", "hardware caustic producer"), csg.replace("11 refractive instances", "10 refractive instances")):
            with self.assertRaises(smoke.SmokeFailure):
                self.acquire(bad, DISABLE_HARDWARE)

    def test_diagnostic_request_also_requires_physical_reflection_queries(self):
        options = (REQUIRE_HARDWARE, "--reflection-diagnostics", "--csg-profile", "none")
        sample = ("StressReflectionStatistics: sequence=1 generation=1 frame=2 graphics_frame=2 hardware_ready=1 transport_enabled=1 candidates=2 hardware_rays=1 exterior_eligible_rays=0 query_budget_units=1 physical_queries=1 bootstrap_events=0 "
            "transparent_paths=0 unsupported_paths=0 screen_attempts=2 screen_hits=1 screen_returns=1 screen_iterations=3 screen_limit_misses=0")
        text = LOG.replace(START, "StressTestSmokeProject: reflection diagnostics enabled\n" + START).replace(INTERVAL, sample + "\n" + INTERVAL)
        self.assertTrue(self.acquire(text, *options)["diagnostic_only"])
        with self.assertRaisesRegex(smoke.SmokeFailure, "no hardware queries"):
            self.acquire(text.replace("physical_queries=1", "physical_queries=0"), *options)

    def test_both_lights_must_have_the_stress_soft_shadow_radii(self):
        text = LOG.replace(SHADOW, CSG_PROFILE + "\n" + CSG_SHADOW).replace("10 refractive instances", "11 refractive instances")
        for field, value in (("directional_angular_radius", "0.03"), ("point_source_radius", "0.15")):
            for invalid in ("0", "-1", "nan", "0.01"):
                with self.subTest(field=field, invalid=invalid), self.assertRaises(smoke.SmokeFailure):
                    self.acquire(text.replace(f"{field}={value}", f"{field}={invalid}"), REQUIRE_HARDWARE)

    def test_temporal_shadow_dispatch_must_match_the_hardware_route(self):
        options = (REQUIRE_HARDWARE, "--shadow-transparent-sampling", "temporal_one", "--csg-profile", "none")
        text = LOG.replace("transparent_sampling=0", "transparent_sampling=1").replace(INTERVAL, "RendererSystem: recorded temporal-one transparent shadow sampling samples=1 hardware=1\n" + INTERVAL)
        self.assertTrue(self.acquire(text, *options)["shadow_quality_settings"]["hardware"])
        with self.assertRaisesRegex(smoke.SmokeFailure, "software shadow"):
            self.acquire(text.replace("hardware=1", "hardware=0"), *options)

    def test_validation_cannot_qualify_a_performance_target(self):
        options = ("--minimum-fps", "120")
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit):
            self.parse(*options, "--application-arg=--gpudbg")
        self.assertIn("GPU validation", errors.getvalue())
        with self.assertRaisesRegex(smoke.SmokeFailure, "GPU validation"):
            self.acquire("Loader: GPU debug validation enabled\n" + LOG, *options)

    def test_conflicting_disable_flag_fails_before_launch(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit):
            self.parse(REQUIRE_HARDWARE, DISABLE_HARDWARE)
        self.assertIn("conflicts", errors.getvalue())


class TimingPublicationTests(unittest.TestCase):
    measurement = {"first": 10, "last": 12, "seconds": 1.0}

    @staticmethod
    def diagnostic():
        lines = ["NWB_SMOKE_CPU_GPU_DIAGNOSTIC 1", "capture cpu=1 gpu=1 memory=0 diagnostic_only=1", "window 10 12 20 22 1"]
        scopes = [(0, i, name) for i, name in enumerate(sorted(timing.REQUIRED_CPU))] + [(1, 0, "render.frame")]
        lines.extend(f"scope {domain} {index} 1 {name}" for domain, index, name in scopes)
        for frame in (20, 21, 22):
            sample = frame - 1
            lines.extend(f"sample {domain} {index} 1 {frame} {frame - 10} {sample} {sample} {sample} 1 0.01 0.01 0.01 0.01" for domain, index, _ in scopes)
        lines.append(f"complete {3 * len(scopes)} {len(scopes)}")
        return lines

    def test_both_domains_can_publish_through_the_closing_observation(self):
        result = timing.parse_publications("\n".join(self.diagnostic()), self.measurement)
        self.assertEqual(len(result["publications"]), 3 * len(result["scopes"]))
        self.assertTrue(all(row["records"] == 2 and row["excluded_records"] == 1 for row in result["scopes"]))

    def test_completion_cannot_claim_more_than_one_publication_per_scope_and_frame(self):
        lines = self.diagnostic()
        _, records, scopes = lines[-1].split()
        lines[-1] = f"complete {int(records) + 1} {scopes}"
        with self.assertRaisesRegex(smoke.SmokeFailure, "exceed the measurement window"):
            timing.parse_publications("\n".join(lines), self.measurement)

    def test_scope_cannot_publish_twice_in_one_observation(self):
        lines = self.diagnostic()
        index = next(i for i, line in enumerate(lines) if line.startswith("sample 0 0 1 21 "))
        lines[index] = lines[index].replace(" 21 11 ", " 20 10 ")
        with self.assertRaisesRegex(smoke.SmokeFailure, "observation frame did not advance"):
            timing.parse_publications("\n".join(lines), self.measurement)


if __name__ == "__main__":
    unittest.main()
