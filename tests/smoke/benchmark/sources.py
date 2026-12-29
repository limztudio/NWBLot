import sys
from pathlib import Path

from capture.sources import window_capture_source_paths


def runner_source_paths(*entrypoints):
    directory = Path(__file__).resolve().parents[1]
    files = {Path(entry).resolve() for entry in entrypoints}
    files.update(window_capture_source_paths())
    for module in tuple(sys.modules.values()):
        source = getattr(module, "__file__", None)
        if source:
            path = Path(source).resolve()
            if path.suffix == ".py" and directory in path.parents:
                files.add(path)
    return tuple(sorted(files))
