#!/usr/bin/env python3

import sys

from capture.arguments import WindowCaptureArguments
from capture.frame import WindowFrameCapture
from capture.outcome import SKIP_EXIT_CODE, STRICT_LOG_FAILURE_MESSAGES, SmokeTestError, SmokePrerequisiteError, write_status
from capture.output_reader import ensure_process_running
from capture.runtime import create_capture_backend
from capture.scene_evidence import LIT_FRONT, LIT_SIDE, SurfelCoverageImageEvidence
from capture.session import launch_and_capture, launch_and_capture_application

LIT_MAIN = "__main__"


def main(argv):
    args = WindowCaptureArguments(STRICT_LOG_FAILURE_MESSAGES).parse_args(argv)
    backend = None
    try:
        if args.application_capture:
            result = launch_and_capture_application(args)
        else:
            backend = create_capture_backend()
            if args.window_handle is not None:
                result = WindowFrameCapture(ensure_process_running).capture_existing_handle(args, backend)
            else:
                result = launch_and_capture(args, backend)

        if args.application_capture:
            status = f"captured application framebuffer ({result.width}x{result.height}) -> {args.output}"
        else:
            status = f"captured window 0x{result.handle:x} ({result.width}x{result.height}) -> {args.output}"
        if args.expect_transparent_multi:
            analysis = result.transparent_multi
            status = (f"{status}; transparent regions " f"left={analysis.left_pixels}, center={analysis.center_pixels}, right={analysis.right_pixels}")
        if args.expect_transparent_csg:
            analysis = result.transparent_csg[args.transparent_csg_pose]
            status = (f"{status}; transparent CSG " f"cut_void={analysis.cut_void_pixels}/{analysis.cut_region_pixels}, " f"remaining_center={analysis.remaining_center_pixels}/{analysis.remaining_region_pixels}")
        if args.expect_texture_smoke:
            analysis = result.texture_smoke
            status = (f"{status}; sampled texture hues " f"red={analysis.red_pixels}, green={analysis.green_pixels}, blue={analysis.blue_pixels}; " f"receiver red GI={analysis.receiver_red_pixels}/{analysis.receiver_pixel_count}")
        if args.expect_surfel_coverage_probe:
            probe = SurfelCoverageImageEvidence.validate_surfel_coverage_probe(args.output)
            status = (f"{status}; surfel coverage probe " f"front={probe[LIT_FRONT][0]}/{probe[LIT_FRONT][1]}, " f"side={probe[LIT_SIDE][0]}/{probe[LIT_SIDE][1]}")
        write_status(status)
        return 0
    except SmokePrerequisiteError as exc:
        write_status(f"SKIP: {exc}")
        return SKIP_EXIT_CODE
    except SmokeTestError as exc:
        write_status(f"FAIL: {exc}")
        return 1
    finally:
        if backend:
            backend.close()


if __name__ == LIT_MAIN:
    sys.exit(main(sys.argv[1:]))
