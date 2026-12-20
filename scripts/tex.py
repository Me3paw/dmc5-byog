from dataclasses import dataclass
from pathlib import PurePosixPath
import struct


HEADER = struct.Struct("<4sIHHHBBIIII")
MIP = struct.Struct("<QII")
BC_BLOCK_BYTES = {
    71: 8, 72: 8, 74: 16, 75: 16, 77: 16, 78: 16,
    80: 8, 81: 8, 83: 16, 84: 16, 95: 16, 96: 16, 98: 16, 99: 16,
}
PROTECTED_PATH_PARTS = {"ui", "gui", "hud", "font", "fonts", "menu", "menus", "streaming"}
PROTECTED_PREFIXES = tuple(f"{name}_" for name in sorted(PROTECTED_PATH_PARTS))


@dataclass(frozen=True)
class Texture:
    width: int
    height: int
    format: int
    mips: tuple[tuple[int, int, int], ...]


def parse_texture(data: bytes, *, total_size: int | None = None) -> Texture | None:
    size = len(data) if total_size is None else total_size
    if len(data) < HEADER.size or len(data) > size:
        return None
    magic, version, width, height, depth, mip_count, images, fmt, swizzle, cube, _ = HEADER.unpack_from(data)
    block_bytes = BC_BLOCK_BYTES.get(fmt)
    if (
        magic != b"TEX\0"
        or version != 11
        or not width
        or not height
        or depth != 1
        or images != 1
        or not 1 <= mip_count <= max(width, height).bit_length()
        or block_bytes is None
        or swizzle != 0xFFFFFFFF
        or cube
    ):
        return None

    table_end = HEADER.size + mip_count * MIP.size
    if len(data) < table_end:
        return None
    entries = tuple(MIP.iter_unpack(memoryview(data)[HEADER.size:table_end]))
    expected_offset = table_end
    for level, (offset, pitch, byte_count) in enumerate(entries):
        columns = (max(1, width >> level) + 3) // 4
        rows = (max(1, height >> level) + 3) // 4
        if offset != expected_offset or pitch != columns * block_bytes or byte_count != pitch * rows:
            return None
        expected_offset += byte_count
    if expected_offset != size:
        return None
    return Texture(width, height, fmt, entries)


def mip_drop_count(texture: Texture, *, levels: int = 2, minimum_edge: int = 128) -> int:
    if levels < 0 or minimum_edge <= 0:
        raise ValueError("levels must be nonnegative and minimum_edge must be positive")
    max_drop = max(0, min(levels, len(texture.mips) - 2))
    for drop in range(max_drop, 0, -1):
        if min(texture.width, texture.height) >> drop >= minimum_edge:
            return drop
    return 0


def trim_texture(
    data: bytes,
    *,
    levels: int = 2,
    minimum_edge: int = 128,
    asset_path: str | None = None,
    allow_unclassified: bool = False,
) -> bytes:
    if asset_path:
        path = PurePosixPath(asset_path.replace("\\", "/").lower())
        if PROTECTED_PATH_PARTS.intersection(path.parts) or path.name.startswith(PROTECTED_PREFIXES):
            return data
    elif not allow_unclassified:
        return data

    texture = parse_texture(data)
    if texture is None:
        return data
    drop = mip_drop_count(texture, levels=levels, minimum_edge=minimum_edge)
    if not drop:
        return data
    kept = texture.mips[drop:]
    output_header = bytearray(data[:HEADER.size])
    struct.pack_into("<HH", output_header, 8, texture.width >> drop, texture.height >> drop)
    output_header[14] = len(kept)
    table_end = HEADER.size + len(kept) * MIP.size
    offset_delta = kept[0][0] - table_end
    for old_offset, pitch, length in kept:
        output_header.extend(MIP.pack(old_offset - offset_delta, pitch, length))
    return b"".join((output_header, memoryview(data)[kept[0][0]:]))
