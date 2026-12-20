import hashlib
import json
import os
import shutil
import struct
import zlib
from collections import defaultdict
from pathlib import Path

import xxhash
import zstandard
from tex import parse_texture, trim_texture

DATA = Path(__file__).resolve().parent.parent / "data"
PAKS = json.loads((DATA / "paks.json").read_text())
ENTRY = struct.Struct("<6Q")


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def _entry_checksum(payload):
    value = xxhash.xxh64_intdigest(payload, seed=0xFFFFFFFF)
    fold = xxhash.xxh32_intdigest(struct.pack("<Q", value), seed=0xFFFFFFFF)
    return ((value & 0xFFFFFFFF) << 32) | fold


def require(ok, what):
    if not ok:
        raise ValueError(what)


def index(path, spec):
    with path.open("rb") as f:
        header = f.read(16)
        table = f.read(48 * spec["records"])
    require(hashlib.sha256(header + table).hexdigest() == spec["index_sha256"], path)
    return header, list(ENTRY.iter_unpack(table))


def decode(data, flags, size):
    require(flags in (0, 1, 2, 1024, 1025, 1026), flags)
    if flags & 3 == 1:
        return zlib.decompress(data, -15)
    if flags & 3 == 2:
        return zstandard.ZstdDecompressor().decompress(data, max_output_size=size)
    return data


def emit(source, dst, path, spec, changes):
    src = source / path
    dst.parent.mkdir(parents=True, exist_ok=True)
    header, rows = index(src, spec)
    by_pos = defaultdict(list)
    for i, row in enumerate(rows):
        by_pos[row[1]].append(i)
    require(set(changes) <= {r[0] for r in rows}, path)
    saved = 0
    changed = 0
    with (
        src.open("rb", buffering=4194304) as inp,
        dst.open("xb", buffering=4194304) as out,
    ):
        top = 16 + len(rows) * 48
        inp.seek(top)
        out.seek(top)
        for pos, indices in sorted(by_pos.items()):
            key, _, stored, size, flags, digest = rows[indices[0]]
            require(inp.tell() == pos, (path, pos, inp.tell()))
            newpos = out.tell()
            if key in changes:
                require(len(indices) == 1 and size < 268435456, (key, stored, size))
                rule = changes[key]
                raw = decode(inp.read(stored), flags, size)
                old = parse_texture(raw)
                payload = trim_texture(
                    raw,
                    levels=rule["drop"],
                    allow_unclassified=True,
                )
                new = parse_texture(payload)
                require(
                    old
                    and new
                    and old.format == new.format
                    and len(new.mips) == len(old.mips) - rule["drop"],
                    key,
                )
                require(
                    payload[new.mips[0][0] :] == raw[old.mips[rule["drop"]][0] :]
                    and len(payload) == rule["new"],
                    key,
                )
                rows[indices[0]] = (
                    key,
                    newpos,
                    len(payload),
                    len(payload),
                    flags & 0x400,
                    _entry_checksum(payload),
                )
                out.write(payload)
                saved += stored - len(payload)
                changed += 1
            else:
                for i in indices:
                    r = rows[i]
                    require(r[2] == stored and r[0] not in changes, r)
                    rows[i] = (r[0], newpos, *r[2:])
                remaining = stored
                while remaining:
                    chunk = inp.read(min(4 << 20, remaining))
                    require(chunk, path)
                    out.write(chunk)
                    remaining -= len(chunk)
        require(
            inp.tell() == spec["size"]
            and out.tell() == spec["size"] - saved
            and changed == len(changes),
            path,
        )
        table = header + b"".join(ENTRY.pack(*r) for r in rows)
        out.seek(0)
        out.write(table)
        out.flush()
        os.fsync(out.fileno())
    require(dst.stat().st_size == spec["size"] - saved, path)

def inspect_paks(source):
    chosen = {}
    for name, spec in PAKS.items():
        path = source / name
        if spec["dlc"] and not path.exists():
            continue
        require(path.is_file() and path.stat().st_size == spec["size"], f"Missing or incompatible archive: {name}")
        index(path, spec)
        chosen[name] = spec
    extra = {str(p.relative_to(source)) for p in source.glob("re_chunk*.pak")} - chosen.keys()
    require(not extra, f"Unsupported patches: {extra}")
    return chosen


def prepare(source, target):
    chosen = inspect_paks(source)
    require(not target.resolve().is_relative_to(source.resolve()), "Use a separate output directory")
    rules = defaultdict(dict)
    names = list(PAKS)
    for line in (DATA / "textures.tsv").read_text().splitlines():
        num, key, drop, size = (int(s, 0) for s in line.split())
        rules[names[num]][key] = dict(drop=drop, new=size)
    result = {}
    for name, spec in chosen.items():
        path = source / name
        if name in rules:
            path = target / name
            if not path.exists():
                target.mkdir(parents=True, exist_ok=True)
                need = spec["size"] + sum(r["new"] for r in rules[name].values())
                _, table = index(source / name, spec)
                need -= sum(row[2] for row in table if row[0] in rules[name])
                require(shutil.disk_usage(target).free > need + (256 << 20), f"Insufficient space for {name}")
                tmp = path.with_suffix(".pak.partial")
                require(not tmp.exists(), f"Remove interrupted output after checking no build is active: {tmp}")
                print("Optimizing", name, flush=True)
                try:
                    emit(source, tmp, name, spec, rules[name])
                    require(digest(tmp) == spec["sha256"], f"Repack mismatch: {name}")
                    tmp.rename(path)
                finally:
                    tmp.unlink(missing_ok=True)
            else:
                require(digest(path) == spec["sha256"], f"Invalid existing output: {path}")
        else:
            require(digest(path) == spec["sha256"], f"Archive mismatch: {name}")
        result[name] = path
    return result
