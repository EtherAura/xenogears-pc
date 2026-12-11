#!/usr/bin/env python3
"""Compile a C file like tools/trymatch.py does and compare its .data/.sdata/.rodata
bytes (relocations resolved) with retail.

    python tools/datacheck.py us main kernel_data.c --as src/main/kernel.c \
        --sec .data=0x8004EAA0 --sec .rodata=0x80010000 [--sym NAME=0xADDR ...]

Relocated words: a section-relative relocation (e.g. .rodata+0x104) is
resolved against the --sec base given for that section; a named symbol is
resolved with config/<ver>/symbols (plus --sym overrides, plus the
candidate's own symbols placed at the --sec bases), else D_XXXXXXXX
spelling.

Exit status: 0 when every --sec section matches (ALL OK); 1 when one differs
(MISMATCH), fails extraction, is absent or empty in the object, or does not lie
wholly inside the module image ([vram, vram + image size - header));
2 for invalid usage or a retail input that cannot be loaded.
"""
import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import trymatch  # noqa: E402

CROSS = trymatch.CROSS


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True).stdout


def retail_image(version: str, module: str) -> tuple[bytes, int, int]:
    """The module's retail bytes from disc/, its vram and its file header size."""
    return trymatch.retail_image(version, module)


def object_section(obj: Path, sec: str, work: Path) -> bytes:
    """`sec`'s bytes in the object (b"" when it has no such section)."""
    binf = work / "s.bin"
    result = subprocess.run([f"{CROSS}objcopy", "-O", "binary", f"--only-section={sec}",
                             str(obj), str(binf)])
    if result.returncode:
        binf.unlink(missing_ok=True)
        raise SectionError(f"{sec}: objcopy failed during extraction (exit status {result.returncode})")
    mine = binf.read_bytes() if binf.exists() else b""
    binf.unlink(missing_ok=True)
    return mine


class SectionError(Exception):
    """A --sec section that cannot be extracted or compared."""


def section_relocs(relout: str, sec: str) -> dict[int, tuple[str, str]]:
    """offset -> (type, symbol) for the relocations of `sec` in readelf -rW output."""
    rels = {}
    block = None
    for line in relout.splitlines():
        if line.startswith("Relocation section"):
            block = line.split("'")[1]
            continue
        if block == f".rel{sec}":
            p = line.split()
            if len(p) >= 5 and re.fullmatch(r"[0-9a-f]+", p[0]):
                rels[int(p[0], 16)] = (p[2], p[4])
    return rels


def check_range(sec: str, base: int, size: int, vram: int, image_size: int) -> None:
    """Raise SectionError unless [base, base+size) lies inside [vram, vram+image_size).

    `image_size` is the module image's length without its file header. Without
    this, a base below vram gives a negative retail offset, which Python slices
    from the end of the file, and a base past the end compares a short slice.
    """
    end = base + size
    if base < vram or end > vram + image_size:
        raise SectionError(f"{sec}: [{base:#010x}, {end:#010x}) is outside the module image "
                           f"[{vram:#010x}, {vram + image_size:#010x})")


def compare_section(sec: str, base: int, mine: bytes, rels: dict[int, tuple[str, str]],
                    bases: dict[str, int], names: dict[str, int], retail: bytes, roff: int,
                    verbose: bool = False,
                    image: tuple[int, int] | None = None) -> tuple[bool, list[str]]:
    """Resolve `mine`'s relocations and compare it with retail[roff:].

    `image`, when given, is the module image's (vram, size without header):
    a section not wholly inside it is an error (check_range).

    Returns (ok, the lines to print). Raises SectionError when the section is
    absent or empty in the object (nothing compared is not a match), when it
    lies outside `image`, or when `roff` is negative (a slice would wrap to
    the end of retail).
    """
    if not mine:
        raise SectionError(f"{sec}: absent or empty in the object (nothing to compare)")
    if image is not None:
        check_range(sec, base, len(mine), image[0], image[1])
    if roff < 0:
        raise SectionError(f"{sec}: retail offset {roff:#x} is negative (base below the image)")
    data = bytearray(mine)
    notes = {}
    unresolved = set()
    for off, (kind, sym) in rels.items():
        if kind != "R_MIPS_32":
            notes[off] = f"{kind} {sym}"
            continue
        addend = struct.unpack_from("<I", data, off)[0]
        if sym in bases:
            tgt = bases[sym] + addend
        else:
            a = trymatch.symbol_address(sym, names)
            if a is None:
                unresolved.add(off)
                notes[off] = f"unresolved {sym}"
                continue
            tgt = a + addend
        struct.pack_into("<I", data, off, tgt & 0xFFFFFFFF)
        notes[off] = f"-> {sym}+{addend:#x} = {tgt:#010x}"
    theirs = retail[roff: roff + len(data)]
    offsets = range(0, len(data), 4)
    bad = [i for i in offsets if data[i:i + 4] != theirs[i:i + 4]]
    failures = []
    if bad:
        failures.append(f"{len(bad)} words differ")
    if unresolved:
        failures.append(f"unresolved relocations: {len(unresolved)}")
    summary = ", ".join(failures) or "OK"
    lines = [f"== {sec}: {len(data):#x} bytes at {base:#010x}..{base + len(data):#010x}: {summary}"]
    for i in sorted(unresolved.union(offsets if verbose else bad[:40])):
        m_ = data[i:i + 4].hex()
        t_ = theirs[i:i + 4].hex()
        lines.append(f"  {base + i:08X} mine {m_} retail {t_} {notes.get(i, '')}")
    return not failures, lines


