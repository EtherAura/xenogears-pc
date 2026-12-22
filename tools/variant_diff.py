#!/usr/bin/env python3
"""Compare an alternate Xenogears disc image with retail: which disc files
differ, and in every code module which functions and data objects differ.

A mod's image (Perfect Works Build, a translation patch, the player's own
hack) changes two kinds of things. Data files load as they are, because the
PC port reads the disc. Code changes in the executable and the overlays do
not apply, because the port runs our C: this report lists them per function
(build/<ver>/<module>.elf and .map from `ninja`) so each can be studied and
rewritten. With a PC build's gen/ folder the report also flags changes to
the initialised data the port copies from the disc. The port refuses a
module smaller than expected. With a code signature, it also refuses
changed copied data if it cannot compare the code or more than half its
blocks changed (port/src/system/gamedata.c).

    python tools/variant_diff.py us --image path/to/mod.cue
    python tools/variant_diff.py us --image mod.cue --asm --json out.json
    python tools/variant_diff.py us --module battle=path/to/battle.bin --asm

--image takes a .cue or a raw 2352-byte .bin. The retail image is the one in
config/<ver>/disc.yaml (its Disc 2 sibling for a Disc 2 variant), or
--retail. --module compares one module file (decompressed, or LZSS as the
disc stores it) with retail's extracted copy (disc/<ver>/). Nothing in the
tree is written except --json.
"""

from __future__ import annotations

import argparse
import bisect
import collections
import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import yaml

import modsig
from xenofs import RAW_SECTOR, USER_OFFSET, USER_SIZE, Disc, lzss_decompress

ROOT = Path(__file__).resolve().parent.parent
TC = ROOT / "tools/toolchain/bin/mips-linux-gnu-"
DIR_COUNT = 60  # u16 entries of the directory table; entry 60 is the disc number
FIELD_COUNT = 730
FIELD_SECTIONS = ("textures", "walkmesh", "models", "actor sprites", "NPC sheets", "scripts", "encounters",
                  "dialogue", "triggers")


# --- images --------------------------------------------------------------------------------------------------

def bin_path(path: Path) -> Path:
    """The data track of a .cue (its first FILE), or the path itself."""
    if path.suffix.lower() != ".cue":
        return path
    for line in path.read_text(errors="replace").splitlines():
        m = re.match(r'\s*FILE\s+"([^"]+)"\s+BINARY', line, re.I) or re.match(r"\s*FILE\s+(\S+)\s+BINARY", line, re.I)
        if m:
            return (path.parent / m.group(1)).resolve()
    raise ValueError(f"{path}: no FILE ... BINARY line")


class Image(Disc):
    """A raw image: the game's file table by (dir, file), payloads, identity."""

    def __init__(self, path: Path):
        self.given = path
        super().__init__(bin_path(path))
        self.sectors = len(self._mm) // RAW_SECTOR
        self.files = self._index()

    def raw(self, lba: int) -> bytes:
        return self._mm[lba * RAW_SECTOR:(lba + 1) * RAW_SECTOR]

    def entries(self) -> list[tuple[int, int]]:
        out = []
        for lba, size in self.table:
            if lba == 0xFFFFFF:
                break
            out.append((lba, size))
        return out

    def _index(self) -> dict[tuple[int, int], tuple[int, int, int]]:
        """(dir, file) -> (table index, lba, size)."""
        entries = self.entries()
        dirs = self.dir_index[:DIR_COUNT]
        bases = sorted({b for b in dirs if b not in (0, 0xFFFF)})
        files = {}
        for d, base in enumerate(dirs):
            if base in (0, 0xFFFF):
                continue
            k = bases.index(base)
            end = bases[k + 1] if k + 1 < len(bases) else len(entries) + 1
            for f in range(1, end - base + 1):
                i = base - 1 + f - 1
                if i < len(entries):
                    files[(d, f)] = (i,) + entries[i]
        return files

    def payload(self, lba: int, size: int) -> bytes:
        """A file's bytes: Form 1 sectors give 2048, Form 2 (XA, movies) 2324."""
        count = (size + USER_SIZE - 1) // USER_SIZE
        parts = []
        for i in range(count):
            raw = self.raw(lba + i)
            if len(raw) < RAW_SECTOR:
                parts.append(b"<past the image end>")
                break
            if raw[18] & 0x20:
                parts.append(raw[USER_OFFSET:USER_OFFSET + 2324])
            else:
                left = size - i * USER_SIZE
                parts.append(raw[USER_OFFSET:USER_OFFSET + min(USER_SIZE, left)])
        return b"".join(parts)

    def identity(self) -> dict:
        ident = self.sector(23)[:16].split(b"\0")[0].decode("ascii", "replace")
        pvd = self.sector(16)
        info = {"path": str(self.given), "sectors": self.sectors, "entries": len(self.entries()),
                "id": ident, "volume": pvd[40:72].decode("ascii", "replace").strip(), "boot": None,
                "disc": int(ident[3]) if ident[:3] == "DS0" and ident[3:4].isdigit() else 0}
        try:
            cnf = self.iso_read("SYSTEM.CNF").decode("ascii", "replace")
            m = re.search(r"cdrom:([^;\r\n]+)", cnf)
            if m:
                info["boot"] = m.group(1).lstrip("/\\") or None
        except (FileNotFoundError, ValueError):
            pass
        return info

    def iso_files(self) -> dict[str, tuple[int, int]]:
        pvd = self.sector(16)
        return {name: extent for name, extent in self._iso_root_records(pvd) if name not in ("\0", "\1")}


