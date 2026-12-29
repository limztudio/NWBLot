import json
import sys
from pathlib import Path


def write_failure_report(writer, path, value):
    try:
        writer(path, value)
    except OSError as error:
        print(f"could not write failure report '{path}': {error}", file=sys.stderr, flush=True)


def write_json(path, payload, *, sort_keys=False, allow_nan=True, ensure_parent=False):
    target = Path(path)
    if ensure_parent:
        target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(payload, indent=2, sort_keys=sort_keys, allow_nan=allow_nan) + "\n", encoding="utf-8")
