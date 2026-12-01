"""Constants and struct layouts shared by the pack writer and reader
(docs/pack-format.md)."""

import struct

MAGIC = b"ALXPACK\0"
VOL_MAGIC = b"ALXVOL\0\0"
VERSION_MAJOR = 1
VERSION_MINOR = 1

HEADER = struct.Struct("<8sHHIIIQIIIHHII8s")  # 64 bytes
VOL_HEADER = struct.Struct("<8sHHHH8sQ")  # 32 bytes
DIR_ENTRY = struct.Struct("<IHHQQII")  # 32 bytes
ARTI_ENTRY = struct.Struct("<IHBBIII")  # 20 bytes
TIDX_ENTRY = struct.Struct("<III")  # 12 bytes

assert HEADER.size == 64
assert VOL_HEADER.size == 32
assert DIR_ENTRY.size == 32
assert ARTI_ENTRY.size == 20
assert TIDX_ENTRY.size == 12

CODEC_STORED = 0
CODEC_ZSTD = 1
CODEC_ZSTD_DICT = 2

ALIAS_BIT = 0x80000000
NO_ARTICLE = 0xFFFFFFFF

MAX_VOLUME_SIZE = (1 << 31) - 1


def fourcc(s: str) -> int:
    b = s.encode("ascii")
    assert len(b) == 4
    return int.from_bytes(b, "little")


SEC_META = fourcc("META")
SEC_STRS = fourcc("STRS")
SEC_ARTI = fourcc("ARTI")
SEC_TIDX = fourcc("TIDX")
SEC_DICT = fourcc("DICT")
SEC_BLOB = fourcc("BLOB")
SEC_WIDX = fourcc("WIDX")
