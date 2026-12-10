from __future__ import annotations

import time

from window_capture_smoke import SmokeFailure

LIT_STAGE = "stage"
LIT_CAPTURE = "capture"
LIT_NATIVE_WINDOW = "native_window"

CHECKPOINT_SETTLE_SECONDS = 0.25
CHECKPOINT_STAGE_TIMEOUT_SECONDS = 10.0
CHECKPOINT_POLL_SECONDS = 0.1


def prepare_guarded_checkpoint(run, name, changes, dynamic, settle):
    run.expected.update(changes)
    for field in dynamic:
        run.expected.pop(field, None)
    run.native.maintain_pointer()
    time.sleep(settle)
    path = run.args.output_directory / f"{len(run.stages):02d}_{name}.bmp"
    return path, min(run.deadline, time.monotonic() + CHECKPOINT_STAGE_TIMEOUT_SECONDS)
