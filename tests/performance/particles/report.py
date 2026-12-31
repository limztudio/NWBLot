import argparse
import csv
import math
import statistics
import sys
import xml.etree.ElementTree as element_tree
from pathlib import Path


def parse_runs(path):
    result = element_tree.parse(path)
    if result.find(".//failure") is not None or result.find(".//error") is not None:
        raise ValueError("The benchmark failed. Inspect the test log before summarizing samples.")
    runs = {}
    for prop in result.iter("property"):
        key = prop.get("name", "")
        if key.startswith("particles_"):
            _, mode, interval, count = key.split("_")
            segments = 0
        elif key.startswith("trails_"):
            _, length, mode, interval, count = key.split("_")
            segments = int(length)
            if not 1 <= segments <= 32:
                raise ValueError(f"Invalid trail length in {key}")
        else:
            continue
        scenario = (mode, int(interval), int(count), segments)
        if scenario[1] < 0 or scenario[2] <= 0:
            raise ValueError(f"Invalid particle workload {key}")
        if mode not in ("auto", "host") or scenario in runs:
            raise ValueError(f"Unknown or duplicate particle scenario {key}")
        samples = [tuple(map(int, sample.split(","))) for sample in prop.get("value", "").rstrip("|").split("|")]
        for sample in samples:
            if len(sample) != 10 or min(sample) < 0 or sample[0] + sample[1] != scenario[2] or sample[2] > sample[3]:
                raise ValueError(f"Inconsistent particle sample in {key}")
            if sample[9] != 1 or sample[5] > 1 or (mode == "host" and sample[1] != 0) or (not sample[1] and sample[5]):
                raise ValueError(f"Invalid admission or timing count in {key}")
        runs[scenario] = samples
    if not runs:
        raise ValueError("The report contains no particle samples")
    return runs


def microseconds(samples, column):
    return round(statistics.median(row[column] for row in samples) / 1000, 3)


def summarize(runs):
    for segments, interval, count in sorted({(length, interval, count) for _, interval, count, length in runs}):
        reference = runs.get(("host", interval, count, segments))
        automatic = runs.get(("auto", interval, count, segments))
        if not reference or not automatic or len(reference) != len(automatic):
            raise ValueError(f"Missing or mismatched samples for interval {interval}, size {count} and trail length {segments}")
        timed = [row for row in automatic if row[5] != 0]
        durations = sorted(row[3] for row in automatic)
        p95 = durations[math.ceil(len(durations) * 0.95) - 1]
        devices = {"GPU" if row[1] else "CPU" for row in automatic}
        yield {
            "particles": count,
            "trail_segments": segments,
            "events_per_step": (count + interval - 1) // interval if interval else 0,
            "backend": "/".join(sorted(devices)),
            "samples": len(automatic),
            "host_reference_us": microseconds(reference, 3),
            "issue_us": microseconds(automatic, 2),
            "gpu_us": microseconds(timed, 4) if timed else "",
            "gpu_samples": len(timed),
            "wait_us": microseconds(automatic, 6),
            "step_us": microseconds(automatic, 3),
            "p95_step_us": round(p95 / 1000, 3),
            "upload_bytes": statistics.median(row[7] for row in automatic),
            "readback_bytes": statistics.median(row[8] for row in automatic),
            "rejected_births": statistics.median(row[9] for row in automatic),
        }


def main():
    parser = argparse.ArgumentParser(description="Summarize the particle benchmark's GoogleTest XML as CSV.")
    parser.add_argument("xml", type=Path)
    args = parser.parse_args()
    rows = list(summarize(parse_runs(args.xml)))
    writer = csv.DictWriter(sys.stdout, fieldnames=rows[0].keys(), lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)


if __name__ == "__main__":
    main()