def port_identity(info: dict, version: str) -> str:
    """The port's own identity check (port/src/cd/verify.c), in short."""
    if not info["id"].startswith(("DS01_XENOGEARS", "DS02_XENOGEARS")):
        return "fail: no Xenogears disc identity at sector 23"
    want = {("us", 1): "SLUS_006.64", ("us", 2): "SLUS_006.69", ("jp", 1): "SLPS_011.60", ("jp", 2): "SLPS_011.61"}
    if info["boot"] != want.get((version, info["disc"])):
        return f"fail: boot executable {info['boot']} is not this release's"
    return "pass"


# --- labels for the game's directories (docs: ASSETS.md file map) --------------------------------------------

def label(d: int, f: int) -> str:
    if d == 0x04 and 0xB8 <= f < 0xB8 + 2 * FIELD_COUNT:
        n = (f - 0xB8) // 2
        return f"field {n} " + ("archive" if (f - 0xB8) % 2 == 0 else "textures")
    if d == 0x04 and 0x46 <= f <= 0xA0:
        return "dialogue portrait"
    if d == 0x04 and 0x05 <= f < 0x05 + 11:
        return "party field sprites"
    if d == 0x04 and 0x6BA <= f < 0x6BA + 2 * 72:
        return f"gear {(f - 0x6BA) // 2} " + ("animation" if f % 2 == 0 else "model")
    if d == 0x04 and 0x7FB <= f <= 0x852:
        return "event slide"
    if d == 0x0D and f >= 2:
        return f"enemy set {(f - 2) // 2} " + ("definition" if f % 2 == 0 else "visuals")
    if d == 0x0F and f >= 6:
        return f"arena {(f - 6) // 2} " + ("models" if f % 2 == 0 else "terrain")
    if d == 0x31 and f >= 2:
        return "Battling fighter"
    known = {(0x01, 0x06): "dialogue font", (0x01, 0x07): "item and name strings", (0x04, 0xA8): "field SEDS bank",
             (0x04, 0xAC): "logos", (0x0C, 0x03): "battle common archive", (0x30, 0x04): "Battling heightfield",
             (0x30, 0x05): "Battling TIMs", (0x30, 0x06): "Battling portraits"}
    if (d, f) in known:
        return known[(d, f)]
    dirs = {0x01: "resident files", 0x0E: "battle effects", 0x10: "menu", 0x1C: "music", 0x24: "world map",
            0x29: "battle gears", 0x2A: "battle action sprites", 0x2C: "battle sprite animations",
            0x2D: "battle sprites", 0x30: "Battling"}
    return dirs.get(d, "")


def field_sections(data: bytes) -> list[bytes | None]:
    """A field archive's nine sections, decompressed (None: not decodable)."""
    out = []
    if len(data) < 0x154:
        return [None] * len(FIELD_SECTIONS)
    offsets = struct.unpack_from("<9I", data, 0x130)
    for off in offsets:
        try:
            out.append(lzss_decompress(data[off:]) if 0 < off < len(data) else None)
        except (ValueError, IndexError, struct.error):
            out.append(None)
    return out


def field_detail(old: bytes, new: bytes) -> str:
    if len(old) < 0x190 or len(new) < 0x190:
        return "placeholder" if min(len(old), len(new)) < 0x190 else ""
    parts = []
    if old[:0x10C] != new[:0x10C]:
        parts.append("VRAM records")
    if old[0x154:0x18C] != new[0x154:0x18C]:
        parts.append("lighting")
    n_old = struct.unpack_from("<H", old, 0x18C)[0] if len(old) > 0x18E else 0
    n_new = struct.unpack_from("<H", new, 0x18C)[0] if len(new) > 0x18E else 0
    if n_old != n_new or old[0x18C:0x190 + 16 * n_old] != new[0x18C:0x190 + 16 * n_new]:
        parts.append("entities")
    for name, a, b in zip(FIELD_SECTIONS, field_sections(old), field_sections(new)):
        if a != b:
            parts.append(name if a is not None and b is not None else name + " (undecodable)")
    return ", ".join(parts) or "container only"


# --- disc files ----------------------------------------------------------------------------------------------

