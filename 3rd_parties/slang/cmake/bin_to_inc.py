import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 3:
        sys.stderr.write("usage: bin_to_inc.py <input.bin> <output.h>\n")
        return 1
    in_path = pathlib.Path(sys.argv[1])
    out_path = pathlib.Path(sys.argv[2])
    data = in_path.read_bytes()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    hex_table = [f"0x{b:02x}," for b in range(256)]
    chunks = []
    for i in range(0, len(data), 16):
        row = " ".join(hex_table[b] for b in data[i : i + 16])
        chunks.append(row)
    out_path.write_text("\n".join(chunks) + "\n", encoding="ascii")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
