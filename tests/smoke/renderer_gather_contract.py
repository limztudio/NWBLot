from reflection_gpu_coverage import BUILD_ARGS, CLASSIFY, COMPOSITE, DEPTH, FRAME, HARDWARE, OBSERVED_CONTROLS, SPATIAL, TEMPORAL
from renderer_workload_registry import AVBOIT, REFRACTION


LIT_WINDOW_TIMEOUT_SECONDS = 30.

LIT_PROCESS_POLL_SECONDS = .1

LIT_OPAQUE = "opaque"
LIT_HYBRID = "hybrid"
LIT_RUNTIME = "runtime"
LIT_GRAPHICS_FRAME = "graphics.frame"
LIT_GRAPHICS_PREPARE_RESOURCES = "graphics.prepare_resources"
LIT_GRAPHICS_RENDER_PASSES = "graphics.render_passes"
LIT_GRAPHICS_RENDER = "graphics.render"
LIT_RENDER_AVBOIT_CLEAR = "render.avboit_clear"
LIT_SAMPLES = "samples"
LIT_USED = "used"
LIT_RESERVED = "reserved"
LIT_HISTORICAL_ARENA_PEAK = "historical_arena_peak"
LIT_TIMING = "timing"
LIT_MEMORY = "memory"
LIT_TYPE = "type"
LIT_COMPLETE = "complete"
LIT_CONFIGURATION = "configuration"
LIT_CPU = "cpu"
LIT_GPU = "gpu"
LIT_MEMORY_BASELINE = "memory_baseline"
LIT_WORKLOAD = "workload"
LIT_MODE = "mode"
LIT_RUNTIME_RENDERERS = "runtime_renderers"
LIT_RUNTIME_OWNERS = "runtime_owners"
LIT_RENDERERS = "renderers"
LIT_TRANSPARENT_RENDERERS = "transparent_renderers"
LIT_SOURCE_FRAME = "source_frame"
LIT_PUBLISH_FRAME = "publish_frame"
LIT_SCOPES_MS = "scopes_ms"
LIT_TOTAL_MS = "total_ms"
LIT_MEAN_MS = "mean_ms"
LIT_SCOPE = "scope"
LIT_GPU_SAMPLES = "gpu_samples"
LIT_REPORTS = "reports"
LIT_ARENAS = "arenas"
LIT_PRESENT = "present"
LIT_ALLOCATION_DELTAS = "allocation_deltas"
LIT_REALLOCATION_DELTAS = "reallocation_deltas"
LIT_DEALLOCATION_DELTAS = "deallocation_deltas"
LIT_RETAINED_USED_BYTES = "retained_used_bytes"
LIT_RETAINED_RESERVED_BYTES = "retained_reserved_bytes"
LIT_AVAILABLE_FRAMES = "available_frames"
LIT_BASELINE_AVAILABLE = "baseline_available"
LIT_UTF_8 = "utf-8"
LIT_BLOCK = "block"
LIT_POSITION = "position"
LIT_ARM = "arm"
LIT_RESULT = "result"
LIT_STATUS = "status"
LIT_BASELINE = "baseline"
LIT_CANDIDATE = "candidate"
LIT_CI95_MEAN_MS = "ci95_mean_ms"
LIT_GPU_CONTROLS = "gpu_controls"
LIT_NWB = "NWB_"
LIT_NWB_LINUX_BACKEND = "NWB_LINUX_BACKEND"
LIT_EXECUTABLE = "executable"
LIT_VK = "VK_"
LIT_RENDERER_GATHER_BENCHMARK = "renderer gather benchmark"
LIT_RUNTIME_SIGNATURE = "runtime_signature"
LIT_STORE_TRUE = "store_true"
LIT_RESOURCES = "resources"
LIT_AUTHORED_VOLUME_HASHES = "authored_volume_hashes"
LIT_MAIN = "__main__"

WORKLOADS = (LIT_OPAQUE, LIT_HYBRID, "shared", "unique", "overrides", LIT_RUNTIME)
CPU = (LIT_GRAPHICS_FRAME, "graphics.frame_preamble", LIT_GRAPHICS_PREPARE_RESOURCES, LIT_GRAPHICS_RENDER_PASSES, LIT_GRAPHICS_RENDER, "frame.project_update", "graphics.present", "graphics.begin_frame")
GPU_CONTROLS = (FRAME, *OBSERVED_CONTROLS)
GPU_BASE = (*GPU_CONTROLS, CLASSIFY, HARDWARE)
GPU_TRANSPARENT = (*AVBOIT, *REFRACTION)
GPU_INACTIVE = (COMPOSITE, BUILD_ARGS, DEPTH, TEMPORAL, SPATIAL)
GPU_OBSERVED = (*GPU_BASE, *GPU_TRANSPARENT, *GPU_INACTIVE, LIT_RENDER_AVBOIT_CLEAR)
TRANSPARENT_ARENA = "prepareTransparentMaterialPassesImpl"
ARENAS = ("gatherDraws", TRANSPARENT_ARENA, "buildDeferredLightingTaskGraph", "impl/ecs_render/task_graph")
FROZEN_SETTINGS = {"width": 960, "height": 720, "warmup": 96, LIT_SAMPLES: 256, "drain": 32, "reflection_mode": "hardware", "hardware_budget": 4096, "optical_queries": 16, "temporal": False, "spatial": False, "feedback": False, "diagnostics": False,
    "fixed_delta_seconds": .016666667, "sampling_seed": 0, "refraction": True}
COUNTERS = ("allocations", "reallocations", "deallocations")
GAUGES = (LIT_USED, LIT_RESERVED, LIT_HISTORICAL_ARENA_PEAK)