def compare_files(retail: Image, variant: Image) -> list[dict]:
    out = []
    for key in sorted(set(retail.files) | set(variant.files)):
        d, f = key
        r, v = retail.files.get(key), variant.files.get(key)
        rec = {"dir": d, "file": f, "label": label(d, f),
               "retail": list(r[1:]) if r else None, "variant": list(v[1:]) if v else None}
        if r is None or v is None:
            rec["status"] = "added" if r is None else "removed"
        elif r[2] <= 0 or v[2] <= 0:
            rec["status"] = "same" if r[2] == v[2] else "changed entry"
        else:
            span = (r[2] + USER_SIZE - 1) // USER_SIZE * RAW_SECTOR
            if r[1] == v[1] and r[2] == v[2] and \
                    retail._mm[r[1] * RAW_SECTOR:r[1] * RAW_SECTOR + span] == \
                    variant._mm[v[1] * RAW_SECTOR:v[1] * RAW_SECTOR + span]:
                rec["status"] = "same"
            else:
                a, b = retail.payload(r[1], r[2]), variant.payload(v[1], v[2])
                if a == b:
                    rec["status"] = "same" if r[1] == v[1] else "moved"
                else:
                    rec["status"] = "changed" if r[2] == v[2] else "resized"
                    if d == 0x04 and 0xB8 <= f < 0xB8 + 2 * FIELD_COUNT and (f - 0xB8) % 2 == 0:
                        rec["detail"] = field_detail(a, b)
        out.append(rec)
    # Some entries span others (a container over a run of files): say so, or a change to one file
    # shows up twice.
    starts = sorted((r[1], key) for key, r in variant.files.items() if r[2] > 0)
    lbas = [s[0] for s in starts]
    for rec in out:
        v = rec["variant"]
        if rec["status"] in ("changed", "resized") and v and v[1] > USER_SIZE:
            end = v[0] + (v[1] + USER_SIZE - 1) // USER_SIZE
            inside = [k for lba, k in starts[bisect.bisect_left(lbas, v[0]):bisect.bisect_left(lbas, end)]
                      if k != (rec["dir"], rec["file"])]
            if inside:
                rec["spans"] = len(inside)
    return out


def compare_iso(retail: Image, variant: Image) -> list[dict]:
    a, b = retail.iso_files(), variant.iso_files()
    out = []
    for name in sorted(set(a) | set(b)):
        if name not in a or name not in b:
            out.append({"name": name, "status": "added" if name not in a else "removed"})
            continue
        x, y = retail.read(*a[name]), variant.read(*b[name])
        out.append({"name": name, "status": "same" if x == y else ("changed" if len(x) == len(y) else "resized"),
                    "retail": list(a[name]), "variant": list(b[name])})
    return out


# --- code modules: symbols, sections, the port's copy lists --------------------------------------------------

def output_name(entry: dict) -> str:
    return entry["name"] + (".exe" if "iso" in entry else ".bin")


class Layout:
    """A module's sections (link map) and symbols (ELF) from the PS1 build."""

    SKIP = re.compile(r"^(gcc2_compiled\.|__gnu_compiled_c|_MACRO_INC_GUARD|\.|\$)|_(VRAM|START|END)$")

    def __init__(self, version: str, module: str):
        self.version = version
        build = ROOT / "build" / version
        self.ok = (build / f"{module}.elf").is_file() and (build / f"{module}.map").is_file()
        self.sections: list[tuple[int, int, str, str]] = []
        self.symbols: list[tuple[int, int, str, str]] = []
        self.asm: set[str] = set()
        if not self.ok:
            return
        lines = (build / f"{module}.map").read_text().splitlines()
        for i, line in enumerate(lines):
            m = re.match(r"^ (\.[\w.]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$", line)
            if m:
                sec, addr, size, obj = m.groups()
            else:
                m = re.match(r"^ (\.[\w.]+)$", line)
                n = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$", lines[i + 1]) if m and i + 1 < len(lines) else None
                if not n:
                    continue
                sec, (addr, size, obj) = m.group(1), n.groups()
            addr, size = int(addr, 16), int(size, 16)
            if addr and size and sec in (".text", ".rodata", ".data", ".sdata", ".late_rodata", ".bss", ".sbss",
                                         ".scommon"):
                obj = obj.removeprefix(f"build/{version}/").removesuffix(".o")
                self.sections.append((addr, size, sec, obj))
        self.sections.sort()
        out = subprocess.run([f"{TC}readelf", "-sW", str(build / f"{module}.elf")], capture_output=True, text=True,
                             check=True).stdout
        seen = set()
        for line in out.splitlines():
            p = line.split()
            if len(p) < 8 or not p[0].rstrip(":").isdigit() or p[6] in ("ABS", "UND"):
                continue
            name, kind = p[7], p[3]
            if name.endswith(".NON_MATCHING"):
                self.asm.add(name.removesuffix(".NON_MATCHING"))
                continue
            if kind not in ("FUNC", "OBJECT", "NOTYPE") or self.SKIP.search(name) or (int(p[1], 16), name) in seen:
                continue
            seen.add((int(p[1], 16), name))
            self.symbols.append((int(p[1], 16), int(p[2], 0), name, kind))
        self.symbols.sort(key=lambda s: (s[0], s[3] != "FUNC", s[3] != "OBJECT", s[2]))
        self._starts = [s[0] for s in self.symbols]
        self._sec_starts = [s[0] for s in self.sections]

    def section(self, addr: int) -> tuple[int, int, str, str] | None:
        i = bisect.bisect_right(self._sec_starts, addr) - 1 if self.ok else -1
        if i >= 0 and addr < self.sections[i][0] + self.sections[i][1]:
            return self.sections[i]
        return None

    def symbol(self, addr: int) -> tuple[int, int, str, str] | None:
        """The symbol containing addr: the last one starting at or before it,
        within its size (or up to the next symbol when it has none)."""
        if not self.ok:
            return None
        i = bisect.bisect_right(self._starts, addr) - 1
        if i < 0:
            return None
        start = self.symbols[i][0]
        j = i
        while j > 0 and self.symbols[j - 1][0] == start:
            j -= 1
        best = self.symbols[j]
        size = best[1]
        if size and addr >= start + size:
            return None
        return best

    def name(self, addr: int) -> str:
        s = self.symbol(addr)
        if s is None:
            return f"{addr:#010x}"
        return s[2] if addr == s[0] else f"{s[2]}+{addr - s[0]:#x}"


