import pathlib
import struct

from asset_pipeline.artifacts import LIT_UTF_8

LIT_LINEAR = "linear"
LIT_NEAREST = "nearest"
SAMPLER_MAGIC = 0x53414D31
LIT_CLAMP = "clamp"
LIT_LINE_FEED = "\n"


def sampler_filters(payloads: dict[bytes, bytes]) -> list[int]:
    return sorted(struct.unpack_from("<I", payload, 32)[0] for payload in payloads.values() if len(payload) == 64 and struct.unpack_from("<II", payload) == (SAMPLER_MAGIC, 1))


def write_sampler(path: pathlib.Path, filtering: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    metadata = ("sampler asset;\n" f'asset.min_filter = "{filtering}";\n' f'asset.mag_filter = "{filtering}";\n' f'asset.mip_filter = "{LIT_LINEAR}";\n' f'asset.address_u = "{LIT_CLAMP}";\n' f'asset.address_v = "{LIT_CLAMP}";\n'
        f'asset.address_w = "{LIT_CLAMP}";\n' 'asset.reduction = "standard";\n' "asset.max_anisotropy = 1.0;\n" "asset.mip_bias = 0.0;\n")
    path.write_bytes(metadata.replace(LIT_LINE_FEED, "\r\n").encode(LIT_UTF_8))
