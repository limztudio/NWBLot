import argparse
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


PARITY_CASES = (
    "EcsGraphics.SharedNumericCpuGpuParity",
    "EcsGraphics.SharedIntegerCpuGpuParity",
    "EcsGraphics.SharedSimdSwizzles",
)
PARITY_FILTER = ":".join(("EcsGraphics.SharedNumeric*", *PARITY_CASES[1:]))
CALIBRATION = "EcsGraphics.DISABLED_AdhdDispatchCalibration"
VERIFY_PROFILE = "EcsGraphics.AdhdDispatchProfile"
MODES = ("direct_resident", "direct_staged", "graph_resident", "graph_staged")
ROUNDS = (1, 32)
COUNTS = tuple(1 << power for power in range(6, 18))
TIMINGS = {f"timing_{mode}_{rounds}_{count}" for mode in MODES for rounds in ROUNDS for count in COUNTS}
UINT32_MAX = (1 << 32) - 1


def unsigned(value, name):
    if type(value) not in (str, int) or not re.fullmatch(r"[0-9]{1,10}", str(value)) or int(value) > UINT32_MAX:
        raise ValueError(f"invalid unsigned {name}: {value!r}")
    return int(value)


def identify(properties):
    adapter = {}
    for key in ("adapter_name", "driver_name", "uuid", "luid"):
        value = properties.get(key)
        if not isinstance(value, str) or (key != "luid" and not value.strip()):
            raise ValueError(f"missing or invalid {key}")
        adapter[key] = value
    if not re.fullmatch("[0-9a-f]{32}", adapter["uuid"]) or not re.fullmatch("(?:[0-9a-f]{16})?", adapter["luid"]):
        raise ValueError("invalid adapter UUID or LUID")
    for key in ("vendor_id", "device_id", "driver_id", "driver_version", "wave_size", "software"):
        adapter[key] = unsigned(properties.get(key), key)
    adapter["translation"] = unsigned(properties.get("translation", 0), "translation")
    if adapter["software"] > 1 or adapter["translation"] > 1:
        raise ValueError("invalid software or translation flag")
    wave = adapter["wave_size"]
    if not wave or wave & (wave - 1):
        raise ValueError("invalid wave size")
    return adapter


def native(adapter):
    names = f"{adapter['adapter_name']} {adapter['driver_name']}"
    return (
        not adapter["software"] and not adapter["translation"]
        and adapter["driver_id"] not in (0, 10, 13, 14, 22, 23, 27, 28, 29, 30)
        and adapter["vendor_id"] != 0 and adapter["uuid"] != "0" * 32
        and not re.search(r"swiftshader|llvmpipe|lavapipe|moltenvk|dozen|\bdzn\b|vulkan on d3d12|gfxstream", names, re.I)
    )


def require_parity(cases):
    missing = set(PARITY_CASES).difference(cases)
    if missing:
        raise ValueError(f"missing hardware tests: {', '.join(sorted(missing))}")


def read_cases(path):
    cases = {}
    for case in ET.parse(path).iter("testcase"):
        name = f"{case.get('classname')}.{case.get('name')}"
        if name in cases:
            raise ValueError(f"duplicate test: {name}")
        failed = any(node.tag in ("failure", "error", "skipped") for node in case)
        if failed or case.get("status") != "run" or case.get("result") != "completed":
            raise ValueError(f"hardware test failed, skipped or did not run: {name}")
        properties = {}
        for prop in case.findall("properties/property"):
            key = prop.get("name")
            if not key or key in properties or prop.get("value") is None:
                raise ValueError(f"invalid or duplicate property in {name}: {key}")
            properties[key] = prop.get("value")
        cases[name] = properties
    return cases


def measure(properties):
    keys = {name for name in properties if name.startswith("timing_")}
    if keys != TIMINGS:
        raise ValueError(f"incomplete or unexpected calibration timings: {sorted(keys ^ TIMINGS)[:3]}")
    samples = {}
    for key in sorted(keys):
        groups = properties[key].split("/")
        if len(groups) != 2:
            raise ValueError(f"expected CPU/GPU samples for {key}")
        samples[key] = {}
        for side, values in zip(("cpu", "gpu"), groups):
            parts = values.split(",")
            if len(parts) != 7 or any(not re.fullmatch("[0-9]{1,20}", x) or not 0 < int(x) < 1 << 64 for x in parts):
                raise ValueError(f"expected seven positive {side} nanosecond samples for {key}")
            samples[key][side] = list(map(int, parts))
    cutoffs = {}
    for mode in MODES:
        cutoff = 0
        for count in COUNTS:
            workloads = [samples[f"timing_{mode}_{rounds}_{count}"] for rounds in ROUNDS]
            if any(10 * median(s["cpu"]) > 7 * median(s["gpu"]) for s in workloads):
                break
            cutoff = min(count, 65536)
        cutoffs[mode] = cutoff
    for path in ("direct", "graph"):
        key = f"{path}_resident"
        cutoffs[key] = min(cutoffs[key], cutoffs[f"{path}_staged"])
    return cutoffs, samples


