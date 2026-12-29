import hashlib
import pathlib
import struct

LIT_UTF_8 = "utf-8"
LIT_UINT32_LITTLE_ENDIAN = "<I"
LIT_NWBA = "*.nwba"
LIT_VOL = "*.vol"
ASSET_CACHE_DIRECTORY = "__asset_cache"
LIT_ASSETS_LIST = "assets.list"
ARTIFACT_MAGIC = 0x4142574E
ARTIFACT_VERSION = 2
ARTIFACT_HEADER = struct.Struct("<IHHII32sQQ")
ARTIFACT_ENTRY_PREFIX = struct.Struct("<I64s64sI")
ARTIFACT_ENTRY_SUFFIX = struct.Struct("<QQ")
FNV64_OFFSET_BASIS = 14695981039346656037
FNV64_PRIME = 1099511628211
VOLUME_HEADER = struct.Struct("<8sQQQQQ")
VOLUME_INDEX_ENTRY = struct.Struct("<64sQQ")


def compute_fnv64(data: bytes) -> int:
    value = FNV64_OFFSET_BASIS
    for byte in data:
        value ^= byte
        value = (value * FNV64_PRIME) & 0xFFFFFFFFFFFFFFFF
    return value


def name_token(identity: bytes) -> bytes:
    return "_".join(f"{lane:016x}" for lane in struct.unpack("<8Q", identity)).encode("ascii")


def encode_artifact_bytes(
    flags: int,
    param_sha256: bytes,
    source_path: bytes,
    entries: list[tuple[int, bytes, bytes, bytes, bytes]],
) -> bytes:
    payload_section = bytearray()
    payload_section.extend(struct.pack("<I", len(source_path)))
    payload_section.extend(source_path)
    for sub_index, asset_type_hash, virtual_path_hash, virtual_path_text, payload in entries:
        payload_section.extend(ARTIFACT_ENTRY_PREFIX.pack(sub_index, asset_type_hash, virtual_path_hash, len(virtual_path_text)))
        payload_section.extend(virtual_path_text)
        payload_section.extend(ARTIFACT_ENTRY_SUFFIX.pack(len(payload), compute_fnv64(payload)))
        payload_section.extend(payload)
    header = ARTIFACT_HEADER.pack(
        ARTIFACT_MAGIC,
        ARTIFACT_VERSION,
        ARTIFACT_HEADER.size,
        flags,
        len(entries),
        param_sha256,
        len(payload_section),
        compute_fnv64(payload_section),
    )
    return header + bytes(payload_section)


def encode_volume_artifact(identity: bytes, payload: bytes) -> bytes:
    return encode_artifact_bytes(0, bytes(32), b"", [(0, bytes(64), identity, name_token(identity), payload)])


def decode_artifact_bytes(binary: bytes, source: pathlib.Path | str = "<memory>") -> list[tuple[bytes, bytes]]:
    if len(binary) < ARTIFACT_HEADER.size:
        raise AssertionError(f"truncated asset artifact: {source}")
    magic, version, header_size, _, entry_count, _, section_size, section_hash = ARTIFACT_HEADER.unpack_from(binary)
    if magic != ARTIFACT_MAGIC or version != ARTIFACT_VERSION or header_size != ARTIFACT_HEADER.size or entry_count == 0:
        raise AssertionError(f"invalid runtime asset artifact: {source}")
    cursor = ARTIFACT_HEADER.size
    if section_size != len(binary) - cursor or compute_fnv64(binary[cursor:]) != section_hash:
        raise AssertionError(f"invalid runtime asset artifact section checksum: {source}")
    if cursor + 4 > len(binary):
        raise AssertionError(f"truncated source path in artifact: {source}")
    source_len = struct.unpack_from("<I", binary, cursor)[0]
    cursor += 4 + source_len
    if cursor > len(binary):
        raise AssertionError(f"truncated source path in artifact: {source}")
    entries: list[tuple[bytes, bytes]] = []
    for _ in range(entry_count):
        if cursor + ARTIFACT_ENTRY_PREFIX.size > len(binary):
            raise AssertionError(f"truncated entry prefix in artifact: {source}")
        _, _, virtual_path_hash, text_len = ARTIFACT_ENTRY_PREFIX.unpack_from(binary, cursor)
        cursor += ARTIFACT_ENTRY_PREFIX.size + text_len
        if cursor + ARTIFACT_ENTRY_SUFFIX.size > len(binary):
            raise AssertionError(f"truncated entry header in artifact: {source}")
        payload_size, payload_hash = ARTIFACT_ENTRY_SUFFIX.unpack_from(binary, cursor)
        cursor += ARTIFACT_ENTRY_SUFFIX.size
        if cursor + payload_size > len(binary):
            raise AssertionError(f"truncated entry payload in artifact: {source}")
        payload = binary[cursor:cursor + payload_size]
        cursor += payload_size
        if compute_fnv64(payload) != payload_hash:
            raise AssertionError(f"corrupt entry payload checksum in artifact: {source}")
        entries.append((virtual_path_hash, payload))
    if cursor != len(binary):
        raise AssertionError(f"trailing bytes in artifact: {source}")
    return entries


