import math
import statistics

from reflection_gpu_coverage import COMPOSITE, CONTROLS, FRAME, PRESENT
from experiment_statistics import PairedExperimentAnalysis
from renderer_workload_registry import REFRACTION_CAPTURE, REFRACTION_RESOLVE
from window_capture_outcome import SmokeFailure


CLASSIFY = "render.avboit.refraction_classify_tiles"
CLEAR_ARGUMENTS = "render.avboit.refraction_tile_arguments_clear"
OBSERVATIONS = (REFRACTION_CAPTURE, PRESENT)
BASE_SCOPES = (FRAME, REFRACTION_RESOLVE, *CONTROLS, *OBSERVATIONS)
TILE_SCOPES = (CLEAR_ARGUMENTS, CLASSIFY)
SCHEDULING_STRATEGIES = ("tiled", "full-frame")


def density_scopes(scheduling):
    if scheduling == "tiled":
        return (*BASE_SCOPES, *TILE_SCOPES), (COMPOSITE,)
    if scheduling == "full-frame":
        return BASE_SCOPES, (COMPOSITE, *TILE_SCOPES)
    raise SmokeFailure("invalid density scheduling strategy: " + str(scheduling))


def work_per_frame(scopes, scheduling):
    required, inactive = density_scopes(scheduling)
    if any(scope not in scopes for scope in required) or any(scope in scopes for scope in inactive):
        raise SmokeFailure("density scope coverage differs from the declared scheduling strategy")
    try:
        frames = scopes[FRAME]["gpu_samples"]
        totals = {scope: scopes[scope]["total_ms"] for scope in required}
        if type(frames) is not int or frames <= 0 or any(not math.isfinite(value) or value < 0 for value in totals.values()):
            raise SmokeFailure("invalid density GPU frame count or duration")
    except (KeyError, TypeError) as error:
        raise SmokeFailure("incomplete density GPU timing evidence") from error
    resolve = totals[REFRACTION_RESOLVE]
    effect = totals[PRESENT]
    if scheduling == "tiled":
        resolve += totals[CLASSIFY]
        effect += totals[CLEAR_ARGUMENTS]
    effect += resolve
    return {"refraction_work_per_frame_ms": resolve / frames, "total_effect_work_per_frame_ms": effect / frames}


class RefractionDensityComparison:
    @staticmethod
    def reference_contract(baseline_scheduling):
        if baseline_scheduling == "full-frame":
            return "The full-frame reference uses the same fixture and compositor as the tiled candidate. The frozen source manifest records the scheduling patch."
        if baseline_scheduling == "tiled":
            return "Both tiled arms use identical fixture instrumentation and publish argument clear and classification. Source manifests record the scheduling difference."
        raise SmokeFailure("invalid baseline scheduling strategy: " + str(baseline_scheduling))

    @staticmethod
    def combined_work_policy(baseline_scheduling):
        admission = "The full-frame baseline omits tile clear and classification" if baseline_scheduling == "full-frame" else "Both arms require tile clear and classification"
        return "Argument clear + classification + resolve + direct presentation. " + admission + ". Whole frame includes all work."

    @staticmethod
    def comparison(trials, blocks, baseline_scheduling):
        contract = RefractionDensityComparison.reference_contract(baseline_scheduling)
        expected = {(block, arm) for block in range(blocks) for arm in ("baseline", "candidate")}
        observed = [(trial["block"], trial["arm"]) for trial in trials]
        if len(observed) != len(set(observed)) or set(observed) != expected:
            raise SmokeFailure("density comparison refuses duplicate or incomplete paired blocks")
        paired = {block: {} for block in range(blocks)}
        for trial in trials:
            strategy = baseline_scheduling if trial["arm"] == "baseline" else "tiled"
            if trial.get("scheduling") != strategy or trial.get("baseline_scheduling") != baseline_scheduling:
                raise SmokeFailure("density comparison requires explicit, matching scheduling strategies")
            work = work_per_frame(trial["scopes"], strategy)
            if any(trial.get(name) != value for name, value in work.items()):
                raise SmokeFailure("reported refraction work differs from the recorded GPU scopes")
            paired[trial["block"]][trial["arm"]] = trial
        metrics = {"frame_gpu_ms": lambda trial: trial["scopes"][FRAME]["mean_ms"], "refraction_classification_plus_resolve_per_frame_ms": lambda trial: trial["refraction_work_per_frame_ms"],
            "argument_clear_plus_classification_plus_resolve_plus_present_per_frame_ms": lambda trial: trial["total_effect_work_per_frame_ms"]}
        metrics.update({scope: lambda trial, scope=scope: trial["scopes"][scope]["mean_ms"] for scope in BASE_SCOPES if scope != FRAME})
        if all(trial["wall_frame"]["eligible"] for trial in trials):
            metrics["wall_callback_frame_ms"] = lambda trial: trial["wall_frame"]["mean_frame_ms"]
        result = {}
        for name, getter in metrics.items():
            baseline = [getter(paired[index]["baseline"]) for index in range(blocks)]
            candidate = [getter(paired[index]["candidate"]) for index in range(blocks)]
            deltas = [after - before for before, after in zip(baseline, candidate)]
            before, after = statistics.fmean(baseline), statistics.fmean(candidate)
            result[name] = {"baseline": before, "candidate": after, "candidate_minus_baseline": statistics.fmean(deltas),
                "percent_change": 100 * (after - before) / before if before else None, "block_differences": deltas}
            if blocks >= 5:
                result[name]["paired_statistics"] = PairedExperimentAnalysis().paired_statistics(deltas)
        wall_rejected = [{"block": trial["block"], "arm": trial["arm"], "reason": trial["wall_frame"].get("reason")} for trial in trials if not trial["wall_frame"]["eligible"]]
        return {"status": f"descriptive_{blocks}_blocks_no_confidence_claim" if blocks < 5 else "paired_intervals_require_control_assessment", "metrics": result,
            "baseline_scheduling": baseline_scheduling, "candidate_scheduling": "tiled", "reference_contract": contract,
            "controls": list(CONTROLS), "affected_observed_scopes": list(OBSERVATIONS),
            "wall_rejected_trials": wall_rejected, "control_assessment": "Report control movement explicitly; host measurement floor is not established by this acquisition.",
            "combined_work_policy": RefractionDensityComparison.combined_work_policy(baseline_scheduling),
            "interpretation": "Combined work is normalized by completed GPU frames. Direct presentation includes compositing. Wall callback time includes pacing and cannot isolate CPU cost or measure presentation cadence. No FPS claim follows from these counters."}