def run_hardware(args, report):
    env = os.environ.copy()
    env.pop("NWB_ADHD_DISPATCH_PROFILE", None)
    if args.adapter is not None:
        env["NWB_ADHD_TEST_ADAPTER"] = str(args.adapter)
    exe = args.executable.resolve()

    def run(test_filter):
        with tempfile.TemporaryDirectory() as tmp:
            xml = Path(tmp) / "results.xml"
            command = [str(exe), f"--gtest_output=xml:{xml}", f"--gtest_filter={test_filter}"]
            if test_filter == CALIBRATION:
                command.append("--gtest_also_run_disabled_tests")
            subprocess.run(command, cwd=args.working_directory or exe.parent, env=env.copy(), check=True)
            cases = read_cases(xml)
        if test_filter == PARITY_FILTER:
            require_parity(cases)
        elif set(cases) != {test_filter}:
            raise ValueError(f"expected hardware test {test_filter}")
        for name, properties in cases.items():
            adapter = identify(properties)
            if report.setdefault("adapter", adapter) != adapter:
                raise ValueError(f"adapter changed in {name}")
        return cases

    report["tests"] = sorted(run(PARITY_FILTER))
    adapter = report["adapter"]
    report["native"] = native(adapter)
    if not args.calibrate:
        return
    if not report["native"]:
        raise ValueError("calibration requires an identifiable native GPU, excluding software or translated Vulkan drivers")
    timings = run(CALIBRATION)[CALIBRATION]
    cutoffs, report["timings_ns"] = measure(timings)
    report["cutoffs"] = cutoffs
    profile = f"v1:{adapter['uuid']}:{adapter['driver_version']}:" + ":".join(str(cutoffs[mode]) for mode in MODES)
    env["NWB_ADHD_DISPATCH_PROFILE"] = profile
    verification = run(VERIFY_PROFILE)[VERIFY_PROFILE]
    if verification.get("active_profile") != profile:
        raise ValueError("active_profile did not match the measured profile")
    observed = {mode: unsigned(verification.get(f"observed_{mode}"), mode) for mode in MODES}
    report["observed_cutoffs"] = observed
    if observed != cutoffs:
        raise ValueError(f"observed dispatch cutoffs {observed} did not match calibrated cutoffs {cutoffs}")
    report["profile"] = profile


def summarize(paths, report):
    vendors = set()
    report["adapters"] = []
    for path in paths:
        lane = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(lane, dict) or lane.get("status") != "passed" or not isinstance(lane.get("adapter"), dict):
            raise ValueError(f"expected a passing hardware report: {path}")
        tests = lane.get("tests")
        if not isinstance(tests, list) or not all(isinstance(name, str) for name in tests):
            raise ValueError(f"invalid test list: {path}")
        require_parity(tests)
        adapter = identify(lane["adapter"])
        is_native = native(adapter)
        if is_native:
            vendors.add(adapter["vendor_id"])
        report["adapters"].append({"source": str(path), "native": is_native, **adapter})
    report["native_vendor_ids"] = sorted(vendors)
    report["native_vendor_count"] = len(vendors)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Run ADHD GPU conformance or summarize hardware reports.")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--executable", type=Path)
    mode.add_argument("--summarize", nargs="+", type=Path, metavar="REPORT")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--working-directory", type=Path)
    parser.add_argument("--adapter", type=int, metavar="INDEX")
    parser.add_argument("--calibrate", action="store_true")
    parser.add_argument("--require-vendors", type=int, metavar="N")
    args = parser.parse_args(argv)
    if args.summarize and (args.calibrate or args.adapter is not None or args.working_directory):
        parser.error("hardware run options cannot be combined with --summarize")
    if args.require_vendors is not None and (not args.summarize or args.require_vendors < 1):
        parser.error("--require-vendors needs --summarize and a positive count")
    if args.adapter is not None and not 0 <= args.adapter <= 0x7fffffff:
        parser.error("invalid adapter index")
    if args.output.resolve() in [path.resolve() for path in (args.summarize or [args.executable])]:
        parser.error("--output must be distinct from inputs")
    report = {}
    try:
        if args.summarize:
            summarize(args.summarize, report)
            if args.require_vendors and report["native_vendor_count"] < args.require_vendors:
                raise ValueError(f"found {report['native_vendor_count']} native vendors, require {args.require_vendors}")
        else:
            run_hardware(args, report)
        report["status"] = "passed"
    except (ValueError, OSError, ET.ParseError, subprocess.CalledProcessError) as error:
        report.update(status="failed", error=str(error))
        print(error, file=sys.stderr)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return int(report["status"] != "passed")


if __name__ == "__main__":
    sys.exit(main())
