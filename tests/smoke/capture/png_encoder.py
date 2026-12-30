import struct
import zlib

from capture.outcome import SmokeTestError

LIT_BIG_ENDIAN_UINT32_FORMAT = ">I"


class FramebufferPngEncoder:
    @staticmethod
    def encode(frame):
        width, height, rows = frame
        if width <= 0 or height <= 0 or len(rows) != height or any(len(row) != width for row in rows):
            raise SmokeTestError("cannot encode a malformed framebuffer as PNG")

        def chunk(kind, payload):
            return struct.pack(LIT_BIG_ENDIAN_UINT32_FORMAT, len(payload)) + kind + payload + struct.pack(LIT_BIG_ENDIAN_UINT32_FORMAT, zlib.crc32(kind + payload) & 0xffffffff)

        scanlines = bytearray()
        for row in rows:
            scanlines.append(0)
            scanlines.extend(channel for pixel in row for channel in pixel)
        header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
        return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(scanlines, 9)) + chunk(b"IEND", b"")
