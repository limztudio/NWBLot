import math
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from benchmark.gpu_scopes import AVBOIT, COMPOSITE, CONTROLS, DEPTH_WARP, FRAME, LIT_RENDER_SHADOW_VISIBILITY, OBSERVED_CONTROLS, REFRACTION
from benchmark.workload_log_policy import RendererWorkloadLogPolicy
from capture.outcome import SmokeTestError
from caustic.workload import PHOTONS as CAUSTIC_PHOTONS
from caustic.workload import PRESETS as CAUSTIC_PRESETS
from caustic.workload import RESOLVE as CAUSTIC_RESOLVE
from caustic.workload import CausticWorkload
from reflection.gpu_coverage import BUILD_ARGS, DEPTH, HARDWARE, KERNELS, SPATIAL, TEMPORAL, ReflectionGpuCoverage
from reflection.timing import Variant, timed_environment

LIT_REFLECTION_OPTICAL_INSIDE = "reflection-optical-inside"

LIT_HARDWARE = "hardware"
LIT_OPTICAL_INSIDE = "optical_inside"
LIT_NWB_SOFT_SHADOW_TEST_ANGLE = "NWB_SOFT_SHADOW_TEST_ANGLE"
LIT_NWB_SOFT_SHADOW_TEST_SOURCE_RADIUS = "NWB_SOFT_SHADOW_TEST_SOURCE_RADIUS"
LIT_NWB_GPU_TIMING_FILE = "NWB_GPU_TIMING_FILE"
LIT_TRANSPARENT_MULTI = "transparent-multi"
LIT_NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS = "NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS"
LIT_FIXED_DELTA_SECONDS = "0.016666667"
LIT_ROUGH = "rough"
LIT_SHADOW_SOURCE_ANGLE = "0.03"
LIT_SHADOW_SOURCE_RADIUS = "0.15"


SHADOW_CONTROLS = tuple(scope for scope in OBSERVED_CONTROLS if scope != LIT_RENDER_SHADOW_VISIBILITY)
SHADOW_PHASES = (LIT_RENDER_SHADOW_VISIBILITY, "render.shadow_opaque_trace", "render.shadow_geometry_downsample", "render.shadow_combined_temporal", "render.shadow_transparent_trace", "render.shadow_transparent_resolve")
SHADOW_INACTIVE = (COMPOSITE, CAUSTIC_PHOTONS, CAUSTIC_RESOLVE, "render.shadow_opaque_temporal", "render.shadow_opaque_resolve", "render.shadow_transparent_temporal")


@dataclass(frozen=True)
class ReflectionPolicy:
    family: str
    variant: Variant
    roughness: float
    history_samples: int = 16
    ray_budget: int = 1382400
    optical_queries: int = 16
    screen_steps: int = 96
    sampling_seed: int = 0


@dataclass(frozen=True)
class Workload:
    name: str
    width: int
    height: int
    scope_multipliers: tuple
    secondary_scope: str
    environment_overrides: tuple
    validate_log: Callable[[str, "Workload", bool], dict]
    reflection_policy: ReflectionPolicy = None
    inactive_scopes: tuple = ()
    control_scopes: tuple = CONTROLS

    def __post_init__(self):
        controls = self.control_scopes
        if not isinstance(controls, tuple) or not controls or len(set(controls)) != len(controls):
            raise SmokeTestError("workload controls must be a nonempty unique tuple")
        if any(scope not in self.scopes for scope in controls):
            raise SmokeTestError("workload control is not an observed scope")
        if self.secondary_scope not in self.scopes or set(self.scopes).intersection(self.inactive_scopes):
            raise SmokeTestError("workload requires an active target and disjoint active and inactive scopes")
        if FRAME in controls or self.secondary_scope in controls:
            raise SmokeTestError("workload target cannot also be a control")

    @property
    def observed_scopes(self):
        return self.scopes + self.inactive_scopes

    @property
    def scopes(self):
        return tuple(scope for scope, _ in self.scope_multipliers)


