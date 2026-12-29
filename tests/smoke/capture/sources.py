from pathlib import Path


def window_capture_source_paths():
    directory = Path(__file__).resolve().parent
    paths = list(directory.glob("*.py"))
    paths.append(directory.parent / "window_capture_smoke.py")
    paths.append(directory.parents[2] / "launcher" / "readiness.py")
    return tuple(sorted(paths))
