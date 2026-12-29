import os

LIT_REFERENCE_GRID9 = "reference_grid9"
LIT_BOXES = "boxes"
LIT_EVERY_FRAME = "every_frame"
LIT_HARD = "hard"
LIT_REFERENCE = "reference"


def capture_environment(arm, light, atlas=LIT_BOXES, cadence=LIT_EVERY_FRAME, map_resolution_divisor=1, blocker_search=LIT_REFERENCE_GRID9, light_source=LIT_HARD):
    environment = dict(os.environ)
    for key in tuple(environment):
        if key.startswith(("NWB_CSG_SHADOW_", "NWB_SOFTWARE_SHADOW_", "NWB_SHADOW_")):
            environment.pop(key)
    environment.update({ "NWB_CSG_SHADOW_ARM": arm, "NWB_CSG_SHADOW_LIGHT": light, "NWB_CSG_SHADOW_LIGHT_SOURCE": light_source, "NWB_CSG_SHADOW_ATLAS": atlas, "NWB_SOFTWARE_SHADOW_BACKEND": "automatic", "NWB_SOFTWARE_SHADOW_COVERAGE": LIT_REFERENCE,
        "NWB_SOFTWARE_SHADOW_BLOCKER_SEARCH": blocker_search, "NWB_SOFTWARE_SHADOW_CAPTURE_CADENCE": cadence, "NWB_SOFTWARE_SHADOW_DIRECTIONAL_RESOLUTION": str(512 // map_resolution_divisor),
        "NWB_SOFTWARE_SHADOW_POINT_RESOLUTION": str(256 // map_resolution_divisor), "NWB_SOFTWARE_SHADOW_BUDGET_MIB": "256", "NWB_SHADOW_TRANSPARENT_SAMPLING": "reference_three", "NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS": "0.016666667", })
    environment.pop("NWB_RENDERER_BASELINE_CAPTURE_FREEZE_FRAME", None)
    environment.pop("NWB_GPU_TIMING_FILE", None)
    return environment