class RendererWorkloadRegistry:
    @staticmethod
    def reflection_workload(name, family, mode, roughness, temporal, spatial, target_scope):
        variant = Variant(name, mode, temporal=temporal, spatial=spatial, feedback=False)
        policy = ReflectionPolicy(family, variant, roughness)
        required = tuple(ReflectionGpuCoverage.required_scopes(variant, policy.history_samples))
        if name == LIT_REFLECTION_OPTICAL_INSIDE:
            required += REFRACTION
        inactive = tuple(scope for scope in (COMPOSITE, *KERNELS) if scope not in required)
        workload = Workload(name, 960, 720, tuple((scope, 1) for scope in required), target_scope, (), RendererWorkloadLogPolicy.reflection_log, policy, inactive)
        _, overrides = timed_environment({}, RendererWorkloadLogPolicy.reflection_arguments(workload), variant, Path("timing.txt"))
        del overrides[LIT_NWB_GPU_TIMING_FILE]
        return Workload(name, workload.width, workload.height, workload.scope_multipliers, target_scope, tuple(overrides.items()), RendererWorkloadLogPolicy.reflection_log, policy, inactive)

    @staticmethod
    def workloads():
        scopes = (FRAME, *OBSERVED_CONTROLS, *AVBOIT, *REFRACTION)
        result = {LIT_TRANSPARENT_MULTI: Workload(LIT_TRANSPARENT_MULTI, 1280, 900, tuple((scope, 1) for scope in scopes), DEPTH_WARP, (("NWB_AVBOIT_SMOKE_TIMING", "1"), ("NWB_TRANSPARENT_MULTI_SPIN_ANGLE", "0"),
             (LIT_NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS, LIT_FIXED_DELTA_SECONDS)), RendererWorkloadLogPolicy.transparent_multi_log, inactive_scopes=(COMPOSITE,))}
        definitions = (("reflection-rough-spatial", LIT_ROUGH, LIT_HARDWARE, .4, False, True, SPATIAL), ("reflection-mirror-spatial", LIT_ROUGH, LIT_HARDWARE, 0.0, False, True, SPATIAL),
            ("reflection-rough-filtered", LIT_ROUGH, LIT_HARDWARE, .4, True, True, SPATIAL), ("reflection-screen-depth", "floor", "screen", 0.0, False, False, DEPTH),
            ("reflection-optical-clear", "optical_clear", LIT_HARDWARE, 0.0, False, False, HARDWARE), ("reflection-optical-csg-cap", "optical_csg_cap", LIT_HARDWARE, 0.0, False, False, HARDWARE),
            (LIT_REFLECTION_OPTICAL_INSIDE, LIT_OPTICAL_INSIDE, LIT_HARDWARE, 0.0, False, False, HARDWARE),)
        for definition in definitions:
            workload = RendererWorkloadRegistry.reflection_workload(*definition)
            result[workload.name] = workload
        caustic_scopes = (FRAME, *OBSERVED_CONTROLS, *AVBOIT, CAUSTIC_PHOTONS, CAUSTIC_RESOLVE)
        for preset in CAUSTIC_PRESETS:
            name = "caustic-" + preset
            result[name] = Workload(name, 1280, 900, tuple((scope, 1) for scope in caustic_scopes), CAUSTIC_RESOLVE, tuple(CausticWorkload.environment(preset).items()), RendererWorkloadLogPolicy.caustic_log, inactive_scopes=(COMPOSITE, DEPTH, BUILD_ARGS, HARDWARE,
                    TEMPORAL, SPATIAL, *REFRACTION), control_scopes=(*OBSERVED_CONTROLS, CAUSTIC_PHOTONS))
        shadow_scopes = (FRAME, *SHADOW_CONTROLS, *SHADOW_PHASES)
        for name, angle, radius in (("shadow-zero-extent", "0", "0"), ("shadow-finite-extent", LIT_SHADOW_SOURCE_ANGLE, LIT_SHADOW_SOURCE_RADIUS), ("shadow-zero-directional", "0", LIT_SHADOW_SOURCE_RADIUS), ("shadow-zero-punctual", LIT_SHADOW_SOURCE_ANGLE, "0")):
            result[name] = Workload(name, 1280, 900, tuple((scope, 1) for scope in shadow_scopes), LIT_RENDER_SHADOW_VISIBILITY, (("NWB_SOFT_SHADOW_TEST_TIMING", "1"), (LIT_NWB_SOFT_SHADOW_TEST_ANGLE, angle), (LIT_NWB_SOFT_SHADOW_TEST_SOURCE_RADIUS, radius),
                    ("NWB_SOFT_SHADOW_TEST_SPIN_ANGLE", "0.6"), (LIT_NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS, LIT_FIXED_DELTA_SECONDS)), RendererWorkloadLogPolicy.soft_shadow_log, inactive_scopes=SHADOW_INACTIVE, control_scopes=SHADOW_CONTROLS)
        return result


def configure_environment(base, workload, timing_file):
    env = dict(base)
    for key in ("VK_INSTANCE_LAYERS", "VK_LOADER_LAYERS_ENABLE"):
        if env.get(key, "").strip():
            raise SmokeTestError(f"explicit validation layer override is incompatible with timing: {key}")
    for key in tuple(env):
        if (key.startswith("NWB_") and ("SMOKE" in key or key.startswith("NWB_TRANSPARENT_"))) \
            or key.startswith("NWB_RENDERER_BASELINE_") or key.startswith("NWB_SOFT_SHADOW_TEST_") or key == LIT_NWB_GPU_TIMING_FILE:
            del env[key]
    if workload.reflection_policy is not None:
        return timed_environment(env, RendererWorkloadLogPolicy.reflection_arguments(workload), workload.reflection_policy.variant, timing_file)
    overrides = dict(workload.environment_overrides)
    overrides[LIT_NWB_GPU_TIMING_FILE] = str(timing_file)
    env.update(overrides)
    return env, overrides


def validate_inactive_scopes(scopes, workload):
    unexpected = [scope for scope in workload.inactive_scopes if scope in scopes]
    if unexpected:
        raise SmokeTestError("inactive scopes recorded GPU work: " + ", ".join(unexpected))


def validate_coverage(scopes, workload, report_count, minimum_frames):
    validate_inactive_scopes(scopes, workload)
    if workload.reflection_policy is not None:
        policy = workload.reflection_policy
        ReflectionGpuCoverage.validate_coverage(scopes, policy.variant, report_count, minimum_frames, policy.history_samples)
    missing = [scope for scope in workload.scopes if scope not in scopes]
    if missing:
        raise SmokeTestError("missing completed GPU scopes: " + ", ".join(missing))
    frames = scopes[FRAME]["gpu_samples"]
    if frames < minimum_frames or scopes[FRAME]["mean_ms"] <= 0:
        raise SmokeTestError("insufficient completed GPU frame samples")
    for name, multiplier in workload.scope_multipliers:
        scope = scopes[name]
        if scope["reports"] < math.ceil(report_count * .75):
            raise SmokeTestError(f"scope {name} is absent from too many publications")
        expected = frames * multiplier
        if abs(scope["gpu_samples"] - expected) > max(2 * multiplier, expected * .02):
            raise SmokeTestError(f"scope {name} sample ratio differs from {multiplier} range(s) per frame")
