import argparse
from enum import IntEnum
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
    "EcsGraphics.Group2CpuGpuScopeAndRuntimeTracking",
    "EcsGraphics.Group4RunCpuBindlessAndDispatchAutoRuntime",
    "EcsGraphics.BorrowedDualCpuGpuTransitions",
    "EcsGraphics.DualTextureReadbackRevision",
    "EcsGraphics.DualOwnershipAndCancellation",
)
PARITY_FILTER = ":".join(("EcsGraphics.SharedNumeric*", *PARITY_CASES[1:]))
CALIBRATION = "EcsGraphics.DISABLED_AdhdDispatchCalibration"
VERIFY_PROFILE = "EcsGraphics.AdhdDispatchProfile"
MODES = ("direct_resident", "direct_staged", "graph_resident", "graph_staged")
ROUNDS = (1, 32)
COUNTS = tuple(1 << power for power in range(6, 18))
TIMINGS = {f"timing_{mode}_{rounds}_{count}" for mode in MODES for rounds in ROUNDS for count in COUNTS}
UINT32_MAX = (1 << 32) - 1
PARITY_FIELDS = {"adapter", "tests", "native", "status"}
CALIBRATED_FIELDS = PARITY_FIELDS | {"timings_ns", "cutoffs", "observed_cutoffs", "profile"}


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
    for key in ("vendor_id", "device_id", "driver_id", "driver_version", "wave_size", "software", "translation"):
        adapter[key] = unsigned(properties.get(key), key)
    if adapter["software"] > 1 or adapter["translation"] > 1:
        raise ValueError("invalid software or translation flag")
    wave = adapter["wave_size"]
    if not wave or wave & (wave - 1):
        raise ValueError("invalid wave size")
    return adapter


class NonNativeDriver(IntEnum):
    UNKNOWN = 0
    GOOGLE_SWIFTSHADER = 10
    MESA_LLVMPIPE = 13
    MOLTENVK = 14
    MESA_VENUS = 22
    MESA_DOZEN = 23
    VULKAN_SC_EMULATION_ON_VULKAN = 27
    MESA_KOSMICKRISP = 28
    MESA_GFXSTREAM = 29
    APE_SOFT = 30


NON_NATIVE_DRIVERS = frozenset(NonNativeDriver)
NON_NATIVE_NAME = re.compile(
    r"\b(?:swiftshader|llvmpipe|lavapipe|moltenvk|dozen|dzn|vulkan on d3d12|gfxstream|kosmickrisp)\b", re.I,
)


def native(adapter):
    return (
        not adapter["software"] and not adapter["translation"]
        and adapter["driver_id"] not in NON_NATIVE_DRIVERS
        and adapter["vendor_id"] != 0 and adapter["uuid"] != "0" * 32
        and not NON_NATIVE_NAME.search(adapter["driver_name"])
        and not NON_NATIVE_NAME.search(adapter["adapter_name"])
    )


def require_parity(cases):
    missing = set(PARITY_CASES).difference(cases)
    if missing:
        raise ValueError(f"missing hardware tests: {', '.join(sorted(missing))}")
    if len(cases) != len(set(cases)) or any(
        name not in PARITY_CASES and not name.startswith("EcsGraphics.SharedNumeric") for name in cases
    ):
        raise ValueError("duplicate or unexpected hardware tests")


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
    samples = {}
    for key in sorted(keys):
        groups = properties[key].split("/")
        if len(groups) != 2:
            raise ValueError(f"expected CPU/GPU samples for {key}")
        samples[key] = {}
        for side, values in zip(("cpu", "gpu"), groups):
            parts = values.split(",")
            if any(not re.fullmatch("[0-9]{1,20}", x) for x in parts):
                raise ValueError(f"invalid {side} nanosecond sample for {key}")
            samples[key][side] = list(map(int, parts))
    return calibrated_cutoffs(samples), samples


def calibrated_cutoffs(samples):
    if not isinstance(samples, dict) or samples.keys() != TIMINGS:
        raise ValueError("incomplete or unexpected calibration timings")
    for key, sides in samples.items():
        if not isinstance(sides, dict) or sides.keys() != {"cpu", "gpu"}:
            raise ValueError(f"expected CPU/GPU samples for {key}")
        for side, values in sides.items():
            if not isinstance(values, list) or len(values) != 7 or any(
                type(x) is not int or not 0 < x < 1 << 64 for x in values
            ):
                raise ValueError(f"expected seven positive {side} nanosecond samples for {key}")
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
    return cutoffs


