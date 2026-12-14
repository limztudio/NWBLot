import hashlib
from pathlib import Path
import sys


def suite_sha256(directory=Path(__file__).resolve().parents[1] / "unit" / "ecs_graphics"):
    inputs = [*directory.glob("gpu_*.adhd"), directory / "hot_reload_test_helpers.adhd", directory / "hot_reload_test_helpers.h"]
    digest = hashlib.sha256()
    for path in sorted(inputs, key=lambda p: p.name):
        data = path.read_bytes().replace(b"\r\n", b"\n")
        digest.update(path.name.encode("utf-8") + b"\0")
        digest.update(hashlib.sha256(data).digest())
    return digest.hexdigest()


if __name__ == "__main__":
    header = Path(sys.argv[1])
    text = f'#define NWB_ADHD_HARDWARE_INPUT_SHA256 "{suite_sha256()}"\n'
    if not header.exists() or header.read_text(encoding="ascii") != text:
        header.write_text(text, encoding="ascii")
