import hashlib
import struct
from pathlib import Path

from deps import DATA, verify

EXE = "1ba17bb03b4666be03e42fe04f214bea23898765a2d37934da73b045320ac6d5"
IMAGE = 0x0029122912582B5F
FIELDS = {
    "base": (0x23FDE0, 0x3A0), "delta": (0x23FE40, 0x38C),
    "elapsed": (0x23FE50, 0x394), "frame_ms": (0x23FEE0, 0x390),
    "reset": (0x23FEF0, 0x3AC), "speed": (0x23FF00, 0x388),
    "target": (0x23FF10, 0x3A4), "maximum": (0x23FF20, 0x3A8),
    "set_reset": (0x2401D0, 0x3AC), "set_maximum": (0x240220, 0x3A8),
}


def codemap():
    path = b"z:\\game\\devilmaycry5.exe\0"
    data = struct.pack("<QIQ", 2**64-1, 0xffffffef, IMAGE)
    data += struct.pack("<QIQ", 2**64-1, 0xffffffff, IMAGE) + path + bytes(-len(path) % 4)
    rvas = [int(x, 16) for x in (DATA / "startup.rva").read_text().splitlines()]
    data += b"".join(struct.pack("<QI", IMAGE, x) for x in rvas)
    if hashlib.sha256(data).hexdigest() != "c7f44abfeda94de300de0540eafa7fafdaba48bda1aa689179c739b7879b9a34":
        raise ValueError("Invalid startup map")
    return data


def generate(exe, folder):
    verify(exe, EXE)
    lines = []
    checks = []
    with exe.open("rb") as stream:
        for name, (rva, offset) in FIELDS.items():
            stream.seek(rva - 3072)
            pattern = stream.read(16)
            setter = name.startswith("set_")
            field = f"*(volatile uint32_t *)(p+{offset})"
            arg = ",uint32_t value" if setter else ""
            expr = f"({field}=value)" if setter else field
            lines.append(f"static inline uint32_t se_{name}(uintptr_t p{arg}){{return {expr};}}")
            values = ",".join(map(str, pattern))
            checks.append(f"static const unsigned char {name}[]={{{values}}};")
            checks.append(f"for(unsigned i=0;i<16;i++) if(image[{rva}+i]!={name}[i]) return 0;")
    lines += ["static int clock_matches(const unsigned char *image){", *checks, "return 1;}"]
    (folder / "clockbody.h").write_text("\n".join(lines)+"\n")
    (folder / "assets/addresses.bin").write_bytes(codemap())