def encode_profile(adapter, cutoffs):
    return f"v1:{adapter['uuid']}:{adapter['driver_version']}:" + ":".join(str(cutoffs[mode]) for mode in MODES)


def run_hardware(args, report):
    env = os.environ.copy()
    env.pop("NWB_ADHD_DISPATCH_PROFILE", None)
    env.pop("NWB_ADHD_TEST_ADAPTER", None)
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
    profile = encode_profile(adapter, cutoffs)
    env["NWB_ADHD_DISPATCH_PROFILE"] = profile
    verification = run(VERIFY_PROFILE)[VERIFY_PROFILE]
    if verification.get("active_profile") != profile:
        raise ValueError("active_profile did not match the measured profile")
    observed = {mode: unsigned(verification.get(f"observed_{mode}"), mode) for mode in MODES}
    report["observed_cutoffs"] = observed
    if observed != cutoffs:
        raise ValueError(f"observed dispatch cutoffs {observed} did not match calibrated cutoffs {cutoffs}")
    report["profile"] = profile


def read_report_object(pairs):
    fields = dict(pairs)
    if len(fields) != len(pairs):
        raise ValueError("duplicate field in hardware report")
    return fields


def validate_report(lane):
    if not isinstance(lane, dict) or lane.get("status") != "passed" or not isinstance(lane.get("adapter"), dict):
        raise ValueError("expected a passing hardware report")
    if lane.keys() not in (PARITY_FIELDS, CALIBRATED_FIELDS):
        raise ValueError("incomplete or unexpected hardware report fields")
    tests = lane["tests"]
    if not isinstance(tests, list) or not all(isinstance(name, str) for name in tests):
        raise ValueError("invalid hardware test list")
    require_parity(tests)
    adapter = identify(lane["adapter"])
    if adapter != lane["adapter"] or lane["native"] is not native(adapter):
        raise ValueError("invalid adapter record or native flag")
    if "profile" in lane:
        if not lane["native"]:
            raise ValueError("calibrated reports require a native GPU")
        cutoffs = calibrated_cutoffs(lane["timings_ns"])
        for key in ("cutoffs", "observed_cutoffs"):
            if lane[key] != cutoffs or any(type(x) is not int for x in lane[key].values()):
                raise ValueError(f"{key} did not match measured timings")
        if lane["profile"] != encode_profile(adapter, cutoffs):
            raise ValueError("profile did not match adapter and measured timings")


def summarize(paths, report):
    native_devices = {}
    report["adapters"] = []
    for path in paths:
        try:
            lane = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=read_report_object)
            validate_report(lane)
        except ValueError as error:
            raise ValueError(f"{path}: {error}") from error
        adapter = lane["adapter"]
        if lane["native"]:
            uuid = adapter["uuid"]
            identity = adapter["vendor_id"], adapter["device_id"]
            if native_devices.setdefault(uuid, identity) != identity:
                raise ValueError(f"{path}: conflicting vendor or device IDs for native GPU UUID {uuid}")
        report["adapters"].append({"source": str(path), "native": lane["native"], **adapter})
    report["native_vendor_ids"] = sorted({vendor for vendor, _ in native_devices.values()})
    report["native_vendor_count"] = len(report["native_vendor_ids"])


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
    parser.add_argument("--require-vendor-ids", nargs="+", type=lambda value: int(value, 0), metavar="ID",
                        help="require a native report for each specified decimal or hexadecimal vendor ID")
    args = parser.parse_args(argv)
    if args.summarize and (args.calibrate or args.adapter is not None or args.working_directory):
        parser.error("hardware run options cannot be combined with --summarize")
    if args.require_vendors is not None and (not args.summarize or args.require_vendors < 1):
        parser.error("--require-vendors needs --summarize and a positive count")
    if args.require_vendor_ids and (not args.summarize or any(not 0 < value <= UINT32_MAX for value in args.require_vendor_ids)):
        parser.error("--require-vendor-ids needs --summarize and positive 32-bit IDs")
    if args.adapter is not None and not 0 <= args.adapter <= 0x7fffffff:
        parser.error("invalid adapter index")
    if args.output.resolve() in [path.resolve() for path in (args.summarize or [args.executable])]:
        parser.error("--output must be distinct from inputs")
    report = {}
    try:
        if args.summarize:
            summarize(args.summarize, report)
            missing = set(args.require_vendor_ids or ()).difference(report["native_vendor_ids"])
            if missing:
                raise ValueError("missing native GPU vendor IDs: " + ", ".join(f"0x{vendor:04x}" for vendor in sorted(missing)))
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