class PortCopies:
    """What the PC build copies from a module's file and hashes (gen/modules.c, gen/<module>.c,
    gen/<module>.src.c from tools/pc_link.py and tools/pc_srcdata.py)."""

    DISC_SPECIFIC = 0x80000000

    def __init__(self, gen: Path | None):
        self.modules: dict[str, dict] = {}
        self.gen = gen
        if gen is None or not (gen / "modules.c").is_file():
            return
        text = (gen / "modules.c").read_text()
        for m in re.finditer(r'\{"(\w+)",\s*(-?\w+),\s*(-?\w+),\s*(\d),\s*0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+)ull,'
                             r'\s*\w+,\s*(\d+)\}', text):
            name = m.group(1)
            self.modules[name] = {"size": int(m.group(5), 16), "count": int(m.group(7)),
                                  "copies": self._copies(gen / f"{name}.c", f"xgDataCopies_{name}"),
                                  "src": self._copies(gen / f"{name}.src.c", f"xgSrcCopies_{name}")}

    @staticmethod
    def _copies(path: Path, array: str) -> list[tuple[int, int, bool, str]]:
        if not path.is_file():
            return []
        text = path.read_text()
        at = text.find(f"const XgDataCopy {array}[]")
        if at < 0:
            return []
        body = text[at:text.index("};", at)]
        out = []
        for m in re.finditer(r"\{([^{},]+),\s*0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+)\}", body):
            size = int(m.group(3), 16)
            if size:
                out.append((int(m.group(2), 16), size & ~PortCopies.DISC_SPECIFIC,
                            bool(size & PortCopies.DISC_SPECIFIC), m.group(1).replace("(char*)", "").strip()))
        return sorted(out)

    def known(self) -> bool:
        return bool(self.modules)

    def requires(self, module: str) -> bool:
        info = self.modules.get(module)
        return bool(info and (info["copies"] or info["src"]))

    def where(self, module: str, offset: int) -> tuple[str, str] | None:
        """('hashed'|'disc-specific', the PC object) when the port copies this file offset."""
        info = self.modules.get(module)
        if not info:
            return None
        if "sorted" not in info:
            info["sorted"] = sorted(info["copies"] + info["src"])
            info["starts"] = [c[0] for c in info["sorted"]]
        i = bisect.bisect_right(info["starts"], offset)
        for src, size, specific, obj in info["sorted"][max(0, i - 4):i]:  # copies never nest deeply
            if src <= offset < src + size:
                return ("disc-specific" if specific else "hashed"), obj
        return None


# --- code modules: the comparison ----------------------------------------------------------------------------

def read_module(image: Image, entry: dict, disc: int) -> bytes:
    if "iso" in entry:
        name = entry["iso"]
        if disc == 2:  # the Disc 2 executable: same layout, its own embedded file table
            name = {"SLUS_006.64": "SLUS_006.69", "SLPS_011.60": "SLPS_011.61"}.get(name, name)
        return image.iso_read(name)
    return read_table_file(image, entry["dir"], entry["file"], entry.get("lzss", False))