def address_pair(value: str) -> tuple[str, int]:
    name, separator, address = value.partition("=")
    if not name or not separator or "=" in address:
        raise argparse.ArgumentTypeError(f"expected NAME=ADDRESS, got {value!r}")
    try:
        return name, int(address, 0)
    except ValueError:
        raise argparse.ArgumentTypeError(f"invalid address in {value!r}") from None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("version")
    ap.add_argument("module")
    ap.add_argument("source", type=Path)
    ap.add_argument("--as", dest="as_file", type=Path)
    ap.add_argument("--cc")
    ap.add_argument("--cflags")
    ap.add_argument("--maspsx")
    ap.add_argument("--sec", action="append", type=address_pair, default=[], help="section=0xADDR")
    ap.add_argument("--sym", action="append", type=address_pair, default=[], help="name=0xADDR")
    ap.add_argument("-v", action="store_true", help="print every word")
    ap.add_argument("-I", dest="includes", action="append", type=Path, default=[],
                    help="extra include directory, searched before include/")
    args = ap.parse_args(argv)
    if not args.sec:
        ap.error("at least one --sec section=0xADDR is needed (nothing would be compared)")

    build = trymatch.build_settings(args.version, args.as_file or args.source)
    try:
        retail, vram, header = retail_image(args.version, args.module)
    except (FileNotFoundError, ValueError) as e:
        print(f"datacheck: error: {e}", file=sys.stderr)
        return 2
    names = trymatch.symbol_table(args.version, args.module)
    names.update(args.sym)
    bases = dict(args.sec)

    with tempfile.TemporaryDirectory() as work:
        obj = trymatch.compile_c(args.source.resolve(), args.version, args.cc or build["cc"],
                                 args.cflags or build["cflags"], args.maspsx or build["maspsx"], Path(work),
                                 [d.resolve() for d in args.includes], build.get("asG"))
        # own symbols -> address
        symtab = run([f"{CROSS}readelf", "-sW", str(obj)])
        secnames = {}
        for line in run([f"{CROSS}readelf", "-SW", str(obj)]).splitlines():
            m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)", line)
            if m:
                secnames[m.group(1)] = m.group(2)
        own = {}
        for line in symtab.splitlines():
            p = line.split()
            if len(p) >= 8 and p[6] not in ("UND", "ABS") and p[3] in ("OBJECT", "NOTYPE", "FUNC"):
                sec = secnames.get(p[6])
                if sec in bases:
                    own[p[7]] = bases[sec] + int(p[1], 16)
        for n, a in own.items():
            names.setdefault(n, a)
        relout = run([f"{CROSS}readelf", "-rW", str(obj)])
        ok = True
        for sec, base in bases.items():
            roff = base - vram + header
            try:
                mine = object_section(obj, sec, Path(work))
                sec_ok, lines = compare_section(sec, base, mine, section_relocs(relout, sec), bases,
                                                names, retail, roff, args.v,
                                                image=(vram, len(retail) - header))
            except SectionError as e:
                print(f"datacheck: error: {e}", file=sys.stderr)
                ok = False
                continue
            print("\n".join(lines))
            ok &= sec_ok
        print("ALL OK" if ok else "MISMATCH")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