def expected_cache_path(repo_root: pathlib.Path, source_path: pathlib.Path) -> pathlib.Path:
    canonical = str(source_path.resolve()).replace("\\", "/").lower()
    digest = hashlib.sha1(canonical.encode(LIT_UTF_8)).hexdigest()
    return repo_root / ASSET_CACHE_DIRECTORY / f"{digest}.nwba"


def read_manifest_artifact_paths(directory: pathlib.Path) -> list[pathlib.Path]:
    manifest = directory / LIT_ASSETS_LIST
    if not manifest.is_file():
        raise AssertionError(f"missing assets.list in {directory}")
    lines = manifest.read_text(encoding=LIT_UTF_8).splitlines()
    if not lines or any(not line for line in lines):
        raise AssertionError(f"builder published an empty artifact list in {directory}")
    resolved: list[pathlib.Path] = []
    for line in lines:
        listed = pathlib.Path(line)
        if listed.suffix != ".nwba":
            raise AssertionError(f"builder listed a non-.nwba artifact: {line}")
        if listed.is_absolute():
            path = listed.resolve()
            if path.parent.name != ASSET_CACHE_DIRECTORY:
                raise AssertionError(f"absolute artifact outside {ASSET_CACHE_DIRECTORY}: {line}")
        else:
            path = (directory / listed).resolve()
            if listed.name != line or not path.is_relative_to(directory.resolve()):
                raise AssertionError(f"invalid relative artifact filename: {line}")
        resolved.append(path)
    return resolved


def read_artifacts(directory: pathlib.Path, *, require_manifest: bool = False) -> dict[bytes, bytes]:
    artifacts = {}
    manifest = directory / LIT_ASSETS_LIST
    paths = read_manifest_artifact_paths(directory) if require_manifest or manifest.is_file() else sorted(directory.rglob(LIT_NWBA))
    for path in paths:
        for name_hash, payload in decode_artifact_bytes(path.read_bytes(), path):
            if name_hash in artifacts:
                raise AssertionError(f"duplicate artifact identity in {directory}")
            artifacts[name_hash] = payload
    if not artifacts:
        raise AssertionError(f"builder produced no runtime artifacts in {directory}")
    if list(directory.rglob(LIT_VOL)):
        raise AssertionError("asset builder unexpectedly produced a volume")
    return artifacts


def read_volume(directory: pathlib.Path) -> dict[bytes, bytes]:
    segments = sorted(directory.glob(LIT_VOL))
    if len(segments) != 1:
        raise AssertionError(f"expected one small graphics volume in {directory}, found {segments}")
    binary = segments[0].read_bytes()
    if len(binary) < VOLUME_HEADER.size:
        raise AssertionError("gatherer produced a truncated volume")
    magic, segment_size, metadata_size, file_count, index_size, next_free = VOLUME_HEADER.unpack_from(binary)
    if magic != b"NWBVOL1\0" or index_size != file_count * VOLUME_INDEX_ENTRY.size:
        raise AssertionError("gatherer produced an invalid volume header/index")
    if not VOLUME_HEADER.size + index_size <= metadata_size < segment_size or next_free != len(binary):
        raise AssertionError("gatherer produced invalid metadata or payload ranges")
    payloads = {}
    for index in range(file_count):
        name_hash, offset, size = VOLUME_INDEX_ENTRY.unpack_from(binary, VOLUME_HEADER.size + index * VOLUME_INDEX_ENTRY.size)
        if offset < metadata_size or offset + size > len(binary) or name_hash in payloads:
            raise AssertionError("gatherer produced invalid or duplicate volume entries")
        payloads[name_hash] = binary[offset:offset + size]
    return payloads
