import math
import re

from capture.image_regions import ImageRegions
from capture.outcome import SmokeTestError
from refraction.image_evidence import FOREGROUND_REGION, compare_refraction_frames, red_foreground

PHASES = ("baseline", "active", "moved", "edge", "empty", "disabled", "reenabled")
EXTENT = (967, 727)
MOVED_REGION = (.57, .31, .86, .68)
MOVED_NEW_REGION = (.77, .38, .86, .58)
RETIRED_REGION = (.42, .38, .55, .58)
EDGE_REGION = (.81, .31, 1.0, .68)


class RefractionLifecycleAnalysis:
    @staticmethod
    def require_unchanged(reference, candidate, region, label):
        width, height, rows = reference
        count = changed = 0
        for x, y in ImageRegions.region_pixels(width, height, region):
            count += 1
            changed += max(abs(a - b) for a, b in zip(rows[y][x], candidate[2][y][x])) > 8
        if changed > max(16, count * .01):
            raise SmokeTestError(f"{label} retained stale or changed output: {changed}/{count} pixels")
        return {"pixels": count, "changed_pixels": changed}

    @staticmethod
    def require_displacement(reference, candidate, region, label):
        width, height, rows = reference
        count = dark_to_light = light_to_dark = 0
        for x, y in ImageRegions.region_pixels(width, height, region):
            count += 1
            before, after = rows[y][x], candidate[2][y][x]
            if max(before) - min(before) < 25 and max(after) - min(after) < 25:
                before_luma, after_luma = sum(before) / 3, sum(after) / 3
                dark_to_light += before_luma < 85 and after_luma > 155
                light_to_dark += before_luma > 170 and after_luma < 100
        if min(dark_to_light, light_to_dark) < max(12, count * .005):
            raise SmokeTestError(f"{label} did not displace both stripe directions: {dark_to_light}, {light_to_dark}")
        return {"pixels": count, "dark_to_light_pixels": dark_to_light, "light_to_dark_pixels": light_to_dark}

    @staticmethod
    def expected_sheet_fallback_gray(before, x, y, width, height):
        tangent = math.tan(math.pi / 6)
        ray_x = (2 * (x + .5) / width - 1) * tangent * width / height
        ray_y = (1 - 2 * (y + .5) / height) * tangent
        projection = (4.2 * ray_x + 6) / math.sqrt(ray_x * ray_x + ray_y * ray_y + 1)
        discriminant = projection * projection - (4.2 * 4.2 + 36 - 1.15 * 1.15)
        if discriminant <= 0:
            return None
        cosine = min(1, math.sqrt(discriminant) / 1.15)
        transmission = (1 - (.04 + .96 * (1 - cosine) ** 5)) ** 2
        encoded = before / 255
        linear = encoded / 12.92 if encoded <= .04045 else ((encoded + .055) / 1.055) ** 2.4
        attenuated = transmission * linear / (1 - linear + transmission * linear)
        return 255 * (12.92 * attenuated if attenuated <= .0031308 else 1.055 * attenuated ** (1 / 2.4) - .055)

    @staticmethod
    def require_partial_tile_displacement(reference, candidate, allow_screen_fallback=False):
        width, height, rows = reference
        region = (960 / width, .38, 1, .58)
        available_dark = available_light = dark_to_light = light_to_dark = 0
        for x, y in ImageRegions.region_pixels(width, height, region):
            before, after = rows[y][x], candidate[2][y][x]
            if max(before) - min(before) >= 25:
                continue
            before_luma, after_luma = sum(before) / 3, sum(after) / 3
            available_dark += before_luma < 85
            available_light += before_luma > 170
            if max(after) - min(after) < 25:
                dark_to_light += before_luma < 85 and after_luma > 155
                light_to_dark += before_luma > 170 and after_luma < 100
        if max(available_dark, available_light) < 12:
            raise SmokeTestError("partial right tile lacks measurable baseline stripe pixels")
        metrics = {"available_dark_pixels": available_dark, "available_light_pixels": available_light, "dark_to_light_pixels": dark_to_light, "light_to_dark_pixels": light_to_dark}
        displaced = all(available < 12 or changed >= max(12, available * .005) for available, changed in ((available_dark, dark_to_light), (available_light, light_to_dark)))
        if displaced:
            return {**metrics, "mode": "displaced_stripes"}
        if allow_screen_fallback:
            tested = accepted = 0
            for x, y in ImageRegions.region_pixels(width, height, region):
                before, after = rows[y][x], candidate[2][y][x]
                if max(before) - min(before) > 1 or min(before) < 20:
                    continue
                expected = RefractionLifecycleAnalysis.expected_sheet_fallback_gray(sum(before) / 3, x, y, width, height)
                if expected is None:
                    continue
                tested += 1
                accepted += max(after) - min(after) <= 1 and min(after) > 0 and sum(before) / 3 - sum(after) / 3 >= 1 and abs(sum(after) / 3 - expected) <= 1.5
            if tested >= 12 and accepted >= tested * .95:
                return {**metrics, "mode": "bounded_sheet_fallback", "fallback_reference_pixels": tested, "fallback_accepted_pixels": accepted, "encoded_tolerance": 1.5}
        raise SmokeTestError(f"partial right tile lacked displaced stripes or qualified screen fallback: {dark_to_light}/{available_dark} dark, {light_to_dark}/{available_light} light")

    @staticmethod
    def require_foreground(reference, candidate, label):
        width, height, rows = reference
        before_count = retained = added = 0
        for x, y in ImageRegions.region_pixels(width, height, FOREGROUND_REGION):
            before, after = red_foreground(rows[y][x]), red_foreground(candidate[2][y][x])
            before_count += before
            retained += before and after
            added += after and not before
        if before_count < width * height * .002 or retained < before_count * .97 or added > before_count * .03:
            raise SmokeTestError(f"{label} moved or lost the foreground AVBOIT panel")
        return {"reference_pixels": before_count, "retained_pixels": retained, "added_pixels": added}

    @staticmethod
    def validate_lifecycle_log(text):
        captures = re.findall(r"^RefractionLifecycle: captured (\w+) graphics frame (\d+)$", text.replace("\r\n", "\n"), re.MULTILINE)
        if tuple(name for name, _ in captures) != PHASES:
            raise SmokeTestError("lifecycle capture phases are missing, repeated, or reordered")
        frames = [int(frame) for _, frame in captures]
        if any(after <= before for before, after in zip(frames, frames[1:])):
            raise SmokeTestError("lifecycle captures did not advance completed graphics frames")
        return dict(zip(PHASES, frames))

    @staticmethod
    def analyze_lifecycle(frames, trace_route="hardware"):
        if set(frames) != set(PHASES) or any(frame[:2] != EXTENT for frame in frames.values()):
            raise SmokeTestError("lifecycle requires every capture at the odd 967x727 framebuffer extent")
        baseline = frames["baseline"]
        metrics = {
            "active": compare_refraction_frames(baseline, frames["active"]),
            "reenabled": compare_refraction_frames(baseline, frames["reenabled"]),
            "moved": RefractionLifecycleAnalysis.require_displacement(baseline, frames["moved"], MOVED_REGION, "moved glass"),
            "newly_active_tiles": RefractionLifecycleAnalysis.require_displacement(baseline, frames["moved"], MOVED_NEW_REGION, "newly active moved tiles"),
            "retired_tiles": RefractionLifecycleAnalysis.require_unchanged(baseline, frames["moved"], RETIRED_REGION, "moved glass original tiles"),
            "edge": RefractionLifecycleAnalysis.require_displacement(baseline, frames["edge"], EDGE_REGION, "edge glass"),
            "empty": RefractionLifecycleAnalysis.require_unchanged(baseline, frames["empty"], (0, 0, 1, 1), "empty frame"),
            "disabled": RefractionLifecycleAnalysis.require_unchanged(baseline, frames["disabled"], (0, 0, 1, 1), "disabled frame"),
            "reactivation": RefractionLifecycleAnalysis.require_unchanged(frames["active"], frames["reenabled"], (0, 0, 1, 1), "reenabled frame"),
        }
        tail = RefractionLifecycleAnalysis.require_partial_tile_displacement(baseline, frames["edge"], allow_screen_fallback=trace_route == "screen-space")
        metrics["partial_tile"] = tail
        metrics["foreground"] = {name: RefractionLifecycleAnalysis.require_foreground(baseline, frames[name], name) for name in PHASES[1:]}
        return metrics
