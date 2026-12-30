import json

from capture.outcome import SmokeTestError

LIT_PIXELS_OVER_EIGHT = "pixels_over_eight"
LIT_CHANGED_FRACTION = "changed_fraction"
LIT_MEAN_ABSOLUTE_RGB_ERROR = "mean_absolute_rgb_error"
REFRACTION_RECTANGLE = (325, 235, 635, 485)
MAXIMUM_MEAN_ERROR = 0.4
MAXIMUM_CHANGED_FRACTION = 0.01
MINIMUM_DISTINCT_PIXELS = 64


def refraction_difference(reference, candidate):
    if reference[:2] != candidate[:2] or reference[:2] != (960, 720):
        raise SmokeTestError("CSG refraction requires matched 960x720 framebuffers")
    left, top, right, bottom = REFRACTION_RECTANGLE
    changed = total = maximum = 0
    for y in range(top, bottom):
        for x in range(left, right):
            deltas = tuple(abs(a - b) for a, b in zip(reference[2][y][x], candidate[2][y][x]))
            largest = max(deltas)
            changed += largest > 8
            total += sum(deltas)
            maximum = max(maximum, largest)
    count = (right - left) * (bottom - top)
    return {"rectangle": list(REFRACTION_RECTANGLE), "pixels": count, LIT_PIXELS_OVER_EIGHT: changed, LIT_CHANGED_FRACTION: changed / count, LIT_MEAN_ABSOLUTE_RGB_ERROR: total / (count * 3), "maximum_channel_error": maximum}


def require_refraction_match(reference, candidate):
    metrics = refraction_difference(reference, candidate)
    if metrics[LIT_MEAN_ABSOLUTE_RGB_ERROR] > MAXIMUM_MEAN_ERROR or metrics[LIT_CHANGED_FRACTION] > MAXIMUM_CHANGED_FRACTION:
        raise SmokeTestError("refraction control images disagree in the retained volume comparison region: " + json.dumps(metrics))
    return metrics


def require_refraction_distinct(reference, candidate, label):
    metrics = refraction_difference(reference, candidate)
    if metrics[LIT_PIXELS_OVER_EIGHT] < MINIMUM_DISTINCT_PIXELS:
        raise SmokeTestError(label + " failed to distinguish the optical path: " + json.dumps(metrics))
    return metrics
