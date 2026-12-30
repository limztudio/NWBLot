import json

from capture.image_regions import ImageRegions
from capture.outcome import SmokeTestError

LIT_LINE_FEED = "\n"
GLASS_REGION = (0.39, 0.38, 0.61, 0.58)
EXTERIOR_REGIONS = ((0.29, 0.35, 0.35, 0.68), (0.65, 0.35, 0.71, 0.68))
FOREGROUND_REGION = (0.30, 0.58, 0.70, 0.67)


def red_foreground(pixel):
    red, green, blue = pixel
    return red >= 110 and red >= green + 45 and red >= blue + 45


def compare_refraction_frames(reference, refracted):
    width, height, baseline = reference
    if (width, height) != refracted[:2]:
        raise SmokeTestError("refraction captures have different dimensions")
    output = refracted[2]
    if width < 320 or height < 240:
        raise SmokeTestError("refraction capture is too small to resolve stripe displacement")

    glass_count = 0
    dark_to_light = 0
    light_to_dark = 0
    for x, y in ImageRegions.region_pixels(width, height, GLASS_REGION):
        glass_count += 1
        before, after = baseline[y][x], output[y][x]
        if max(before) - min(before) < 25 and max(after) - min(after) < 25:
            before_luma, after_luma = sum(before) / 3.0, sum(after) / 3.0
            dark_to_light += before_luma < 85 and after_luma > 155
            light_to_dark += before_luma > 170 and after_luma < 100

    exterior_count = 0
    exterior_changed = 0
    for region in EXTERIOR_REGIONS:
        for x, y in ImageRegions.region_pixels(width, height, region):
            exterior_count += 1
            exterior_changed += max(abs(a - b) for a, b in zip(baseline[y][x], output[y][x])) > 8

    foreground_before = 0
    foreground_retained = 0
    foreground_added = 0
    for x, y in ImageRegions.region_pixels(width, height, FOREGROUND_REGION):
        before, after = red_foreground(baseline[y][x]), red_foreground(output[y][x])
        foreground_before += before
        foreground_retained += before and after
        foreground_added += after and not before

    metrics = { "glass_pixels": glass_count, "dark_to_light_pixels": dark_to_light, "light_to_dark_pixels": light_to_dark, "exterior_pixels": exterior_count, "exterior_changed_pixels": exterior_changed, "foreground_reference_pixels": foreground_before,
        "foreground_retained_pixels": foreground_retained, "foreground_added_pixels": foreground_added, }
    failures = []
    if min(dark_to_light, light_to_dark) < max(30, glass_count * 0.005):
        failures.append("clear glass did not displace both dark and light stripe edges")
    if exterior_changed > max(16, exterior_count * 0.01):
        failures.append("refraction changed pixels outside the glass silhouette")
    if foreground_before < width * height * 0.002:
        failures.append("reference frame is missing the foreground AVBOIT red panel")
    elif foreground_retained < foreground_before * 0.97 or foreground_added > foreground_before * 0.03:
        failures.append("foreground AVBOIT panel moved, disappeared, or bent through the glass")
    if failures:
        raise SmokeTestError("; ".join(failures) + LIT_LINE_FEED + json.dumps(metrics, indent=2))
    return metrics