def read_table_file(image: Image, d: int, f: int, lzss: bool, expect: int | None = None) -> bytes:
    if (d, f) not in image.files:
        raise ValueError(f"no file {d:02X}/{f:02X}")
    _, lba, size = image.files[(d, f)]
    if size <= 0:
        raise ValueError(f"{d:02X}/{f:02X} is not a regular file")
    if lzss:
        return lzss_decompress(image.read(lba, (size + USER_SIZE - 1) // USER_SIZE * USER_SIZE))
    data = image.read(lba, size)
    if expect is not None and len(data) != expect:  # a copy stored compressed
        try:
            return lzss_decompress(image.read(lba, (size + USER_SIZE - 1) // USER_SIZE * USER_SIZE))
        except (ValueError, IndexError, struct.error):
            pass
    return data


def retail_module(version: str, entry: dict, retail: Image | None, disc: int) -> bytes:
    path = ROOT / "disc" / version / output_name(entry)
    if disc == 1 and path.is_file() and hashlib.sha1(path.read_bytes()).hexdigest() == entry.get("sha1"):
        return path.read_bytes()
    if retail is None:
        raise FileNotFoundError(f"{path.relative_to(ROOT)} missing or not retail; run tools/extract.py")
    return read_module(retail, entry, disc)


def module_file(data: bytes, retail_size: int) -> tuple[bytes, bool]:
    """A module file as given (a mod's release may ship overlays as stored on the disc): decompressed
    when it is an LZSS stream of about the retail module's size."""
    if len(data) != retail_size and len(data) >= 4:
        want = struct.unpack_from("<I", data, 0)[0]
        if abs(want - retail_size) <= retail_size // 4:
            try:
                return lzss_decompress(data), True
            except (ValueError, IndexError):
                pass
    return data, False


def diff_runs(a: bytes, b: bytes, gap: int = 4) -> list[tuple[int, int]]:
    """Half-open offset ranges where a and b differ (over their common length), runs closer than `gap`
    merged."""
    n = min(len(a), len(b))
    runs: list[list[int]] = []
    step = 256
    for base in range(0, n, step):
        if a[base:base + step] == b[base:base + step]:
            continue
        for i in range(base, min(base + step, n)):
            if a[i] != b[i]:
                if runs and i - runs[-1][1] < gap:
                    runs[-1][1] = i + 1
                else:
                    runs.append([i, i + 1])
    return [(s, e) for s, e in runs]


def disasm(data: bytes, vram: int) -> list[tuple[int, str, str]]:
    """(address, word hex, instruction) per word."""
    with tempfile.NamedTemporaryFile(suffix=".bin") as tmp:
        tmp.write(data)
        tmp.flush()
        out = subprocess.run([f"{TC}objdump", "-D", "-b", "binary", "-m", "mips:3000", "-EL", "-z",
                              f"--adjust-vma={vram:#x}", tmp.name], capture_output=True, text=True).stdout
    lines = []
    for line in out.splitlines():
        m = re.match(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.*)$", line)
        if m:
            lines.append((int(m.group(1), 16), m.group(2), m.group(3).replace("\t", " ").strip()))
    return lines


def annotate(text: str, layout: Layout) -> str:
    m = re.search(r"\b(j|jal|b\w*)\b.*?\b(0x)?([0-9a-f]{8})\b", text)
    if m and layout.ok:
        addr = int(m.group(3), 16)
        if 0x80000000 <= addr < 0x80800000:
            return f"{text}  <{layout.name(addr)}>"
    return text


def compare_module(name: str, entry: dict, old: bytes, new: bytes, layout: Layout, port: PortCopies,
                   want_asm: bool) -> dict:
    header = 0x800 if "iso" in entry else 0
    vram = entry["vram"]
    addr_of = lambda off: vram + off - header  # noqa: E731
    rec = {"module": name, "retail_size": len(old), "variant_size": len(new), "status": "same",
           "functions": [], "data": [], "appended": None, "port": None, "layout": layout.ok}
    copied_data: set[str] = set()
    if old == new:
        rec["port"] = port_verdict(rec, port, layout.version, old, new, copied_data)
        return rec
    rec["status"] = "changed" if len(old) == len(new) else "resized"
    runs = diff_runs(old, new)
    funcs: dict[str | tuple, dict] = collections.OrderedDict()
    data: dict[str | tuple, dict] = collections.OrderedDict()
    for start, end in runs:
        for off in range(start, end):
            if old[off] == new[off]:
                continue
            addr = addr_of(off)
            if off < header:
                label, kind, sym, sec = "exe header", "header", None, None
            else:
                sec = layout.section(addr)
                sym = layout.symbol(addr)
                kind = "code" if sec and sec[2] == ".text" else ("data" if sec else "unknown")
                label = sym[2] if sym else (f"{addr_of(start):#010x} in {sec[3]}" if sec else f"{addr_of(start):#010x}")
            obj = sec[3] if sec else None
            if sym:
                key = (label, sym[0], obj)
            else:
                # Unnamed bytes share a record only within the same diff run and section.
                key = label if kind == "header" else (start, sec)
            bucket = funcs if kind == "code" else data
            item = bucket.get(key)
            if item is None:
                item = bucket[key] = {"name": label, "kind": kind, "addr": sym[0] if sym else addr,
                                      "size": sym[1] if sym else 0, "first": addr, "last": addr, "offset": off,
                                      "bytes": 0, "words": set(), "section": sec[2] if sec else None,
                                      "object": obj, "port": collections.Counter(),
                                      "pc_objects": []}
                if kind == "code" and sym:
                    item["source"] = "asm" if sym[2] in layout.asm else "C"
            item["last"] = addr
            item["bytes"] += 1
            item["words"].add(addr & ~3)
            where = port.where(name, off) if port.known() else None
            item["port"][where[0] if where else ("not copied" if port.known() else "unknown")] += 1
            if where and where[0] == "hashed":
                copied_data.add(where[1])
            if where and where[1] not in item["pc_objects"]:
                item["pc_objects"].append(where[1])
    for bucket, target in ((funcs, rec["functions"]), (data, rec["data"])):
        for item in bucket.values():
            item["words"] = len(item["words"])
            item["port"] = dict(item["port"])
            target.append(item)
    if len(new) > len(old):
        rec["appended"] = {"addr": addr_of(len(old)), "bytes": len(new) - len(old)}
    if want_asm:
        rec["asm"] = asm_listing(old, new, layout, rec, addr_of)
    rec["port"] = port_verdict(rec, port, layout.version, old, new, copied_data)
    return rec


def asm_listing(old: bytes, new: bytes, layout: Layout, rec: dict, addr_of) -> list[str]:
    out = []
    for item in rec["functions"]:
        lo = item["addr"] if item["size"] else item["first"] & ~3
        hi = lo + item["size"] if item["size"] else (item["last"] | 3) + 1
        a, b = old[lo - addr_of(0):hi - addr_of(0)], new[lo - addr_of(0):hi - addr_of(0)]
        left, right = disasm(a, lo), disasm(b, lo)
        changed = [i for i in range(min(len(left), len(right))) if left[i][1] != right[i][1]]
        show = sorted({j for i in changed for j in range(i - 2, i + 3) if 0 <= j < min(len(left), len(right))})
        out.append(f"--- {item['name']} ({item.get('source', '?')}, {item['words']} words changed)")
        prev = None
        for i in show:
            if prev is not None and i != prev + 1:
                out.append("     ...")
            prev = i
            mark = "<>" if left[i][1] != right[i][1] else "  "
            out.append(f"  {mark} {left[i][0]:08x}  {annotate(left[i][2], layout):52s} | {annotate(right[i][2], layout)}")
    for item in rec["data"]:
        lo, hi = item["first"], item["last"] + 1
        o = lo - addr_of(0)
        out.append(f"--- {item['name']} ({item['section'] or item['kind']}, {item['bytes']} bytes changed)")
        rows = [k for k in range(o - o % 16, hi - addr_of(0), 16) if old[k:k + 16] != new[k:k + 16]]
        for k in rows[:16]:
            x, y = old[k:k + 16], new[k:k + 16]
            note = ""
            if len(x) == len(y) == 16:
                ptrs = []
                for w in range(0, 16, 4):
                    p, q = struct.unpack_from("<I", x, w)[0], struct.unpack_from("<I", y, w)[0]
                    if p != q and 0x80010000 <= p < 0x80200000 and 0x80010000 <= q < 0x80400000:
                        ptrs.append(f"{layout.name(p)} -> {layout.name(q)}")
                note = "  pointer " + "; ".join(ptrs) if ptrs else ""
            out.append(f"     {addr_of(k):08x}  {x.hex(' ')}")
            out.append(f"     {'':8s}  {y.hex(' ')}{note}")
        if len(rows) > 16:
            out.append(f"     ... {len(rows) - 16} more changed rows")
    if rec["appended"]:
        tail = new[len(old):len(old) + 64]
        out.append(f"--- appended {rec['appended']['bytes']} bytes at {rec['appended']['addr']:#010x}: "
                   f"{tail.hex(' ')}{' ...' if rec['appended']['bytes'] > 64 else ''}")
    return out


def changed_code(version: str, name: str, old: bytes, new: bytes) -> tuple[int, int]:
    """Changed and total code blocks, with -1 for an unusable signature as in gamedata.c's changedCode."""
    changed = total = 0
    for start, end in modsig.code_ranges(version, name, len(old)):
        if end > len(new):
            return -1, 0
        for off in range(start, end, modsig.BLOCK):
            stop = min(off + modsig.BLOCK, end)
            if modsig.fnv32(old[off:stop]) != modsig.fnv32(new[off:stop]):
                changed += 1
            total += 1
    return (changed, total) if total else (-1, 0)


def port_verdict(rec: dict, port: PortCopies, version: str, old: bytes, new: bytes, copied_data: set[str]) -> dict:
    """What port/src/system/gamedata.c does with this module of the image."""
    if not port.known():
        return {"verdict": "unknown (no PC build gen/: pass --pc-gen)"}
    name = rec["module"]
    if not port.requires(name):
        return {"verdict": "not read (the port copies no data from this module)"}
    info = port.modules[name]
    if rec["variant_size"] < info["size"]:
        return {"verdict": "refuses the image",
                "why": f"size {rec['variant_size']} as loaded, this build's is {info['size']}"}
    if copied_data and any(m["name"] == name for m in modsig.modules(version)):
        changed, total = changed_code(version, name, old, new)
        if changed < 0 or changed * 2 > total:
            why = "cannot compare code blocks" if changed < 0 else f"{changed} of {total} code blocks changed"
            return {"verdict": "refuses the image", "why": why, "copied_data": sorted(copied_data)}
    specific = [i["name"] for i in rec["data"] if i["port"].get("disc-specific")]
    ignored = sum(1 for i in rec["functions"]) + sum(1 for i in rec["data"] if i["port"].get("not copied"))
    if rec["status"] == "same":
        return {"verdict": "reads it (unchanged)"}
    out = {"verdict": "reads it", "ignored_changes": ignored}
    if copied_data:
        out["copied_data"] = sorted(copied_data)
    if specific:
        out["disc_specific"] = specific
    return out


# --- report --------------------------------------------------------------------------------------------------

def text_report(rep: dict, all_files: bool) -> str:
    lines = []
    if "identity" in rep:
        lines.append("== Identity")
        for side in ("retail", "variant"):
            i = rep["identity"][side]
            lines.append(f"{side:8s} {i['path']}")
            lines.append(f"{'':8s} {i['id']}  boot {i['boot']}  volume {i['volume']}  {i['sectors']} sectors, "
                         f"{i['entries']} file entries")
        lines.append(f"port identity check (port/src/cd/verify.c): {rep['identity']['port_check']}")
    if "files" in rep:
        files = rep["files"]
        counts = rep["file_counts"]
        lines.append("")
        lines.append("== Disc files (the game's file table, by dir/file)")
        lines.append("  " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())))
        bydir = collections.defaultdict(collections.Counter)
        for r in files:
            if r["status"] != "same":
                bydir[r["dir"]][r["status"]] += 1
        for d in sorted(bydir):
            lines.append(f"  dir {d:02X}: " + ", ".join(f"{k} {v}" for k, v in sorted(bydir[d].items())))
        details = collections.Counter()
        for r in files:
            for part in r.get("detail", "").split(", "):
                if part:
                    details[part] += 1
        if details:
            lines.append("  field archives, parts changed: " + ", ".join(f"{k} {v}" for k, v in details.most_common()))
        listed = [r for r in files if r["status"] not in ("same", "moved")]
        lines.append("")
        for r in listed if all_files else listed[:200]:
            sizes = ""
            if r["retail"] and r["variant"]:
                sizes = f"{r['retail'][1]} -> {r['variant'][1]} bytes"
            lines.append(f"  {r['dir']:02X}/{r['file']:03X} {r['status']:13s} {r['label']:28s} {sizes}"
                         + (f"  [{r['detail']}]" if r.get("detail") else "")
                         + (f"  (spans {r['spans']} other entries)" if r.get("spans") else ""))
        if not all_files and len(listed) > 200:
            lines.append(f"  ... {len(listed) - 200} more (--all-files)")
    if "iso" in rep:
        lines.append("")
        lines.append("== ISO root files")
        for r in rep["iso"]:
            lines.append(f"  {r['name']:16s} {r['status']}")
    lines.append("")
    lines.append("== Code modules")
    for m in rep["modules"]:
        head = f"{m['module']} [{m.get('where', '')}]: {m['status']}"
        if m["status"] == "resized":
            head += f" ({m['retail_size']} -> {m['variant_size']} bytes)"
        elif m["status"] not in ("same", "missing"):
            head += f" ({len(m['functions'])} functions, {len(m['data'])} data objects)"
        if m.get("error"):
            head += f": {m['error']}"
        lines.append(head)
        if m.get("port") and not m["port"]["verdict"].startswith("unknown"):
            p = m["port"]
            lines.append(f"    port today: {p['verdict']}" + (f": {p['why']}" if p.get("why") else "")
                         + (f"; {p['ignored_changes']} code/data changes it does not apply" if p.get("ignored_changes") else ""))
            if p.get("copied_data"):
                lines.append("    copied data differs: " + ", ".join(p["copied_data"]))
        if not m["layout"] and m["status"] not in ("same", "missing"):
            lines.append("    (no build/<ver> ELF/map: run ninja for function names)")
        for f in m["functions"]:
            lines.append(f"    code {f['addr']:#010x} {f['name']:40s} {f.get('source', '?'):3s} {f['words']:4d} words"
                         f"  (from file offset {f['offset']:#x})  {f['object'] or ''}")
        for d in m["data"]:
            port = ", ".join(f"{k} {v}" for k, v in d["port"].items())
            pc = f" PC: {', '.join(d['pc_objects'][:4])}" if d.get("pc_objects") else ""
            lines.append(f"    data {d['first']:#010x} {d['name']:40s} {d['section'] or d['kind']:8s} "
                         f"{d['bytes']:4d} bytes  (file offset {d['offset']:#x})  [{port}]{pc}")
        if m.get("appended"):
            lines.append(f"    appended {m['appended']['bytes']} bytes at {m['appended']['addr']:#010x}")
        for c in m.get("copies", []):
            lines.append(f"    copy {c['where']}: {c['status']}")
        for line in m.get("asm", []):
            lines.append("    " + line)
    verdicts = [m for m in rep["modules"] if m.get("port") and m["port"]["verdict"] == "refuses the image"]
    lines.append("")
    if "identity" in rep and rep["identity"]["port_check"] != "pass":
        lines.append(f"port today: refuses the image (identity check: {rep['identity']['port_check']})")
    elif any(m.get("port") and not m["port"]["verdict"].startswith("unknown") for m in rep["modules"]):
        if verdicts:
            lines.append("port today: refuses the image (" + ", ".join(m["module"] for m in verdicts) + ")")
        else:
            n = sum(m["port"].get("ignored_changes", 0) for m in rep["modules"] if m.get("port"))
            lines.append(f"port today: starts; reads the disc files as they are; {n} code/data module changes not applied")
    else:
        lines.append("port today: unknown (no PC build's gen/ folder; pass --pc-gen build/pc/<build>/gen)")
    return "\n".join(lines)


def jsonable(obj):
    if isinstance(obj, set):
        return sorted(obj)
    raise TypeError(type(obj))


def same_copy(copy: bytes, module: bytes) -> bool:
    """A copy equals its module, allowing the few bytes shorter that JP's raw menu copies are (the LZSS
    output's size padding)."""
    return copy == module or (0 < len(module) - len(copy) <= 16 and module.startswith(copy))


def compare_image_module(version: str, entry: dict, retail: Image, variant: Image, disc: int,
                         port: PortCopies, want_asm: bool) -> dict:
    name = entry["name"]
    where = entry.get("iso") or f"{entry['dir']:02X}/{entry['file']:02X}" + (" LZSS" if entry.get("lzss") else "")

    def missing(error: Exception) -> dict:
        return {"module": name, "where": where, "status": "missing", "error": str(error),
                "functions": [], "data": [], "layout": False, "port": None}

    try:
        old = retail_module(version, entry, retail, disc)
    except (ValueError, FileNotFoundError, IndexError, struct.error) as e:
        return missing(e)
    try:
        new = read_module(variant, entry, disc)
    except (ValueError, FileNotFoundError, IndexError, struct.error) as e:
        m = missing(e)
        if port.requires(name):
            m["port"] = {"verdict": "refuses the image", "why": "variant module is unreadable"}
        return m

    m = compare_module(name, entry, old, new, Layout(version, name), port, want_asm)
    m["where"] = where
    m["copies"] = []
    for c in entry.get("copies", []):
        d, f = (int(x, 16) for x in c.split("/"))
        try:
            data = read_table_file(variant, d, f, False, expect=len(new))
            rdata = read_table_file(retail, d, f, False, expect=len(old))
            status = ("same as the module" if same_copy(data, new) else "differs from the module") + \
                     ("" if data == rdata else ", changed from retail")
        except (ValueError, IndexError, struct.error) as e:
            status = f"unreadable ({e})"
        m["copies"].append({"where": c, "status": status})
    return m


def default_retail(manifest: dict, disc: int) -> Path:
    path = ROOT / manifest["image"]
    if disc == 2:
        path = Path(str(path).replace("Disc 1", "Disc 2"))
    return path


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("version", choices=sorted(p.parent.name for p in (ROOT / "config").glob("*/disc.yaml")))
    ap.add_argument("--image", type=Path, help="the alternate image (.cue or raw .bin)")
    ap.add_argument("--retail", type=Path, help="the retail image to compare with (default: config/<ver>/disc.yaml)")
    ap.add_argument("--module", action="append", default=[], metavar="NAME=FILE",
                    help="compare one decompressed module file with retail (repeatable)")
    ap.add_argument("--modules", help="only these modules, comma-separated")
    ap.add_argument("--asm", action="store_true", help="side-by-side disassembly of changed code, hex of changed data")
    ap.add_argument("--pc-gen", type=Path, help="a PC build's gen/ folder (default: build/pc/release[-jp]/gen)")
    ap.add_argument("--no-files", action="store_true", help="skip the disc-file comparison")
    ap.add_argument("--all-files", action="store_true", help="list every changed disc file")
    ap.add_argument("--json", type=Path, help="write the full report as JSON")
    args = ap.parse_args()
    if not args.image and not args.module:
        ap.error("give --image or --module")

    manifest = yaml.safe_load((ROOT / "config" / args.version / "disc.yaml").read_text())
    entries = {e["name"]: e for e in manifest["files"]}
    only = set(args.modules.split(",")) if args.modules else None
    gen = args.pc_gen or ROOT / "build" / "pc" / ("release" if args.version == "us" else f"release-{args.version}") / "gen"
    port = PortCopies(gen if gen.is_dir() else None)
    rep: dict = {"version": args.version, "pc_gen": str(gen) if port.known() else None, "modules": []}

    if args.module:
        for spec in args.module:
            name, _, path = spec.partition("=")
            if name not in entries or not path:
                ap.error(f"--module {spec}: NAME=FILE with NAME one of {', '.join(entries)}")
            old = retail_module(args.version, entries[name], None, 1)
            data, packed = module_file(Path(path).read_bytes(), len(old))
            m = compare_module(name, entries[name], old, data, Layout(args.version, name), port, args.asm)
            m["where"] = path + (" (LZSS)" if packed else "")
            rep["modules"].append(m)
    else:
        variant = Image(args.image)
        vinfo = variant.identity()
        disc = vinfo["disc"] or 1
        retail = Image(args.retail or default_retail(manifest, disc))
        rinfo = retail.identity()
        rep["identity"] = {"retail": rinfo, "variant": vinfo, "port_check": port_identity(vinfo, args.version)}
        if not args.no_files:
            files = compare_files(retail, variant)
            rep["file_counts"] = dict(collections.Counter(r["status"] for r in files))
            rep["files"] = [r for r in files if r["status"] != "same"]
            rep["iso"] = compare_iso(retail, variant)
        for name, entry in entries.items():
            if only and name not in only:
                continue
            rep["modules"].append(compare_image_module(args.version, entry, retail, variant, disc, port, args.asm))

    print(text_report(rep, args.all_files))
    if args.json:
        args.json.write_text(json.dumps(rep, indent=1, default=jsonable))
    return 0


if __name__ == "__main__":
    sys.exit(main())
