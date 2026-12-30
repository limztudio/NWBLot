import subprocess
from pathlib import Path

from benchmark.benchmark_identity import RendererBenchmarkIdentity
from capture.outcome import SmokeTestError, SmokePrerequisiteError, write_status
from capture.reporting import write_failure_report, write_json


def run_paired_trials(args, arms, orders, identities, shared, *, acquire_fn, status_fn, mismatch_message, finish_fn, write_trial_summary=False):
    trials = []
    signature = None
    by_name = {arm.name: arm for arm in arms}
    try:
        for block, row in enumerate(orders):
            for position, name in enumerate(row):
                RendererBenchmarkIdentity.verify_frozen(arms, identities, shared)
                write_status(status_fn(block, name))
                trial = acquire_fn(args, by_name[name], block, position)
                RendererBenchmarkIdentity.verify_frozen(arms, identities, shared)
                if signature is not None and trial["runtime_signature"] != signature:
                    raise SmokeTestError(mismatch_message)
                signature = trial["runtime_signature"]
                if write_trial_summary:
                    write_json(Path(trial["artifacts"]) / "summary.json", trial, sort_keys=True, allow_nan=False)
                trials.append(trial)
                write_json(args.output_directory / "trials.json", trials, sort_keys=True, allow_nan=False)
        return finish_fn(trials)
    except Exception as error:
        write_failure_report(lambda path, payload: write_json(path, payload, sort_keys=True, allow_nan=False), args.output_directory / "failure.json", {"error": str(error), "completed_trials": len(trials)})
        raise


def run_benchmark_main(parse_fn, run_fn, argv=None):
    try:
        return run_fn(parse_fn(argv))
    except (SmokeTestError, SmokePrerequisiteError, OSError, ValueError, subprocess.SubprocessError) as error:
        write_status(f"FAIL: {error}")
        return 1
