#!/usr/bin/env python3
"""Generate what the PC port's link needs beyond the game C.

    python tools/pc_link.py OUTDIR OBJ...      # every module's game objects (CMakeFiles/game_<module>.dir/...)
    python tools/pc_link.py --ver jp --export kernelMain OUTDIR OBJ...
    python tools/pc_link.py platform-names FILE OBJ...              # what the platform layer's objects define and use
    python tools/pc_link.py --platform-names FILE OUTDIR OBJ...     # ... which the link takes from there

The game C references symbols that no C file defines on the PC: SDK and BIOS
functions, hand-written assembly, other overlays' functions, and data that lives
in the PS1 build's data assembly (asm/<ver>/<module>/data) or only in the symbol
files (overlay BSS). Every module is linked into one executable, each as one
partially linked object whose symbols are local except its exports (the menu
overlays carry their own copies of the menu library under the same names).
Data is resolved by its PS1 address, as the PS1 reaches it: the names give a
reference's address (the module's own labels and symbol file, then main's, then
the one module naming it), and the address its owner: the referencing module's
own image, main's (below the overlays), the image of the one module loaded beside
it that holds the address, else the BSS of the one beside it that starts highest
below the address among those that use it (battle's sub-modules share battle's
BSS). Only where the address cannot tell (main and the upper overlays can sit
beside several overlays at one address) do the names pick. Names for one address
are one object (aliases); the link stops when two PC objects would stand for one
PS1 address in modules loaded together, or a module would hold another's address
(SEPARATE lists the pairs kept apart on purpose). An alias need not have the
16-byte alignment the x86-64 ABI promises an array of 16 bytes or more, so the
link also stops when such a name's declaration lacks PORT_ALIAS (include/common.h).
This writes:

  OUTDIR/stubs.c    one old-style stub per function no module defines: reports
                    itself once (portStub) and returns 0; arguments are ignored.
  OUTDIR/stubs.txt  the same functions, one per line: the modules whose code (or
                    data) references each, and the names the symbol files give
                    its address. tools/stubcheck.py reviews them
                    (tools/stubcheck_allow.txt): a new stub fails the gate.
  OUTDIR/<module>.exports  the symbols the module must keep global: those other
                    modules (or --export, the port) reference.
  OUTDIR/modules.c  the module table: each module's data/BSS bounds (the
                    sections xgdata_<module>/xgbss_<module>) for portResetModule
                    (overlays) and the soft reset (main); portModuleData, each
                    module's file on the disc and its copy list (below); and
                    portSrcData, the game C's own retail bytes the module link
                    zeroes and the disc refills (tools/pc_srcdata.py).
  OUTDIR/<module>.c a definition per missing data symbol the module owns, sized
                    for the PC. No retail byte is written here: an object that
                    holds some is zero storage in .data, and the module's copy
                    list xgDataCopies_<module> (object + offset, offset in the
                    module's file, size) has port/src/system/gamedata.c fill it
                    from the player's disc at startup:
                    - same layout on both (PC size == PS1 size, no pointer inside):
                      the retail bytes (copied), or zero storage when they are all zero;
                    - an array of pointers (or one pointer): the symbols it points
                      at, as initialisers (pulled into the link too);
                    - a struct (array) with pointers whose PC layout follows from
                      its data (relayout()): pointers as initialisers, the other
                      retail bytes copied to their PC offsets;
                    - a symbol inside another emitted one: an alias at the same
                      offset (the container keeps the PS1 layout; another name for
                      its start always is one). A symbol that runs past its
                      container's end grows the container;
                    - data only other data points at: its retail bytes (copied; or
                      a pointer array), up to the next name anything uses;
                    - anything else: zero storage of the PC size, listed in
                      OUTDIR/unconverted.txt for conversion by hand (with aliases
                      whose PC type grows into the next name).
                    Tentative definitions in game C (common symbols) get their
                    retail initial value the same way when it is not zero.
  OUTDIR/report.txt counts by kind, and the one-object-per-address check (the
                    game C's own data placed by the PS1 build, build/<ver>/*.elf).

Each file, FILE too, is written only when its contents change: a build makes nothing again from the others.

Data layouts come from the PS1 build's data assembly, which tools/configure.py
generates from the player's disc; the copies' offsets and the check hash from
the extracted images (disc/<ver>/). The executable carries neither the bytes
nor anything derived from them beyond offsets, sizes and the hash
(tools/payloadcheck.py checks it).

What the link takes from the extracted images is a few facts per module (link
facts): the file's size, a fingerprint of its copy list (addresses and sizes),
the hash of the bytes copied, and which copies the disc's bytes differ from the
data assembly's (report.txt). --write-facts FILE writes them (JSON, no game
bytes); --facts FILE takes them from such a file instead of disc/<ver>/, which
is then not opened. The file must be this link's: its region and boot file
(config/<ver>/disc.yaml), every module linked and no other, and each module's
copy list as this link computes it; anything else stops the link.

    python tools/pc_link.py --write-facts facts.json OUTDIR OBJ...   # from disc/<ver>/
    python tools/pc_link.py --facts facts.json OUTDIR OBJ...         # without it

What the link takes from the PS1 build's images (build/<ver>/<module>.elf, for the check
above) is a few facts per module (PS1 object facts; no section contents): the names of the C
data its PC objects define (one per place), and the address and PS1 extent of each of those
the image defines as a global. --write-ps1-objects FILE writes them, read from every linked
module's image (one that cannot be read stops it); --ps1-objects FILE takes them from such a
file, and the images are then not opened. The PC objects are read as always. The file is JSON:

    {"format": "xenogears-pc-link-ps1-objects", "version": 1, "region": "us" or "jp",
     "boot": the boot file (config/<ver>/disc.yaml),
     "modules": {module: {"names": [name, ...] (ascending),
                          "objects": [[name, address, extent], ...] (the image's symbol order)}}}

It must be this link's region and boot file, cover every module linked and no other, and give
each module exactly the names its PC objects give; an object's name is one of them, once, and
[address, address + extent) a non-empty range of 32-bit addresses; anything else stops the
link. Without the images it cannot be told whether the addresses are still the current PS1
build's: a file from an older PS1 build of the same region and C data names is taken as it is.

    python tools/pc_link.py --write-ps1-objects ps1.json OUTDIR OBJ...  # from build/<ver>/
    python tools/pc_link.py --ps1-objects ps1.json OUTDIR OBJ...        # without them

--write-asm-layout FILE writes the layout the link reads from the data assembly (asm/<ver>),
structure only: no instruction, byte, word value, string or path. It is written only when the
link succeeds, after checking it (asm_layout_check(): every module with data assembly or data
labels and no other, each list in order and within 32-bit addresses). --asm-labels FILE reads
back its data labels only, instead of scanning the assembly for them (read_asm_labels(): the
file must be well formed for this region, boot file and the modules the assembly has, and its
other lists must be the assembly's own); everything else, and every byte copied, still comes
from the assembly, so this is not a link without asm/<ver>. With --write-asm-layout too, the
layout written lists the labels read.

All the link does with the assembly's bytes, before the disc's are copied at startup, is ask
whether a range of them is all zero (Image.nonzero): an object that is gets zero storage, a
pointer table's other words must be, a pointer field with no symbol must be. The layout lists
each question a link asked with its answer ("zero" and "nonzero": [address, size], cut to the
addresses the data fills), nothing else of the bytes. --asm-layout FILE takes the place of
asm/<ver> with them (read_asm_layout()): the addresses filled, the pointer slots, the blob ends,
the labels and the answers come from the file, and the assembly is not read. It needs --facts,
so such a link opens nothing made from the disc: not asm/<ver>, not disc/<ver>, not
build/<ver>. Without --ps1-objects it leaves the game C's own data out of the
one-object-per-address check, as a link from the assembly does where no PS1 build stands (the
release's builder has none): tables made there carry no PS1 object facts. It generates what the
link from the assembly does. A question the
file does not hold is answered when it lies inside a range given as zero or around one given
as not zero; any other stops the link before it writes anything: the file was made for other
sources (another symbol used, another size), and is made again from the disc. Files from
several links of one region (other engines, other platforms) merge into one that answers all
of them (merge_asm_layouts(), tools/link_tables.py). The file is JSON:

    {"format": "xenogears-pc-link-asm-layout", "version": 2, "region": "us" or "jp",
     "boot": the boot file (config/<ver>/disc.yaml),
     "modules": {module: {"deltas": [file offset - address, ...] (ascending; one: a contiguous image),
                          "spans": [[start, end], ...] (the addresses data lines fill, merged; ascending,
                                    apart),
                          "ends": [address, ...] (where an INCLUDE_RODATA blob ends; ascending),
                          "refs": [[slot, symbol, addend], ...] (pointer slots by address; a number
                                  pointing into a blob is that blob's label plus the offset),
                          "labels": [[name, address], ...] (data labels in the link's scan order:
                                    sorted files, then lines; a name in several modules keeps its
                                    first place),
                          "zero": [[address, size], ...] (ranges asked about that hold only zero;
                                  ascending),
                          "nonzero": [[address, size], ...] (ranges asked about that hold a byte
                                     that is not zero; ascending; none inside a "zero" range)}}}

    python tools/pc_link.py --write-asm-layout layout.json OUTDIR OBJ...
    python tools/pc_link.py --asm-labels layout.json OUTDIR OBJ...  # its labels; asm/<ver> still read
    python tools/pc_link.py --facts facts.json --ps1-objects ps1.json --asm-layout layout.json OUTDIR OBJ...

Sizes come from the game's own declarations: each file that uses a symbol is
compiled again with `char x[sizeof(sym)]` appended, once for the PC (x86-64)
and once for the PS1 layout (-m32 with XG_PS1_LAYOUT: 4-byte pointers and tags),
by --cc (GCC or clang: the build's compiler, or XG_PROBE_CC). A probe that
cannot give sizes stops the link (without them pointer tables would silently
become byte copies).
"""

from __future__ import annotations

import argparse
import bisect
import concurrent.futures
import heapq
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import pc_macho
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAME_FLAGS = ["-std=gnu89", "-nostdinc", "-fno-builtin", "-funsigned-char", "-fwrapv", "-fno-strict-aliasing",
              "-fcommon", "-D_LANGUAGE_C", "-DPLATFORM_PC", "-Iinclude"]
# What makes each compiler accept the game C as the port's build does (port/CMakeLists.txt,
# XG_GAME_OPTIONS): clang keeps some diagnostics as errors under -w (incompatible pointer
# types), so a probe with GCC's flags failed and the link went on without sizes (xg-htn.32).
# No error limit: every failing probe line is reported at once.
PERMISSIVE = {"gcc": ["-fpermissive", "-w"], "clang": ["-Wno-everything", "-ferror-limit=0"]}
LAYOUTS = {"pc": ["-m64"], "ps1": ["-m32", "-DXG_PS1_LAYOUT"]}
# Host C library functions the game calls under their standard names.
HOST_LIBC = {"abs", "memcpy", "memmove", "memset", "memchr", "memcmp", "strlen", "strcpy", "strcat", "strcmp",
             "strncmp", "strncpy", "strchr", "strrchr", "sprintf", "printf", "puts", "putchar", "toupper",
             "tolower", "bzero", "bcopy", "atoi", "abort"}
# C library functions a game module must not reach by name unless they are in HOST_LIBC: a
# function the game references and nothing defines gets a stub (gen/stubs.c), and a stub of one of
# these names is the whole executable's: the port's own C and C++ then call the stub, not the
# library (a game module called getenv, and every XG_ option read through getenv came back unset
# while the build linked and ran). host_library_has() asks the C library this tool runs on; these
# are the ones to refuse wherever it runs.
HOST_SHADOW = {"getenv", "setenv", "putenv", "malloc", "calloc", "realloc", "free", "exit", "atexit", "system",
               "qsort", "bsearch", "rand", "srand", "strtol", "strtoul", "strtod", "atof", "atol",
               "fopen", "fclose", "fread", "fwrite", "fseek", "ftell", "fflush", "fgets", "fputs", "fprintf",
               "snprintf", "vsnprintf", "vsprintf", "vprintf", "sscanf", "scanf", "getchar", "perror",
               "strstr", "strtok", "strdup", "strerror", "strncat", "strspn", "strcspn", "strpbrk",
               "time", "clock", "localtime", "gmtime", "mktime", "strftime", "signal", "raise", "longjmp",
               "setjmp", "open", "close", "read", "write", "lseek", "unlink", "stat", "sleep", "usleep"}
_host_library = None


def host_library_has(name: str) -> bool:
    """Whether the C library this tool runs on has a symbol of this name (no answer on a host whose
    library cannot be asked: HOST_SHADOW's names still count)."""
    global _host_library
    if name in HOST_SHADOW:
        return True
    if _host_library is None:
        try:
            import ctypes
            _host_library = ctypes.CDLL(None)
        except Exception:  # no such handle on this host
            _host_library = False
    return bool(_host_library) and hasattr(_host_library, name)


def stub_line(name: str, users: set[str], syms_all: dict[str, dict[str, tuple[int, bool]]]) -> str:
    """One stubs.txt line: the stub, the modules that reference it, and the functions the symbol files
    name at its address (a func_ name the caller kept for a function its module calls by another name)."""
    m = re.fullmatch(r"func_([0-9A-Fa-f]{8})", name)
    a = int(m[1], 16) if m else next((ad for ad, _ in syms_all.get(name, {}).values()), None)
    known = sorted(f"{mod}:{n}" for n, per in syms_all.items() if n != name
                   for mod, (ad, isf) in per.items() if isf and ad == a) if a is not None else []
    return f"{name} {','.join(sorted(users)) or '-'} {','.join(known) or '-'}"


def shadowing_stubs(stubbed, undefined) -> list[str]:
    """The stubs that would take a C library function's name, each with the modules whose objects
    reference it (`undefined`: per module, the names its objects leave undefined)."""
    return [f"{n} (called from {', '.join(sorted(m for m, names in undefined.items() if n in names)) or 'no module'})"
            for n in stubbed if host_library_has(n)]


DATA_LINE = re.compile(r"^\s+/\* (?P<rom>[0-9A-F]+) (?P<vram>[0-9A-F]{8})(?: (?P<raw>[0-9A-F]+))? \*/ "
                       r"\.(?P<dir>word|short|byte|asciz|space) (?P<arg>.*?)\s*$")
LABEL = re.compile(r"^(?:dlabel|glabel|jlabel) (\w+)")
END_MARKER = 16  # PC bytes for a name that marks the end of a module's BSS (its PS1 extent is 0)


@dataclass
class Image:
    """One module's data as the PS1 sees it: bytes by address, and the pointer slots."""
    module: str
    mem: dict[int, int] = field(default_factory=dict)
    deltas: set[int] = field(default_factory=set)  # file offset - address (one value: the image is contiguous)
    refs: dict[int, tuple[str, int]] = field(default_factory=dict)  # slot address -> (symbol, addend)
    ends: set[int] = field(default_factory=set)  # where an INCLUDE_RODATA blob ends
    # nonzero()'s questions and answers, by (start, size) cut to the addresses filled.
    asked: dict[tuple[int, int], bool] = field(default_factory=dict)
    # An image from an assembly layout file (layout_images) has no bytes: its mem gives the
    # addresses filled, and these are the answers nonzero() may give.
    answers: dict[tuple[int, int], bool] | None = None
    _spans: list[list[int]] | None = field(default=None, repr=False, compare=False)

    def get(self, addr: int, size: int) -> bytes:
        if self.answers is not None:
            raise AsmLayoutError(f"assembly layout: {self.module}: a layout has no bytes to give")
        return bytes(self.mem.get(a, 0) for a in range(addr, addr + size))

    def spans(self) -> list[list[int]]:
        """The addresses filled, as merged [start, end) ranges in order (mem must be complete)."""
        if self._spans is None:
            out: list[list[int]] = []
            for a in sorted(self.mem):
                if out and out[-1][1] == a:
                    out[-1][1] = a + 1
                else:
                    out.append([a, a + 1])
            self._spans = out
        return self._spans

    def filled(self, addr: int, size: int) -> tuple[int, int] | None:
        """[addr, addr + size) from its first to its last filled address, as (start, size); None
        when the data fills none of it. What is cut off is zero whatever the data holds."""
        spans, end = self.spans(), addr + size
        i = bisect.bisect_right(spans, [addr, 1 << 33]) - 1
        if i < 0 or spans[i][1] <= addr:
            i += 1
        if i >= len(spans) or spans[i][0] >= end:
            return None
        j = bisect.bisect_left(spans, [end, 0]) - 1
        lo = max(addr, spans[i][0])
        return lo, min(end, spans[j][1]) - lo

    def nonzero(self, addr: int, size: int) -> bool:
        """Whether [addr, addr + size) holds a byte that is not zero: all the link asks of the
        bytes before it copies them. The question, cut to the addresses filled, and its answer
        are kept (asked): they are the assembly layout's zero answers. A layout's image answers
        from the file: a question it holds, one inside a range it gives as zero, or one around a
        range it gives as not zero; any other stops the link."""
        cut = self.filled(addr, size)
        if cut is None:
            return False
        if self.answers is None:
            answer = any(self.mem.get(a, 0) for a in range(cut[0], cut[0] + cut[1]))
        else:
            answer = self.answers.get(cut)
            if answer is None:
                lo, hi = cut[0], cut[0] + cut[1]
                if any(a <= lo and hi <= a + n for (a, n), nz in self.answers.items() if not nz):
                    answer = False
                elif any(lo <= a and a + n <= hi for (a, n), nz in self.answers.items() if nz):
                    answer = True
                else:
                    raise AsmLayoutError(
                        f"assembly layout: {self.module}: it does not say whether 0x{lo:08X}..0x{hi:08X} is "
                        "zero (the tables were made for other sources: make them again from the disc)")
        self.asked[cut] = answer
        return answer

    def refs_in(self, addr: int, size: int) -> list[tuple[int, str, int]]:
        return [(a, *self.refs[a]) for a in range(addr, addr + size) if a in self.refs]


def asciz_bytes(arg: str) -> bytes:
    s = arg.strip()
    assert s.startswith('"') and s.endswith('"'), arg
    s, out, i = s[1:-1], bytearray(), 0
    while i < len(s):
        if s[i] == "\\":
            n = s[i + 1]
            if n in "01234567":
                j = i + 1
                while j < len(s) and j < i + 4 and s[j] in "01234567":
                    j += 1
                out.append(int(s[i + 1:j], 8) & 0xFF)
                i = j
            elif n == "x":
                j = i + 2
                while j < len(s) and s[j] in "0123456789abcdefABCDEF":
                    j += 1
                out.append(int(s[i + 2:j], 16) & 0xFF)
                i = j
            else:
                out.append({"n": 10, "t": 9, "r": 13, "f": 12, "v": 11, "a": 7, "b": 8, "e": 27, "\\": 92, '"': 34,
                            "'": 39, "0": 0}.get(n, ord(n)))
                i += 2
        else:
            out += s[i].encode("latin-1", "replace")
            i += 1
    out.append(0)
    return bytes(out)


def load_images(ver: str) -> tuple[dict[str, Image], dict[str, tuple[str, int]]]:
    """Per-module images from asm/<ver>/<module>/data/*.s, and every label's (module, address)."""
    images: dict[str, Image] = {}
    labels: dict[str, tuple[str, int]] = {}
    # Data files, plus the data blocks (dlabel .. enddlabel) inside code files: main's custom
    # poly model D_8001C76C (the battle's target cursor) sits in .text.
    paths = [(p, True) for p in sorted((ROOT / "asm" / ver).glob("*/data/*.s"))]
    paths += [(p, False) for p in sorted((ROOT / "asm" / ver).glob("*/*.s"))]
    # INCLUDE_RODATA blobs (battling's string tables), which data points into by number:
    # splat leaves those words as numbers (no label at the string), so they become refs below.
    paths += [(p, False) for p in sorted((ROOT / "asm" / ver).glob("*/nonmatchings/*/*.s"))]
    numeric_words: list[tuple[str, int, int]] = []  # (module, slot, value) of data words
    blobs: list[tuple[str, str, int, int]] = []  # (module, label, start, exclusive end)
    for path, is_data in paths:
        module = path.relative_to(ROOT / "asm" / ver).parts[0]
        is_blob = "nonmatchings" in path.parts
        blob_start = None
        blob_last = 0
        text = path.read_text(errors="replace")
        if not is_data and "\ndlabel " not in text:
            continue
        img = images.setdefault(module, Image(module))
        pending = []
        in_block = is_data
        for line in text.splitlines():
            if not is_data:
                if line.startswith("dlabel "):
                    in_block = True
                elif line.startswith("enddlabel "):
                    in_block = False
                    continue
                if not in_block:
                    continue
                line = re.sub(r"\s*/\*[^*]*\*/\s*$", "", line)  # "/* invalid instruction */"
            m = LABEL.match(line)
            if m:
                if not m.group(1).startswith(".L"):
                    pending.append(m.group(1))
                continue
            m = DATA_LINE.match(line)
            if not m:
                continue
            a = int(m["vram"], 16)
            img.deltas.add(int(m["rom"], 16) - a)
            for name in pending:
                labels.setdefault(name, (module, a))
                if is_blob and blob_start is None:
                    blob_start = (name, a)
            pending = []
            d, arg = m["dir"], m["arg"]
            if d == "space":
                n = int(arg, 0)
                for i in range(n):
                    img.mem[a + i] = 0
                blob_last = max(blob_last, a + n - 1)
            elif d == "asciz":
                for i, b in enumerate(asciz_bytes(arg)):
                    img.mem[a + i] = b
                    blob_last = a + i
            elif d in ("word", "short", "byte"):
                size = {"word": 4, "short": 2, "byte": 1}[d]
                if re.fullmatch(r"-?(0x[0-9A-Fa-f]+|\d+)", arg):
                    v = int(arg, 0) & ((1 << (8 * size)) - 1)
                    raw = v.to_bytes(size, "little")
                    if is_data and size == 4:
                        numeric_words.append((module, a, v))
                else:
                    sym, _, add = arg.partition("+")
                    img.refs[a] = (sym.strip(), int(add, 0) if add.strip() else 0)
                    raw = bytes.fromhex(m["raw"]) if m["raw"] and len(m["raw"]) == 2 * size else bytes(size)
                for i, b in enumerate(raw):
                    img.mem[a + i] = b
                # A blob's tail in .word form (splat's choice for strings it does not see as
                # text: battling's heap type names) is the blob too.
                blob_last = max(blob_last, a + size - 1)
        if blob_start is not None:
            end = blob_last + 1
            blobs.append((module, blob_start[0], blob_start[1], end))
            img.ends.add(end)
    for module, a, v in numeric_words:
        for bmod, name, start, end in blobs:
            if bmod == module and start <= v < end and a not in images[module].refs:
                images[module].refs[a] = (name, v - start)
    return images, labels


def load_symbols(ver: str) -> dict[str, tuple[str, int, bool]]:
    """name -> (module, address, is_function) from config/<ver>/symbols/*.txt."""
    syms: dict[str, tuple[str, int, bool]] = {}
    for f in sorted((ROOT / "config" / ver / "symbols").glob("*.txt")):
        for line in f.read_text().splitlines():
            m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)", line)
            if m and m.group(1) not in syms:
                syms[m.group(1)] = (f.stem, int(m.group(2), 16), "type:func" in m.group(3))
    return syms


def module_images(ver: str) -> dict[str, tuple[int, int]]:
    """module -> (load address, end of its image) from config/<ver>/disc.yaml and the module configs."""
    out = {}
    disc = (ROOT / "config" / ver / "disc.yaml").read_text()
    for m in re.finditer(r"\{name:\s*(\w+),[^}]*?\bvram:\s*(0x[0-9A-Fa-f]+)", disc):
        cfg = ROOT / "config" / ver / f"{m.group(1)}.yaml"
        ends = re.findall(r"^  - \[(0x[0-9A-Fa-f]+)\]\s*$", cfg.read_text(), re.M) if cfg.is_file() else []
        lo = int(m.group(2), 16)
        out[m.group(1)] = (lo, lo + (int(ends[-1], 16) if ends else 0))
    return out


def module_bss(ver: str) -> dict[str, tuple[int, int]]:
    """module -> (start, end) of its BSS, for the modules whose config gives bss_size (main's
    ends where the overlays load). An overlay's BSS has no recorded bounds."""
    out = {}
    for cfg in sorted((ROOT / "config" / ver).glob("*.yaml")):
        text = cfg.read_text()
        start = re.search(r"^\s+start:\s*(0x[0-9A-Fa-f]+)", text, re.M)
        vram = re.search(r"^\s+vram:\s*(0x[0-9A-Fa-f]+)", text, re.M)
        bss = re.search(r"^\s+bss_size:\s*(0x[0-9A-Fa-f]+)", text, re.M)
        ends = re.findall(r"^  - \[(0x[0-9A-Fa-f]+)\]\s*$", text, re.M)
        if start and vram and bss and ends:
            lo = int(vram.group(1), 16) + int(ends[-1], 16) - int(start.group(1), 16)
            out[cfg.stem] = (lo, lo + int(bss.group(1), 16))
    return out


def module_retail(ver: str) -> dict[str, tuple[int, int, int]]:
    """module -> (load address, its first variable's (0: none in its image), its image's end; main's: its BSS's)."""
    out = {}
    bss = module_bss(ver)
    for mod, (lo, end) in module_images(ver).items():
        cfg = ROOT / "config" / ver / f"{mod}.yaml"
        if not cfg.is_file():
            continue
        text = cfg.read_text()
        start = int(re.search(r"^\s+start:\s*(0x[0-9A-Fa-f]+)", text, re.M).group(1), 16)
        data = re.search(r"^\s+- \[(0x[0-9A-Fa-f]+), \.?s?data\b", text, re.M)
        out[mod] = (lo, lo + int(data.group(1), 16) - start if data else 0, bss[mod][1] if mod in bss else end - start)
    return out


# Sub-modules load beside their host overlay (battle's at 0x801DE000-0x80280000, the field's
# mecha and debug overlays); nothing at the host's base can be loaded with them.
SUB_MODULES = {m: "battle" for m in ("battle_result", "battle_debug_selector", "battle_loader", "battle_event",
                                     "battle_debug", "battle_fx_circle_warp", "battle_fx_sprite_wobble",
                                     "battle_fx_model_shatter", "battle_fx_tiled_sprite", "battle_fx_sprite_band",
                                     "battle_fx_screen_ripple")}
SUB_MODULES.update(field_debug="field", field_mecha="field")


def coresident(a: str, b: str, extents: dict[str, tuple[int, int]]) -> bool:
    """Whether modules a and b can be loaded at the same time, from their images alone: main
    always is; a sub-module with its host; otherwise neither image may overlap the other's or
    the other's host's."""
    def overlap(x: str, y: str) -> bool:
        return extents[x][0] < extents[y][1] and extents[y][0] < extents[x][1]
    if a == b or "main" in (a, b) or SUB_MODULES.get(a) == b or SUB_MODULES.get(b) == a:
        return True
    if overlap(a, b):
        return False
    return not any(h is not None and h != y and overlap(y, h)
                   for x, y in ((a, b), (b, a)) for h in (SUB_MODULES.get(x),))


def elf_symbols(path: Path, *, allow_64: bool = False) -> list[tuple[str, int, int, int, int, int]]:
    """(name, value, size, type, binding, section index) of a little-endian ELF32 file's .symtab
    (also ELF64 for PC objects)."""
    b = path.read_bytes()
    if b[:6] == b"\x7fELF\x01\x01":
        shoff, = struct.unpack_from("<I", b, 0x20)
        shentsize, shnum = struct.unpack_from("<HH", b, 0x2E)
        shfmt, symfmt = "<10I", "<IIIBBH"
    elif allow_64 and b[:6] == b"\x7fELF\x02\x01":
        shoff, = struct.unpack_from("<Q", b, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", b, 0x3A)
        shfmt, symfmt = "<IIQQQQIIQQ", "<IBBHQQ"
    else:
        raise ValueError(f"{path}: not a little-endian {'ELF' if allow_64 else 'ELF32'} file")
    secs = [struct.unpack_from(shfmt, b, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for sec in secs:
        if sec[1] != 2:  # SHT_SYMTAB
            continue
        strtab = secs[sec[6]][4]
        for off in range(sec[4], sec[4] + sec[5], struct.calcsize(symfmt)):
            if b[4] == 1:
                name, value, size, info, _, shndx = struct.unpack_from(symfmt, b, off)
            else:
                name, info, _, shndx, value, size = struct.unpack_from(symfmt, b, off)
            out.append((b[strtab + name:b.index(b"\0", strtab + name)].decode(), value, size, info & 15, info >> 4,
                        shndx))
    return out


def ps1_elf(ver: str, mod: str) -> Path:
    """A module's image from the PS1 build (not a PC compiler's object)."""
    return ROOT / "build" / ver / f"{mod}.elf"


def ps1_elf_objects(path: Path) -> list[tuple[str, int, int]]:
    """(name, address, PS1 extent) of each global data symbol a PS1 build image defines, in its
    symbol table's order: what ps1_c_objects takes from the image (absolute symbols, such as the
    linker's, one byte)."""
    return [(name, value, max(size, 1) if shndx != 0xFFF1 else 1)
            for name, value, size, typ, bind, shndx in elf_symbols(path) if bind == 1 and typ in (0, 1) and shndx != 0]


# Object, nm type, value and, for ELF, the section index (None if unknown).
DataObjects = dict[str, tuple[str, str, int] | tuple[str, str, int, int | None]]


def c_object_names(where: DataObjects) -> set[str]:
    """One name per place among a module's C data objects (the first by name: aliases are one object)."""
    names = {}
    for name in sorted(where):
        loc = where[name]
        if len(loc) == 4:
            obj, _, value, section = loc
            # An ELF value is relative to its section. Without the index keep the name separate.
            key = (obj, section, value) if section is not None else name
        else:
            key = loc
        names.setdefault(key, name)
    return set(names.values())


def ps1_c_objects(ver: str, data: dict[str, DataObjects],
                  objects: dict[str, dict] | None = None) -> list[tuple[str, str, int, int, str]]:
    """The PS1 memory the C's own data objects stand for, from the PS1 build's images
    (build/<ver>/<module>.elf; the PS1 build passes before a PC build), or from `objects`
    (parse_ps1_objects: the images are then not opened, and each module's names must be the ones
    its PC objects give, else Ps1ObjectsError):
    (module, name, address, size, '') for each data object a module's PC objects define (one name
    per place: aliases are the same object): the PS1 C's data where the PS1 build placed it, and
    the port's own definitions of PS1 data (port/src/game/<module>/bss.c) at the symbol files'
    addresses, one byte each (their PS1 extent is not recorded). Missing or unreadable images
    are skipped with a warning."""
    out = []
    for mod, where in sorted(data.items()):
        names = c_object_names(where)
        if objects is not None:
            if set(objects[mod]["names"]) != names:
                missing, extra = names - set(objects[mod]["names"]), set(objects[mod]["names"]) - names
                raise Ps1ObjectsError(f"PS1 object facts: {mod}: the C data names are not this link's ({len(missing)} "
                                      f"not in the file, {len(extra)} not linked): the facts are another build's")
            syms = objects[mod]["objects"]
        else:
            elf = ps1_elf(ver, mod)
            try:
                syms = ps1_elf_objects(elf)
            except (OSError, ValueError, struct.error, IndexError) as e:
                print(f"warning: pc_link: {elf.relative_to(ROOT)} not read ({e}): its C data is not checked "
                      "against the generated data", file=sys.stderr)
                continue
        for name, value, extent in syms:
            if name in names:
                out.append((mod, name, value, extent, ""))
    return out


def array_alignment_promise(objs: list[str]) -> int:
    """The alignment the target's ABI promises a global array of 16 bytes or more, from the first
    object's machine: 16 on x86-64 (ELF EM_X86_64, and COFF: the Windows build), none (0) on
    aarch64 (ELF EM_AARCH64), whose ABI makes no such promise and whose loads and stores need no
    alignment on normal memory: its compilers may place such arrays on 8 and nothing relies on 16."""
    for obj in objs:
        try:
            with open(obj, "rb") as f:
                head = f.read(20)
        except OSError:
            continue
        if head[:8] == bytes.fromhex("cffaedfe0c000001"):  # Mach-O arm64
            return 0
        if head[:4] == b"\x7fELF" and len(head) == 20:
            return 0 if int.from_bytes(head[18:20], "little") == 183 else 16
        return 16
    return 16


def data_residues(where: DataObjects) -> dict[str, int | None]:
    """name -> its address mod 16 once linked, from its object (section offset and the section's
    alignment; ELF or, for the Windows build, COFF objects), or None where that is not known (a
    section aligned to less than 16)."""
    out: dict[str, int | None] = {}
    by_obj: dict[str, list[str]] = {}
    for name, loc in where.items():
        by_obj.setdefault(loc[0], []).append(name)
    for obj, names in by_obj.items():
        p = subprocess.run(["objdump", "-h", "-t", obj], capture_output=True, text=True)
        align: dict[str, int] = {}
        index: dict[int, str] = {}
        section: dict[str, str] = {}
        for line in p.stdout.splitlines():
            m = re.match(r"\s*(\d+)\s+(\S+)\s+[0-9a-f]+\s+[0-9a-f]+\s+[0-9a-f]+\s+[0-9a-f]+\s+2\*\*(\d+)", line)
            if m:
                index[int(m.group(1))] = m.group(2)
                align[m.group(2)] = 1 << int(m.group(3))
                continue
            m = re.match(r"\[\s*\d+\]\(sec\s+(-?\d+)\).*\s0x[0-9a-f]+\s+(\S+)$", line)  # COFF: 1-based
            if m:
                section[m.group(2)] = index.get(int(m.group(1)) - 1, "")
                continue
            left, _, right = line.partition("\t")  # ELF: value flags section<TAB>size name
            if right and left.split():
                section[right.split()[-1]] = left.split()[-1]
        for name in names:
            sec = section.get(name)
            out[name] = where[name][2] % 16 if sec is not None and align.get(sec, 0) >= 16 else None
    return out


EXTERN_DECL = re.compile(r"\bextern\b[^;{}]*;")
LINE_MARKER = re.compile(r'^# (\d+) "([^"]*)"', re.M)


def alias_declarations(hazards: dict[str, list[str]], ver: str, cc: str) -> list[str]:
    """For each name that sits off the ABI's array alignment and is declared as an array of 16
    bytes or more: the files whose first declaration of it (later ones inherit its attributes)
    lacks __attribute__((aligned(1))) (PORT_ALIAS), read from each referencing file's
    preprocessed text, with where that declaration is. A file that declares it as no array, or
    as one of unknown size, makes no promise. The declaration must name one declarator (a
    trailing attribute applies to the last one only)."""
    by_src: dict[Path, list[str]] = {}
    for name, objs in hazards.items():
        for obj in objs:
            by_src.setdefault(source_of(obj), []).append(name)
    flags = probe_flags(cc) if by_src else []
    out = []
    for src, names in sorted(by_src.items()):
        p = subprocess.run([cc, "-E", *GAME_FLAGS, *flags, *LAYOUTS["pc"], f"-DVERSION_{ver.upper()}", str(src)],
                           cwd=ROOT, capture_output=True, text=True)
        if p.returncode != 0:
            raise ProbeError(f"{src} does not preprocess with {cc}:\n{p.stderr.strip()[-800:]}")
        text = p.stdout
        # A marker '# N "file" ...' says the line after it is line N of that file.
        markers = [(text.find("\n", m.end()) + 1, m.group(2), int(m.group(1))) for m in LINE_MARKER.finditer(text)]
        starts = [m[0] for m in markers]

        def where(pos: int) -> str:
            i = bisect.bisect_right(starts, pos) - 1
            if i < 0:
                return "?"
            start, path, line = markers[i]
            return f"{os.path.relpath(ROOT / path, ROOT)}:{line + text.count(chr(10), start, pos)}"
        decls = [(m.start(), re.sub(r"\s+", " ", m.group(0))) for m in EXTERN_DECL.finditer(text)]
        for name in sorted(set(names)):
            mine = [(pos, d) for pos, d in decls if re.search(rf"\b{name}\b", d)]
            if not any(re.search(rf"\b{name}\s*\[\s*[^\s\]]", d) for _, d in mine):
                continue  # not declared here as an array of known size (an incomplete one promises nothing)
            pos, d = mine[0]
            depth, commas = 0, 0
            for ch in d:
                depth += ch in "([{"
                depth -= ch in ")]}"
                commas += ch == "," and depth == 0
            if commas:
                out.append(f"{name}: {where(pos)}: declare it on its own: {d}")
            elif not re.search(r"\baligned\s*\(\s*1\s*\)", d):
                out.append(f"{name}: {where(pos)}: {d}")
    return sorted(set(out))


# PC objects that overlap PS1 memory another one holds, on purpose: the pair, and why.
SEPARATE = {
    frozenset({("field", "op9DVar1"), ("field", "D_800B235C")}):
        "port/src/game/field/bss.c: the sequence pointer the PS1 keeps in op9DVar1's padding is 8 bytes "
        "on the PC, so it has its own storage",
    frozenset({("main", "battleScriptGameStateVars"), ("main", "g_spuVolumes")}):
        "game_init.c clears 20 s16 (0x28 bytes) of a 16-entry table: on the PS1 the last 8 bytes are "
        "g_spuVolumes' mask and master volume shadow; the PC keeps the two objects apart, as the game "
        "never notices (xg-bwn: the mask is clear then, the shadow is recomputed before each use)",
}


def overlapping_storage(objs: list[tuple[str, str, int, int, str]], extents: dict[str, tuple[int, int]],
                        allowed: dict[frozenset, str] | None = None, used: set | None = None) -> list[str]:
    """Pairs of PC objects whose PS1 ranges overlap in modules that can be loaded together
    (the same module included), unless one of them says why it may or the pair is `allowed`
    (each allowed pair met goes into `used`)."""
    objs = sorted((o for o in objs if o[3] > 0 and o[0] in extents), key=lambda o: (o[2], o[0], o[1]))
    out = []
    for i, (m, n, a, size, why) in enumerate(objs):
        for m2, n2, a2, size2, why2 in objs[i + 1:]:
            if a2 >= a + size:
                break  # sorted by address: nothing later starts inside this one
            if (m, n) == (m2, n2) or why or why2 or not coresident(m, m2, extents):
                continue
            pair = frozenset({(m, n), (m2, n2)})
            if allowed and pair in allowed:
                if used is not None:
                    used.add(pair)
                continue
            out.append(f"{m} {n} 0x{a:08X}+0x{size:X} and {m2} {n2} 0x{a2:08X}+0x{size2:X}")
    return out


def short_tails(shorter: list[tuple[str, str, int, int, int]], placed: list[tuple[str, str, int, int, str]],
                images: dict[str, Image], extents: dict[str, tuple[int, int]]) -> list[str]:
    """The PS1 data the PC drops past the end of objects of a declared size (tails.txt): for each
    of `shorter` (module, name, address, declared size, label extent), the bytes from its declared
    end to the first object of `placed` (module, name, address, size, why) in a module loaded with
    it, or to its label's end. Whether they are data or BSS comes from the image's layout; no byte
    is read (tools/tailcheck.py reads them), so every way of linking writes the same lines."""
    starts = sorted((a, m) for m, _, a, size, _ in placed if size)
    out = []
    for m, n, a, q, ext in shorter:
        end = a + ext
        i = bisect.bisect_left(starts, (a + q, ""))
        while i < len(starts) and starts[i][0] < end:
            if starts[i][1] in extents and coresident(m, starts[i][1], extents):
                end = starts[i][0]
                break
            i += 1
        if end > a + q:
            img = images.get(m)
            kind = "data" if img is not None and img.filled(a + q, end - a - q) else "bss"
            out.append(f"{m} {n} 0x{a:08X} declared 0x{q:X} extent 0x{end - a:X} {kind}")
    return sorted(out)


def sdk_functions(game_root: Path = ROOT) -> set[str]:
    names = set()
    for h in [game_root / "include/psyq.h", *sorted((game_root / "include/psyq").glob("*.h"))]:
        names |= set(re.findall(r"^[\w\s\*]*?\b(\w+)\s*\([^;{]*\)\s*;", h.read_text(), re.M))
    return names


def elf_data_sections(obj: str) -> dict[tuple[str, int], int]:
    """Section index by external symbol and value. Section names need not be unique."""
    try:
        symbols = elf_symbols(Path(obj), allow_64=True)
    except (OSError, ValueError, struct.error, IndexError):
        return {}
    return {(name, value): shndx for name, value, _, _, bind, shndx in symbols
            if bind and 0 < shndx < 0xFF00}  # no undefined or reserved indices


def write_changed(path: Path, text: str) -> None:
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


MACHO = bytes.fromhex("cffaedfe0c000001")


def nm_tool(head: bytes) -> list[str]:
    if head == MACHO and sys.platform != "darwin":
        return ["llvm-nm"]
    if sys.platform.startswith("freebsd"):  # its nm prefers the addressless bitcode symbols in fat LTO objects
        return ["/usr/bin/nm", "--no-llvm-bc"]
    return ["nm"]


def object_symbols(obj: str) -> tuple[bytes, str]:
    """An object's first bytes, and its symbols as nm lists them."""
    with open(obj, "rb") as f:
        head = f.read(8)
    tool = nm_tool(head)
    out = subprocess.run([*tool, obj], capture_output=True, text=True, check=True).stdout
    if re.search(r" C __gnu_lto_slim$", out, re.M):  # (nm shows this name alone where it has no plugin to read more)
        raise SystemExit(f"pc_link: nm cannot read {obj}: it holds GCC's intermediate code alone, and nm has no plugin "
                         "for that (build with -DXG_FAT_LTO=ON)")
    return head, out


def nm(objs: list[str], *, platform: bool = False) -> tuple[
        set[str], dict[str, list[str]], set[str], DataObjects, dict[str, list[str]]]:
    """(defined names, undefined name -> objects referencing it, common names, defined data name ->
    where it is (DataObjects, including the section index for ELF); and
    every name any of the objects references, those the others define included).
    The platform's weak references need a module export if a module defines
    them. A game object's weak references must never request a stub."""
    defined, undefined, common, data = set(), {}, set(), {}
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        listed = list(pool.map(object_symbols, objs))
    for o, (head, out) in zip(objs, listed):
        macho = head == MACHO
        # Mach-O nm reports weak imports as U. Only the game scan must tell
        # them apart. Use the object's N_WEAK_REF flag, before removing '_'.
        weak = pc_macho.Object(Path(o).read_bytes()).symbols(weak_refs_only=True) if macho and not platform else {}
        sections = None
        for line in out.splitlines():
            parts = line.split()
            if macho:
                if not parts or not parts[-1].startswith("_") or parts[-1] in weak:
                    continue
                parts[-1] = parts[-1][1:]
            if len(parts) == 2 and (parts[0] == "U" or (platform and parts[0] in ("w", "v"))):
                undefined.setdefault(parts[1], []).append(o)
            elif len(parts) == 3 and parts[1].isupper():
                if parts[1] == "C":
                    common.add(parts[2])
                    undefined.setdefault(parts[2], []).append(o)
                else:
                    defined.add(parts[2])
                    if parts[1] in "BDGRSV":
                        name, value = parts[2], int(parts[0], 16)
                        if head[:4] == b"\x7fELF":
                            if sections is None:
                                sections = elf_data_sections(o)
                            data[name] = (o, parts[1], value, sections.get((name, value)))
                        else:
                            data[name] = (o, parts[1], value)
    return defined, {k: v for k, v in undefined.items() if k not in defined}, common, data, undefined


def write_platform_names(path: Path, objs: list[str]) -> None:
    """What of the platform layer the link needs: "D <name>" for a name the objects define, "U <name>" for one they only
    use."""
    defined, undefined, _, _, _ = nm(objs, platform=True)
    write_changed(path, "".join(f"{kind} {name}\n" for kind, names in (("D", defined), ("U", undefined))
                                for name in sorted(names)))


def read_platform_names(path: Path) -> tuple[set[str], set[str]]:
    """(defined, only used) from such a file."""
    names: dict[str, set[str]] = {"D": set(), "U": set()}
    for line in path.read_text().splitlines():
        kind, name = line.split(" ")
        names[kind].add(name)
    return names["D"], names["U"]


def source_of(obj: str) -> Path:
    """CMake object .../CMakeFiles/game_x.dir/<path>.c.o (.c.obj) -> the .c file.

    Game sources outside port/ keep their absolute path; port/src files are
    relative to port/."""
    m = re.search(r"\.dir(/.*\.c)\.o(?:bj)?$", obj)  # .obj: Windows
    if not m:
        raise ValueError(obj)
    path = Path(m.group(1))
    return path if path.exists() else ROOT / "port" / m.group(1).lstrip("/")


class ProbeError(Exception):
    """A layout probe that could not run: the link stops rather than guess sizes."""


def probe_flags(cc: str) -> list[str]:
    """The flags that make the probe compiler accept the game C (PERMISSIVE), by its family."""
    try:
        p = subprocess.run([cc, "-dM", "-E", "-x", "c", "-"], input="", capture_output=True, text=True)
    except OSError as e:
        raise ProbeError(f"cannot run the probe compiler {cc}: {e}") from e
    if p.returncode != 0:
        raise ProbeError(f"the probe compiler {cc} does not preprocess an empty file:\n{p.stderr.strip()}")
    macros = set(re.findall(r"^#define (\w+)", p.stdout, re.M))
    family = "clang" if "__clang__" in macros else "gcc" if "__GNUC__" in macros else None
    if family is None:
        raise ProbeError(f"the probe compiler {cc} is neither GCC nor clang (set XG_PROBE_CC)")
    return PERMISSIVE[family]


PROBE_ERROR = re.compile(r"^(?P<file>.*?):(?P<line>\d+):\d+: (?:fatal )?error: ", re.M)


def probe_sizes(needed: dict[str, list[str]], ver: str, cc: str) -> dict[str, dict[str, int | None]]:
    """name -> {'pc', 'pc_elem', 'ps1', 'ps1_elem'} sizes (None where sizeof fails), from the files using it.

    A probe line may fail (sizeof an incomplete array, the element of a non-array); anything else
    that keeps a probe from giving sizes raises ProbeError: a source that does not compile, an
    error outside the probe lines, a probe the object lacks, a name with no size in a layout."""
    by_src: dict[Path, list[str]] = {}
    for name, objs in needed.items():
        for obj in objs:
            by_src.setdefault(source_of(obj), []).append(name)
    jobs = [(src, names, layout, elem) for src, names in by_src.items() for layout in LAYOUTS for elem in (0, 1)]
    flags = probe_flags(cc)
    # Mach-O nm carries no object sizes. Ask clang for ELF size probes on Darwin,
    # for the arm64 layout and for the PS1's 32-bit pointer layout.
    layouts = LAYOUTS
    size_nm = ["nm"]
    if sys.platform == "darwin":
        layouts = {"pc": ["-target", "aarch64-unknown-linux-gnu"],
                   "ps1": ["-target", "i386-unknown-linux-gnu", "-DXG_PS1_LAYOUT"]}
        size_nm = ["xcrun", "llvm-nm"]

    def run(job):
        src, names, layout, elem = job
        names = list(dict.fromkeys(names))
        result: dict[str, int | None] = {n: None for n in names}
        what = f"{src} ({layout} layout{', element sizes' if elem else ''})"
        with tempfile.TemporaryDirectory() as tmp:
            c, o = Path(tmp) / "probe.c", Path(tmp) / "probe.o"
            while names:
                lines = [f'#include "{src}"']
                for i, n in enumerate(names):
                    lines.append(f"char xg_probe_{i}[sizeof({'(' + n + ')[0]' if elem else n})];")
                c.write_text("\n".join(lines) + "\n")
                p = subprocess.run([cc, "-c", *GAME_FLAGS, *flags, *layouts[layout], f"-DVERSION_{ver.upper()}",
                                    str(c), "-o", str(o)], cwd=ROOT, capture_output=True, text=True)
                if p.returncode != 0:
                    bad, other = set(), []
                    for m in PROBE_ERROR.finditer(p.stderr):
                        i = int(m["line"]) - 2  # line 1 includes the source
                        if m["file"] == str(c) and 0 <= i < len(names):
                            bad.add(i)
                        else:
                            other.append(p.stderr[m.start():].splitlines()[0])
                    if other or not bad:
                        raise ProbeError(f"{what} does not compile with {cc}:\n  "
                                         + "\n  ".join(other[:10] or p.stderr.strip().splitlines()[-10:]))
                    names = [n for i, n in enumerate(names) if i not in bad]
                    continue
                nm_out = subprocess.run([*size_nm, "-S", str(o)], capture_output=True, text=True)
                if nm_out.returncode != 0:
                    raise ProbeError(f"nm -S failed on the probe of {what}:\n{nm_out.stderr.strip()}")
                found = {int(m.group(2)): int(m.group(1), 16)
                         for m in re.finditer(r"^\S+ (\S+) [BbCcDd] xg_probe_(\d+)$", nm_out.stdout, re.M)}
                lost = [n for i, n in enumerate(names) if i not in found]
                if lost:
                    raise ProbeError(f"the probe of {what} compiled, but nm shows no size for "
                                     f"{', '.join(lost[:8])}{' ...' if len(lost) > 8 else ''}")
                for i, v in found.items():
                    result[names[i]] = v
                break
        key = f"{layout}{'_elem' if elem else ''}"
        return key, result

    sizes: dict[str, dict[str, int | None]] = {n: {} for n in needed}
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for key, result in pool.map(run, jobs):
            for n, v in result.items():
                if v is not None and (sizes[n].get(key) is None or v > sizes[n][key]):
                    sizes[n][key] = v
    # Every name has a size in each layout, its own or its element's, and the two layouts agree on
    # which: the declarations are the same, only pointers and tags change size.
    odd = []
    for n, s in sorted(sizes.items()):
        got = {k for k, v in s.items() if v is not None}
        if not got & {"pc", "pc_elem"} or not got & {"ps1", "ps1_elem"} or \
                ({"pc", "ps1"} & got and not {"pc", "ps1"} <= got) or \
                ({"pc_elem", "ps1_elem"} & got and not {"pc_elem", "ps1_elem"} <= got):
            odd.append(f"{n} ({', '.join(sorted(got)) or 'no size at all'})")
    if odd:
        stale = stale_objects([n for n, s in sizes.items() if not any(v is not None for v in s.values())],
                              needed, ver, cc, flags)
        if stale:
            for obj in stale:
                Path(obj).unlink(missing_ok=True)
            raise ProbeError(
                f"{len(stale)} object(s) reference names their sources no longer spell: they were compiled "
                "from other text (a source replaced by an older-dated copy, which make tools do not see as "
                "a change). Removed them; build again:\n  "
                + "\n  ".join(f"{obj} ({', '.join(names[:4])}{' ...' if len(names) > 4 else ''})"
                              for obj, names in list(stale.items())[:20]))
        raise ProbeError(f"layout probes with {cc} left {len(odd)} name(s) without sizes in both layouts:\n  "
                         + "\n  ".join(odd[:20]))
    return sizes


def stale_objects(names: list[str], needed: dict[str, list[str]], ver: str, cc: str,
                  flags: list[str]) -> dict[str, list[str]]:
    """Objects that reference a name (here: one no probe could size) their source does not spell
    even once after preprocessing: compiled from older text, so a rebuild, not the link, is wrong.

    An object only names what its source spelled when it was compiled (through macros too: the
    preprocessed text has the expansion), so a name the current source lacks means the object is
    stale: a file put back with an older modification time than the object (a copy that keeps
    times) is not rebuilt, and the next run of this script meets the old object."""
    spelled: dict[Path, set[str] | None] = {}
    stale: dict[str, list[str]] = {}
    for n in names:
        for obj in dict.fromkeys(needed.get(n, [])):
            src = source_of(obj)
            if src not in spelled:
                p = subprocess.run([cc, "-E", *GAME_FLAGS, *flags, *LAYOUTS["pc"], f"-DVERSION_{ver.upper()}",
                                    str(src)], cwd=ROOT, capture_output=True, text=True)
                spelled[src] = set(re.findall(r"[A-Za-z_]\w*", p.stdout)) if p.returncode == 0 else None
            if spelled[src] is not None and n not in spelled[src]:
                stale.setdefault(obj, []).append(n)
    return stale


def pointers_outside(out_by_module: dict[str, list[str]]) -> list[str]:
    """Generated pointers `(char*)X + N` into a generated byte object X with N at or past its end.

    Byte objects keep the PS1 offsets, so N must lie inside X; a pointer past it reads whatever the
    PC linker put next (battling's heap type names past a string blob cut at its last .asciz)."""
    sizes: dict[str, int] = {}
    refs: list[tuple[str, str, int]] = []
    for mod, lines in out_by_module.items():
        for line in lines:
            for m in re.finditer(r"\bunsigned char (\w+)\[(\d+)\]", line):
                sizes[m.group(1)] = max(sizes.get(m.group(1), 0), int(m.group(2)))
            for m in re.finditer(r"\(char\*\)(\w+) \+ (\d+)\)", line):
                refs.append((mod, m.group(1), int(m.group(2))))
    return [f"{mod}: {sym} + {add} (the object is {sizes[sym]} bytes)"
            for mod, sym, add in refs if sym in sizes and add >= sizes[sym]]


def relayout(img: Image, addr: int, q: int, size_pc: int, s: dict, sources: list | None = None) -> list | None:
    """Retail bytes of a struct (or struct array) with pointers, in the PC layout, as 8-byte words
    (ints, or (symbol, addend) for a pointer); None when the layout cannot be derived. `sources`,
    when given, gets each PC byte's PS1 address (None for a pointer or padding byte).

    The pointer fields are the element offsets where any element holds a symbolised word; every
    other byte keeps its order, and a pointer field moves to the next 8-byte boundary and takes 8
    bytes. Each element must come out at the PC element size the compiler gives the type, short of
    its final padding: a guard against fields the data cannot show (a NULL-only pointer, an 8-byte
    integer, a nested struct's own padding). Read the result where it matters."""
    e1 = s.get("ps1_elem") or q
    e2 = s.get("pc_elem") or size_pc
    if not q or not e1 or q % e1 or size_pc != (q // e1) * e2 or e2 % 8:
        return None
    ptr_offs = {(a - addr) % e1 for a, _, _ in img.refs_in(addr, q)}
    if any(o % 4 for o in ptr_offs):
        return None
    out: list = []  # bytes (int) and pointers ((symbol, addend), 8 bytes each)
    src: list = []  # each byte's PS1 address
    for i in range(q // e1):
        base, start, o = addr + i * e1, len(out), 0
        while o < e1:
            if o in ptr_offs:
                while (len(out) - start) % 8:
                    out.append(0)
                    src.append(None)
                if base + o in img.refs:
                    out.append(img.refs[base + o])
                elif img.nonzero(base + o, 4):
                    return None  # a number in a pointer field
                else:
                    out.append(("", 0))
                out += [None] * 7
                src += [None] * 8
                o += 4
            else:
                out.append(img.mem.get(base + o, 0))
                src.append(base + o)
                o += 1
        if (len(out) - start + 7) // 8 * 8 != e2:
            return None  # the PC type has more (or less) than the fields the data shows
        src += [None] * (e2 - (len(out) - start))
        out += [0] * (e2 - (len(out) - start))
    words: list = []
    for w in range(0, len(out), 8):
        chunk = out[w:w + 8]
        if isinstance(chunk[0], tuple):
            words.append(chunk[0] if chunk[0][0] else 0)
        elif any(isinstance(c, tuple) or c is None for c in chunk):
            return None
        else:
            words.append(int.from_bytes(bytes(chunk), "little"))
    if sources is not None:
        sources[:] = src
    return words


# Where the retail bytes go: the executable holds none of them. Each module's
# generated objects are declared as before (same sizes, same order), as zero
# storage in .data, and a copy list says which bytes of the module's file on
# the player's disc fill them (port/src/system/gamedata.c, at startup, before
# anything reads them). A copy is (object + offset, offset in the file, size).
DISC_SPECIFIC = 0x80000000  # size flag: bytes each disc has its own (not hashed)
# Main's embedded file table (0x8000 bytes at 0x80010004) and directory table
# (0x80 bytes at 0x80018004) differ between the two discs' boot executables
# (port/src/cd/boot.c): the copy takes them from the disc read, and the check
# that the disc is this build's release leaves them out. [start, end) by address.
DISC_RANGES = {"main": [(0x80010004, 0x80018084)]}


def copy_runs(pairs: list[tuple[int, int | None]], img: Image,
              cuts: list[tuple[int, int]] = ()) -> list[tuple[int, int, int]]:
    """(destination offset, PS1 address, size) runs from (destination offset, PS1 address) pairs,
    over the addresses the module's data holds (other bytes stay zero); a run never crosses
    the start or end of a range in `cuts`."""
    edges = {e for r in cuts for e in r}
    runs: list[tuple[int, int, int]] = []
    for off, a in pairs:
        if a is None or a not in img.mem:
            continue
        if runs and runs[-1][0] + runs[-1][2] == off and runs[-1][1] + runs[-1][2] == a and a not in edges:
            runs[-1] = (runs[-1][0], runs[-1][1], runs[-1][2] + 1)
        else:
            runs.append((off, a, 1))
    return runs


def fnv1a64(chunks) -> int:
    h = 0xCBF29CE484222325
    for chunk in chunks:
        for b in chunk:
            h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def disc_files(ver: str) -> dict[str, dict]:
    """module -> where its file is on the disc (config/<ver>/disc.yaml): {'iso'} for the boot
    executable, else {'dir', 'file', 'lzss'}; and 'path', its extracted image under disc/<ver>/."""
    out = {}
    for m in re.finditer(r"\{(name:[^}]*)\}", (ROOT / "config" / ver / "disc.yaml").read_text()):
        kv = dict((k.strip(), v.strip()) for k, _, v in (p.partition(":") for p in m.group(1).split(", ")
                                                          if ":" in p and not p.strip().startswith("copies")))
        name = kv["name"]
        entry = {"path": ROOT / "disc" / ver / (f"{name}.exe" if "iso" in kv else f"{name}.bin")}
        if "iso" in kv:
            entry["iso"] = kv["iso"]
        else:
            entry.update(dir=int(kv["dir"], 0), file=int(kv["file"], 0), lzss=kv.get("lzss") == "true")
        out[name] = entry
    return out


def boot_name(files: dict[str, dict]) -> str | None:
    """The boot executable's name on the disc (its `iso` entry): one region's, not the other's."""
    return next((info["iso"] for info in files.values() if "iso" in info), None)


# The link facts (module docstring): what the link takes from each module's extracted image.
FACTS_FORMAT = "xenogears-pc-link-facts"
FACTS_VERSION = 1
FACTS_KEYS = {"format", "version", "region", "boot", "modules"}
MODULE_FACTS_KEYS = {"size", "copies", "hash", "differs"}
HEX64 = re.compile(r"[0-9a-f]{16}")


class FactsError(ValueError):
    """Link facts that are not this link's, or not link facts."""


def copy_fingerprint(runs: list[tuple[str, int, int, int, int, bool]]) -> int:
    """FNV-1a of a module's copy list as addresses and sizes (PS1 address, file offset, size,
    disc-specific): facts for one copy list are not used for another."""
    return fnv1a64(struct.pack("<IIIB", a, rom, n, own) for _, _, a, rom, n, own in runs)


class DiscFacts:
    """Link facts from the extracted images (disc/<ver>/)."""

    def module(self, owner: str, info: dict | None, runs: list, img: Image | None) -> dict:
        path = info["path"] if info else None
        size = path.stat().st_size if path is not None and path.exists() else 0
        hash_chunks, differs = [], []
        if runs:
            image = path.read_bytes()
            for i, (_, _, a, rom, n, own) in enumerate(runs):
                got = image[rom:rom + n]
                if len(got) == n and got != img.get(a, n):
                    differs.append(i)
                if not own:
                    hash_chunks.append(got)
        return {"size": size, "copies": copy_fingerprint(runs), "hash": fnv1a64(hash_chunks), "differs": differs}


class MetadataFacts:
    """Link facts from a file (load_facts); the extracted images are not opened."""

    def __init__(self, doc: dict):
        self.modules = doc["modules"]

    def module(self, owner: str, info: dict | None, runs: list, img: Image | None) -> dict:
        facts = self.modules.get(owner)
        if facts is None:
            raise FactsError(f"link facts: no entry for {owner}")
        if facts["copies"] != copy_fingerprint(runs):
            raise FactsError(f"link facts: {owner}'s copy list is not the one this link computes "
                             f"(the facts are another build's)")
        if facts["differs"] and facts["differs"][-1] >= len(runs):
            raise FactsError(f"link facts: {owner}: differs names copy {facts['differs'][-1]} of {len(runs)}")
        return facts


def _no_duplicates(pairs: list[tuple[str, object]]) -> dict:
    out = {}
    for k, v in pairs:
        if k in out:
            raise FactsError(f"link facts: key {k!r} given twice")
        out[k] = v
    return out


def parse_facts(text: str, ver: str, boot: str | None, modules: list[str]) -> dict:
    """Link facts from their JSON, checked against this link (region `ver`, boot file `boot`,
    the modules linked): {'format', 'version', 'region', 'boot', 'modules': {module: {'size',
    'copies', 'hash', 'differs'}}}, with the copy fingerprint and hash as ints. FactsError on
    anything else; nothing is filled in."""
    try:
        doc = json.loads(text, object_pairs_hook=_no_duplicates)
    except json.JSONDecodeError as e:
        raise FactsError(f"link facts: not JSON ({e})") from None
    if not isinstance(doc, dict) or set(doc) != FACTS_KEYS:
        got = sorted(doc) if isinstance(doc, dict) else type(doc).__name__
        raise FactsError(f"link facts: want keys {sorted(FACTS_KEYS)}, got {got}")
    if doc["format"] != FACTS_FORMAT or doc["version"] != FACTS_VERSION or type(doc["version"]) is not int:
        raise FactsError(f"link facts: format {doc['format']!r} version {doc['version']!r}, "
                         f"want {FACTS_FORMAT!r} version {FACTS_VERSION}")
    if doc["region"] != ver:
        raise FactsError(f"link facts: region {doc['region']!r}, but this link is {ver!r}")
    if not isinstance(doc["boot"], str) or doc["boot"] != boot:
        raise FactsError(f"link facts: boot file {doc['boot']!r}, but config/{ver}/disc.yaml's is {boot!r}")
    mods = doc["modules"]
    if not isinstance(mods, dict):
        raise FactsError("link facts: modules is not an object")
    missing, extra = sorted(set(modules) - set(mods)), sorted(set(mods) - set(modules))
    if missing or extra:
        raise FactsError(f"link facts: modules missing {missing}, not linked {extra}")
    out = {}
    for m in modules:
        e = mods[m]
        if not isinstance(e, dict) or set(e) != MODULE_FACTS_KEYS:
            raise FactsError(f"link facts: {m}: want keys {sorted(MODULE_FACTS_KEYS)}")
        size, differs = e["size"], e["differs"]
        if type(size) is not int or not 0 <= size <= 0xFFFFFFFF:
            raise FactsError(f"link facts: {m}: size {size!r} is not an unsigned 32-bit number")
        for k in ("copies", "hash"):
            if not isinstance(e[k], str) or not HEX64.fullmatch(e[k]):
                raise FactsError(f"link facts: {m}: {k} {e[k]!r} is not 16 lowercase hex digits")
        if (not isinstance(differs, list) or any(type(i) is not int or i < 0 for i in differs)
                or differs != sorted(set(differs))):
            raise FactsError(f"link facts: {m}: differs is not an ascending list of copy indices")
        out[m] = {"size": size, "copies": int(e["copies"], 16), "hash": int(e["hash"], 16), "differs": differs}
    return {**doc, "modules": out}


def load_facts(path: Path, ver: str, boot: str | None, modules: list[str]) -> dict:
    try:
        text = path.read_text()
    except OSError as e:
        raise FactsError(f"link facts: {e}") from None
    return parse_facts(text, ver, boot, modules)


def facts_json(ver: str, boot: str | None, facts: dict[str, dict]) -> str:
    """The link facts file for region `ver` (parse_facts reads it)."""
    doc = {"format": FACTS_FORMAT, "version": FACTS_VERSION, "region": ver, "boot": boot,
           "modules": {m: {"size": f["size"], "copies": f"{f['copies']:016x}", "hash": f"{f['hash']:016x}",
                           "differs": list(f["differs"])} for m, f in sorted(facts.items())}}
    return json.dumps(doc, indent=1, sort_keys=True) + "\n"


# The PS1 object facts (module docstring): what the link takes from the PS1 build's images.
PS1_OBJECTS_FORMAT = "xenogears-pc-link-ps1-objects"
PS1_OBJECTS_VERSION = 1
PS1_SYMBOL = re.compile(r"[A-Za-z_.$][A-Za-z0-9_.$]*")


class Ps1ObjectsError(ValueError):
    """PS1 object facts that are not this link's, or not PS1 object facts."""


def _ps1_no_duplicates(pairs: list[tuple[str, object]]) -> dict:
    out = {}
    for k, v in pairs:
        if k in out:
            raise Ps1ObjectsError(f"PS1 object facts: key {k!r} given twice")
        out[k] = v
    return out


def read_ps1_objects(ver: str, modules: list[str]) -> dict[str, list[tuple[str, int, int]]]:
    """Every linked module's ps1_elf_objects, from build/<ver>/; an image that cannot be read stops
    (no module is left out of a facts file)."""
    out = {}
    for mod in modules:
        elf = ps1_elf(ver, mod)
        try:
            out[mod] = ps1_elf_objects(elf)
        except (OSError, ValueError, struct.error, IndexError) as e:
            raise Ps1ObjectsError(f"PS1 object facts: {elf.relative_to(ROOT)} not read ({e})") from None
    return out


def ps1_objects_facts(data: dict[str, DataObjects],
                      elf_objects: dict[str, list[tuple[str, int, int]]]) -> dict[str, dict]:
    """The PS1 object facts for this link: per module, the C data names its PC objects give
    (c_object_names) and, of the image's ps1_elf_objects, those with one of them."""
    out = {}
    for mod in elf_objects:
        names = c_object_names(data.get(mod, {}))
        out[mod] = {"names": sorted(names), "objects": [o for o in elf_objects[mod] if o[0] in names]}
    return out


def parse_ps1_objects(text: str, ver: str, boot: str | None, modules: list[str]) -> dict[str, dict]:
    """PS1 object facts from their JSON, checked against this link (region `ver`, boot file `boot`,
    the modules linked): module -> {'names': [name], 'objects': [(name, address, extent)]}
    (ps1_objects_facts). Ps1ObjectsError on anything else; nothing is filled in."""
    try:
        doc = json.loads(text, object_pairs_hook=_ps1_no_duplicates)
    except json.JSONDecodeError as e:
        raise Ps1ObjectsError(f"PS1 object facts: not JSON ({e})") from None
    if not isinstance(doc, dict) or set(doc) != FACTS_KEYS:
        got = sorted(doc) if isinstance(doc, dict) else type(doc).__name__
        raise Ps1ObjectsError(f"PS1 object facts: want keys {sorted(FACTS_KEYS)}, got {got}")
    if doc["format"] != PS1_OBJECTS_FORMAT or type(doc["version"]) is not int or doc["version"] != PS1_OBJECTS_VERSION:
        raise Ps1ObjectsError(f"PS1 object facts: format {doc['format']!r} version {doc['version']!r}, "
                              f"want {PS1_OBJECTS_FORMAT!r} version {PS1_OBJECTS_VERSION}")
    if not isinstance(doc["region"], str) or doc["region"] != ver:
        raise Ps1ObjectsError(f"PS1 object facts: region {doc['region']!r}, but this link is {ver!r}")
    if not isinstance(doc["boot"], str) or doc["boot"] != boot:
        raise Ps1ObjectsError(f"PS1 object facts: boot file {doc['boot']!r}, but config/{ver}/disc.yaml's is {boot!r}")
    mods = doc["modules"]
    if not isinstance(mods, dict):
        raise Ps1ObjectsError("PS1 object facts: modules is not an object")
    missing, extra = sorted(set(modules) - set(mods)), sorted(set(mods) - set(modules))
    if missing or extra:
        raise Ps1ObjectsError(f"PS1 object facts: modules missing {missing}, not linked {extra}")
    out = {}
    for m in modules:
        if not isinstance(mods[m], dict) or set(mods[m]) != {"names", "objects"}:
            raise Ps1ObjectsError(f"PS1 object facts: {m}: want keys ['names', 'objects']")
        names, objects = mods[m]["names"], mods[m]["objects"]
        if (not isinstance(names, list) or any(not isinstance(n, str) or not PS1_SYMBOL.fullmatch(n) for n in names)
                or names != sorted(set(names))):
            raise Ps1ObjectsError(f"PS1 object facts: {m}: names is not an ascending list of symbol names")
        if not isinstance(objects, list):
            raise Ps1ObjectsError(f"PS1 object facts: {m}: objects is not a list of [name, address, extent]")
        seen, syms = set(), []
        for e in objects:
            if not isinstance(e, list) or len(e) != 3:
                raise Ps1ObjectsError(f"PS1 object facts: {m}: {e!r} is not [name, address, extent]")
            name, a, n = e
            if not isinstance(name, str) or name not in names:
                raise Ps1ObjectsError(f"PS1 object facts: {m}: object {name!r} is not one of its names")
            if name in seen:
                raise Ps1ObjectsError(f"PS1 object facts: {m}: {name} given twice")
            if type(a) is not int or type(n) is not int or not 0 <= a <= 0xFFFFFFFF or not 1 <= n <= 0x100000000 - a:
                raise Ps1ObjectsError(f"PS1 object facts: {m} {name}: address {a!r} and extent {n!r} are not "
                                      "a range of 32-bit addresses")
            seen.add(name)
            syms.append((name, a, n))
        out[m] = {"names": names, "objects": syms}
    return out


def load_ps1_objects(path: Path, ver: str, boot: str | None, modules: list[str]) -> dict[str, dict]:
    try:
        text = path.read_text()
    except OSError as e:
        raise Ps1ObjectsError(f"PS1 object facts: {e}") from None
    return parse_ps1_objects(text, ver, boot, modules)


def ps1_objects_json(ver: str, boot: str | None, facts: dict[str, dict]) -> str:
    """The PS1 object facts file for region `ver` (parse_ps1_objects reads it)."""
    doc = {"format": PS1_OBJECTS_FORMAT, "version": PS1_OBJECTS_VERSION, "region": ver, "boot": boot,
           "modules": {m: {"names": sorted(f["names"]), "objects": [[name, a, n] for name, a, n in f["objects"]]}
                       for m, f in sorted(facts.items())}}
    return json.dumps(doc, indent=1, sort_keys=True) + "\n"


# The assembly layout (module docstring): structure the link reads from asm/<ver>, no contents.
ASM_LAYOUT_FORMAT = "xenogears-pc-link-asm-layout"
ASM_LAYOUT_VERSION = 2
ASM_LAYOUT_MODULE_KEYS = {"deltas", "spans", "ends", "refs", "labels", "zero", "nonzero"}


class AsmLayoutError(ValueError):
    """An assembly layout that is not well formed (asm_layout_check)."""


def asm_layout_facts(images: dict[str, Image], labels: dict[str, dict[str, int]]) -> dict[str, dict]:
    """module -> its layout (module docstring) from load_images' images and the data label scan
    (name -> {module: address}): every module either names."""
    mods = set(images) | {m for per in labels.values() for m in per}
    out = {}
    for m in sorted(mods):
        img = images.get(m) or Image(m)
        out[m] = {"deltas": sorted(img.deltas), "spans": [list(x) for x in img.spans()], "ends": sorted(img.ends),
                  "refs": [[a, *img.refs[a]] for a in sorted(img.refs)],
                  "labels": [[n, per[m]] for n, per in labels.items() if m in per],
                  **zero_answers(img.asked)}
    return out


def zero_answers(asked: dict[tuple[int, int], bool]) -> dict[str, list[list[int]]]:
    """The layout's two answer lists from an image's questions (Image.nonzero)."""
    return {"zero": sorted([a, n] for (a, n), nz in asked.items() if not nz),
            "nonzero": sorted([a, n] for (a, n), nz in asked.items() if nz)}


def asm_layout_check(doc, ver: str, boot: str | None, modules: list[str]) -> None:
    """AsmLayoutError unless doc is region `ver`'s layout for boot file `boot` covering exactly
    `modules`, every field of the schema's type, order and range."""
    def u32(x) -> bool:
        return type(x) is int and 0 <= x <= 0xFFFFFFFF

    def ascending(xs) -> bool:
        return all(a < b for a, b in zip(xs, xs[1:]))
    if not isinstance(doc, dict) or set(doc) != FACTS_KEYS:
        raise AsmLayoutError(f"assembly layout: want keys {sorted(FACTS_KEYS)}")
    if doc["format"] != ASM_LAYOUT_FORMAT or type(doc["version"]) is not int or doc["version"] != ASM_LAYOUT_VERSION:
        raise AsmLayoutError(f"assembly layout: format {doc['format']!r} version {doc['version']!r}")
    if doc["region"] != ver or ver not in ("us", "jp") or doc["boot"] != boot:
        raise AsmLayoutError(f"assembly layout: region {doc['region']!r} boot {doc['boot']!r}, want {ver!r} {boot!r}")
    mods = doc["modules"]
    if not isinstance(mods, dict) or sorted(mods) != sorted(set(modules)) or not modules:
        raise AsmLayoutError(f"assembly layout: modules {sorted(mods) if isinstance(mods, dict) else mods!r}, "
                             f"want {sorted(set(modules))}")
    for m, f in mods.items():
        if not re.fullmatch(r"\w+", m) or not isinstance(f, dict) or set(f) != ASM_LAYOUT_MODULE_KEYS:
            raise AsmLayoutError(f"assembly layout: {m}: want keys {sorted(ASM_LAYOUT_MODULE_KEYS)}")
        deltas, spans, ends, refs, labels = (f[k] for k in ("deltas", "spans", "ends", "refs", "labels"))
        if not all(isinstance(x, list) for x in (deltas, spans, ends, refs, labels, f["zero"], f["nonzero"])):
            raise AsmLayoutError(f"assembly layout: {m}: a field is not a list")
        if (any(type(d) is not int or not -0xFFFFFFFF <= d <= 0xFFFFFFFF for d in deltas) or not ascending(deltas)
                or bool(spans) != bool(deltas)):
            raise AsmLayoutError(f"assembly layout: {m}: deltas are not ascending file offset - address values")
        if (any(not isinstance(s, list) or len(s) != 2 or not u32(s[0]) or type(s[1]) is not int
                or not s[0] < s[1] <= 0x100000000 for s in spans)
                or any(a[1] >= b[0] for a, b in zip(spans, spans[1:]))):
            raise AsmLayoutError(f"assembly layout: {m}: spans are not ascending, apart, non-empty address ranges")
        starts = [s[0] for s in spans]

        def inside(a: int) -> bool:
            i = bisect.bisect_right(starts, a) - 1
            return i >= 0 and a < spans[i][1]
        if any(type(e) is not int or not inside(e - 1) for e in ends) or not ascending(ends):
            raise AsmLayoutError(f"assembly layout: {m}: blob ends are not ascending ends of filled addresses")
        if (any(not isinstance(r, list) or len(r) != 3 or not u32(r[0]) or not inside(r[0])
                or not isinstance(r[1], str) or not PS1_SYMBOL.fullmatch(r[1])
                or type(r[2]) is not int or not -0xFFFFFFFF <= r[2] <= 0xFFFFFFFF for r in refs)
                or not ascending([r[0] for r in refs])):
            raise AsmLayoutError(f"assembly layout: {m}: refs are not ascending [slot, symbol, addend] in its spans")
        if (any(not isinstance(e, list) or len(e) != 2 or not isinstance(e[0], str)
                or not PS1_SYMBOL.fullmatch(e[0]) or not u32(e[1]) for e in labels)
                or len({e[0] for e in labels}) != len(labels)):
            raise AsmLayoutError(f"assembly layout: {m}: labels are not distinct [name, address]")
        # A question starts and ends on a filled address (Image.filled).
        for k in ("zero", "nonzero"):
            if (any(not isinstance(r, list) or len(r) != 2 or not u32(r[0]) or type(r[1]) is not int or r[1] < 1
                    or not inside(r[0]) or not inside(r[0] + r[1] - 1) for r in f[k])
                    or any(a >= b for a, b in zip(f[k], f[k][1:]))):
                raise AsmLayoutError(f"assembly layout: {m}: {k} answers are not ascending, distinct [address, "
                                     "size] ranges that start and end on filled addresses")
        # Join touching or overlapping zero ranges for the check only.
        zero_spans = []
        for a, n in f["zero"]:
            if zero_spans and a <= zero_spans[-1][1]:
                zero_spans[-1][1] = max(zero_spans[-1][1], a + n)
            else:
                zero_spans.append([a, a + n])
        for a, n in f["nonzero"]:
            i = bisect.bisect_right(zero_spans, [a, 1 << 33]) - 1
            if i >= 0 and zero_spans[i][1] >= a + n:
                raise AsmLayoutError(f"assembly layout: {m}: 0x{a:08X}+{n} is given as not zero inside "
                                     "a span covered by zero answers")


def scan_data_labels(ver: str) -> dict[str, dict[str, int]]:
    """name -> {module: address} of the data labels in asm/<ver>'s data files, then its INCLUDE_RODATA
    blobs (load_images): a label's address is its next data line's, a module keeps a name's first."""
    labels: dict[str, dict[str, int]] = {}
    blob_files = [p for p in sorted((ROOT / "asm" / ver).glob("*/nonmatchings/*/*.s"))
                  if "\ndlabel " in p.read_text(errors="replace")]  # INCLUDE_RODATA data (load_images)
    for path in sorted((ROOT / "asm" / ver).glob("*/data/*.s")) + blob_files:
        mod = path.relative_to(ROOT / "asm" / ver).parts[0]
        pending = []
        for line in path.read_text(errors="replace").splitlines():
            m = LABEL.match(line)
            if m and not m.group(1).startswith(".L"):
                pending.append(m.group(1))
                continue
            m = DATA_LINE.match(line)
            if m and pending:
                for n in pending:
                    labels.setdefault(n, {}).setdefault(mod, int(m["vram"], 16))
                pending = []
    return labels


def parse_asm_layout(path: Path) -> dict:
    """An assembly layout file as JSON, read strictly (no key twice, no NaN or Infinity);
    AsmLayoutError when it cannot be. Not yet checked (asm_layout_check)."""
    def strict(pairs):
        keys = [k for k, _ in pairs]
        if len(set(keys)) != len(keys):
            raise ValueError(f"duplicate key in {keys}")
        return dict(pairs)

    def no_constant(c):
        raise ValueError(f"{c} is not a number")
    try:
        return json.loads(Path(path).read_text(), object_pairs_hook=strict, parse_constant=no_constant)
    except (OSError, UnicodeDecodeError, ValueError) as e:
        raise AsmLayoutError(f"assembly layout {path}: not readable JSON: {e}") from None


def read_asm_labels(path: Path, ver: str, boot: str | None, images: dict[str, Image]) -> dict[str, dict[str, int]]:
    """The data labels of assembly layout file `path` (--write-asm-layout), in place of
    scan_data_labels; AsmLayoutError unless it is well formed (asm_layout_check) for region `ver`,
    boot file `boot` and exactly the modules load_images found, and its deltas, spans, blob ends and
    pointer slots are the ones those images give (a layout from another PS1 build is refused).

    Only the labels are taken: the images, and every byte the link copies, still come from the
    assembly (layout_labels gives the order they are put in)."""
    doc = parse_asm_layout(path)
    asm_layout_check(doc, ver, boot, sorted(images))
    own = asm_layout_facts(images, {})
    for m in sorted(doc["modules"]):
        for k in ("deltas", "spans", "ends", "refs"):
            if doc["modules"][m][k] != own[m][k]:
                raise AsmLayoutError(f"assembly layout: {m}: {k} are not this assembly's (another PS1 build's layout?)")
    return layout_labels(doc)


def read_asm_layout(path: Path, ver: str, boot: str | None,
                    modules: list[str]) -> tuple[dict[str, Image], dict[str, dict[str, int]]]:
    """Assembly layout file `path` in place of the data assembly (--asm-layout): each module's
    image (layout_images) and the data labels (layout_labels), asm/<ver> unread. AsmLayoutError
    unless it is well formed (asm_layout_check) for region `ver` and boot file `boot`, and every
    module it names is one this link has (`modules`). What it cannot be checked against without
    the assembly is whether the layout is the current PS1 split's: the link facts' copy
    fingerprints (--facts) stop a link whose copy lists come out otherwise."""
    doc = parse_asm_layout(path)
    named = doc.get("modules") if isinstance(doc, dict) else None
    asm_layout_check(doc, ver, boot, sorted(named) if isinstance(named, dict) and named else [])
    if set(named) - set(modules):
        raise AsmLayoutError(f"assembly layout: it names {sorted(set(named) - set(modules))}, which this link has not")
    return layout_images(doc), layout_labels(doc)


def layout_images(doc: dict) -> dict[str, Image]:
    """Each module's image from a checked assembly layout: the addresses filled, the pointer
    slots, and the zero answers Image.nonzero gives in place of the bytes."""
    out = {}
    for m, f in doc["modules"].items():
        img = Image(m, deltas=set(f["deltas"]), refs={a: (sym, add) for a, sym, add in f["refs"]}, ends=set(f["ends"]),
                    answers={**{(a, n): False for a, n in f["zero"]}, **{(a, n): True for a, n in f["nonzero"]}})
        img.mem = {a: 0 for lo, hi in f["spans"] for a in range(lo, hi)}
        out[m] = img
    return out


def layout_labels(doc: dict) -> dict[str, dict[str, int]]:
    """name -> {module: address} from a checked assembly layout. The file keeps each module's
    labels in the scan's order; the scan's order across modules is not in it, so the names are put
    in the one order every module's list keeps (ties by module, then place), and a name's modules
    in module order. What the link does with the labels depends on neither: it sorts or looks them
    up, and a layout it writes again (--write-asm-layout) lists each module's in the file's order."""
    mods = sorted(doc["modules"])
    # Each module's list is a chain; the names go in an order that keeps every chain.
    after: dict[str, set[str]] = {}
    before = {}
    rank: dict[str, tuple[int, int]] = {}
    for i, m in enumerate(mods):
        names = [n for n, _ in doc["modules"][m]["labels"]]
        for j, n in enumerate(names):
            rank.setdefault(n, (i, j))
            after.setdefault(n, set())
            before.setdefault(n, 0)
        for x, y in zip(names, names[1:]):
            if y not in after[x]:
                after[x].add(y)
                before[y] += 1
    ready = [(r, n) for n, r in rank.items() if not before[n]]
    heapq.heapify(ready)
    order = []
    while ready:
        _, n = heapq.heappop(ready)
        order.append(n)
        for y in after[n]:
            before[y] -= 1
            if not before[y]:
                heapq.heappush(ready, (rank[y], y))
    if len(order) != len(rank):
        raise AsmLayoutError("assembly layout: the modules' labels are in orders no one scan gives")
    labels: dict[str, dict[str, int]] = {n: {} for n in order}
    for m in mods:
        for n, a in doc["modules"][m]["labels"]:
            labels[n][m] = a
    return labels


def merge_asm_layouts(docs: list[dict]) -> dict:
    """One assembly layout that answers every question of several links of one region (other
    engines, other platforms), from their checked layouts. They must be one PS1 split's: the same
    region, boot file, modules, and each module's structure and labels; the answers are joined,
    and no link's may contradict another's (AsmLayoutError)."""
    first = docs[0]
    out = {k: first[k] for k in ("format", "version", "region", "boot")}
    out["modules"] = {}
    for doc in docs:
        if any(doc[k] != first[k] for k in ("format", "version", "region", "boot")) or \
                sorted(doc["modules"]) != sorted(first["modules"]):
            raise AsmLayoutError("assembly layout: the layouts are not one region's, one PS1 split's")
    for m, f in first["modules"].items():
        for doc in docs:
            for k in ("deltas", "spans", "ends", "refs", "labels"):
                if doc["modules"][m][k] != f[k]:
                    raise AsmLayoutError(f"assembly layout: {m}: {k} differ between the layouts (another PS1 split?)")
        out["modules"][m] = {**f, **{k: sorted({tuple(r) for doc in docs for r in doc["modules"][m][k]})
                                    for k in ("zero", "nonzero")}}
        for k in ("zero", "nonzero"):
            out["modules"][m][k] = [list(r) for r in out["modules"][m][k]]
    asm_layout_check(out, first["region"], first["boot"], sorted(first["modules"]))
    return out


def asm_layout_json(ver: str, boot: str | None, facts: dict[str, dict], modules: list[str]) -> str:
    """The assembly layout file for region `ver`, checked (asm_layout_check) before it is returned."""
    doc = {"format": ASM_LAYOUT_FORMAT, "version": ASM_LAYOUT_VERSION, "region": ver, "boot": boot,
           "modules": {m: facts[m] for m in sorted(facts)}}
    asm_layout_check(doc, ver, boot, modules)
    return json.dumps(doc, separators=(",", ":"), sort_keys=True) + "\n"


def copy_list(owner: str, copies: list[tuple[str, int, int, int, bool]], img: Image | None, info: dict | None,
              source: DiscFacts | MetadataFacts) -> tuple[list[str], list[str], dict, dict]:
    """A module's copy list from its copies (object, offset, PS1 address, size, disc-specific) and
    the link facts `source` gives: the list's initialiser lines, report.txt notes, its
    portModuleData entry and the facts used."""
    runs = []
    if copies:
        if len(img.deltas) != 1:
            raise SystemExit(f"pc_link: {owner}'s data is not one contiguous image ({len(img.deltas)} offsets)")
        delta = next(iter(img.deltas))
        runs = [(obj, off, a, a + delta, n, own) for obj, off, a, n, own in copies]
    facts = source.module(owner, info, runs, img)
    differs = set(facts["differs"])
    items, notes = [], []
    for i, (obj, off, a, rom, n, own) in enumerate(runs):
        if rom + n > facts["size"]:
            raise SystemExit(f"pc_link: {owner} {obj}+0x{off:X}: 0x{n:X} bytes at 0x{rom:X} run past "
                             f"{info['path'].name}")
        if i in differs:
            notes.append(f"{owner} {obj}+0x{off:X}: the disc's bytes differ from the data assembly's "
                         f"(the disc's are used)")
        ref = f"(char*){obj} + {off}" if off else f"(char*){obj}"
        items.append(f"    {{{ref}, 0x{rom:X}, 0x{n:X}{' | 0x80000000u' if own else ''}}},")
    entry = {"count": len(copies), "hash": facts["hash"], "size": facts["size"], **(info or {})}
    return items, notes, entry, facts


def module_of(obj: str) -> str:
    m = re.search(r"game_(\w+)\.dir", obj)
    if not m:
        raise ValueError(obj)
    return m.group(1)


def export_platform_symbols(exports: dict[str, set[str]], names: set[str],
                            defined: dict[str, set[str]], generated: dict[str, set[str]]) -> None:
    """Platform consumers see a module's generated data and its compiled C alike."""
    for name in sorted(names):
        owners = {mod for mod in exports if name in defined.get(mod, set()) or
                  name in generated.get(mod, set())}
        if len(owners) > 1:
            raise ValueError(f"platform references ambiguous game symbol {name}: {', '.join(sorted(owners))}")
        if owners:
            exports[next(iter(owners))].add(name)


# The module table's struct: port/src/system/portmodules.h, which the platform's readers of the table include
# too (savestate.c, stateportable.c, memory.c, extras/sandbox.c). The platform is compiled before this link
# runs (it reads the platform's objects), so the header is a committed one, not written here.
PORT_MODULES_HEADER = ROOT / "port" / "src" / "system" / "portmodules.h"


def module_bounds(overlays, darwin, header, retail=None):
    """gen/modules.c's module table (and the macOS module check's, port/src/system/test/macos_modules). header:
    the path the file includes portmodules.h by (relative to the generated file's folder, or absolute). retail:
    module_retail's (the macOS check has no addresses)."""
    out_modules = ["/* Generated by tools/pc_link.py; do not edit. */", "",
                   "/* Each module's data and BSS, renamed to sections xgdata_<module> / xgbss_<module>",
                   " * by the per-module link, so the linker provides their bounds. */",
                   "#include <stddef.h>", ""]
    for m in overlays:
        for kind in ("data", "bss"):
            for prefix in ("start", "stop"):
                attr = pc_macho.bounds(m, kind, prefix == "stop") if darwin else "__attribute__((weak))"
                out_modules.append(f"extern char __{prefix}_xg{kind}_{m}[] {attr};")
    out_modules += ["", f'#include "{header}" /* PortModule */', ""]
    out_modules.append(f"PortModule portModules[{len(overlays)}] = {{")
    for m in overlays:
        # by the fields' names: a field renamed in the header and not here stops the build
        start, data, end = (retail or {}).get(m, (0, 0, 0))
        out_modules.append(f'    {{.name = "{m}", .dataStart = __start_xgdata_{m}, .dataEnd = __stop_xgdata_{m}, '
                           f'.bssStart = __start_xgbss_{m}, .bssEnd = __stop_xgbss_{m},\n     '
                           f'.retailStart = 0x{start:08X}u, .retailData = 0x{data:08X}u, .retailEnd = 0x{end:08X}u}},')
    out_modules += ["};", f"const int portModuleCount = {len(overlays)};", ""]
    return out_modules


def link() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("outdir", type=Path)
    ap.add_argument("objects", nargs="+")
    ap.add_argument("--ver", default="us", choices=["us", "jp"])
    ap.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    ap.add_argument("--darwin", action="store_true", help="emit Mach-O data sections, aliases and linker bounds")
    ap.add_argument("--export", action="append", default=[], help="a game symbol the port references")
    ap.add_argument("--game-root", type=Path, default=ROOT,
                    help="the tree whose src/ the objects came from and whose include/ the probes use: "
                         "the repository (the Original engine) or engine/ (the Enhanced engine's fork, "
                         "tools/fork_engine.py)")
    layer = ap.add_mutually_exclusive_group()
    layer.add_argument("--platform", nargs="*", default=[],
                       help="the platform layer's objects: what they define is not stubbed, what they use is exported")
    layer.add_argument("--platform-names", type=Path, help="take their names from this file (platform-names) instead")
    ap.add_argument("--facts", type=Path,
                    help="take the link facts from this file (--write-facts) instead of disc/<ver>/")
    ap.add_argument("--write-facts", type=Path, help="write the link facts used to this file")
    ps1 = ap.add_mutually_exclusive_group()
    ps1.add_argument("--ps1-objects", type=Path,
                     help="take the PS1 object facts from this file (--write-ps1-objects) instead of build/<ver>/*.elf")
    ps1.add_argument("--write-ps1-objects", type=Path,
                     help="write the PS1 object facts, read from every linked module's build/<ver>/<module>.elf, to this file")
    ap.add_argument("--write-asm-layout", type=Path,
                    help="write the layout read from asm/<ver> (no contents) to this file, when the link succeeds")
    asm = ap.add_mutually_exclusive_group()
    asm.add_argument("--asm-labels", type=Path,
                     help="take the data labels from this assembly layout file (--write-asm-layout) instead of "
                          "scanning asm/<ver> for them; the images still come from the assembly")
    asm.add_argument("--asm-layout", type=Path,
                     help="take the data assembly's layout and zero answers from this file (--write-asm-layout) "
                          "instead of asm/<ver>, which is then not read; needs --facts")
    args = ap.parse_args()
    if args.asm_layout and not args.facts:
        ap.error("--asm-layout needs --facts: without the assembly the link takes nothing from the disc, "
                 "the extracted images or the PS1 build")
    GAME_FLAGS[GAME_FLAGS.index("-Iinclude")] = f"-I{args.game_root / 'include'}"

    syms_all: dict[str, dict[str, tuple[int, bool]]] = {}
    for f in sorted((ROOT / "config" / args.ver / "symbols").glob("*.txt")):
        for line in f.read_text().splitlines():
            m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)", line)
            if m:
                syms_all.setdefault(m.group(1), {})[f.stem] = (int(m.group(2), 16), "type:func" in m.group(3))
    try:
        if args.asm_layout:
            images, labels_all = read_asm_layout(args.asm_layout, args.ver, boot_name(disc_files(args.ver)),
                                                 sorted({module_of(o) for o in args.objects}))
        else:
            images, _ = load_images(args.ver)
            labels_all = (read_asm_labels(args.asm_labels, args.ver, boot_name(disc_files(args.ver)), images)
                          if args.asm_labels else scan_data_labels(args.ver))
    except AsmLayoutError as e:
        raise SystemExit(f"pc_link: {e}") from None
    # Taken before the link uses the images; checked and written only once it has succeeded.
    asm_layout = asm_layout_facts(images, labels_all) if args.write_asm_layout else None
    asm_modules = sorted(set(images) | {m for per in labels_all.values() for m in per})
    sdk = sdk_functions(args.game_root)
    hand = set(re.findall(r"\b([A-Za-z_]\w+)\b", " ".join(
        l.split("names:", 1)[1] for l in (ROOT / "config/handwritten.yaml").read_text().splitlines() if "names:" in l)))

    by_module: dict[str, list[str]] = {}
    for o in args.objects:
        by_module.setdefault(module_of(o), []).append(o)
    modules = sorted(by_module, key=lambda m: (m != "main", m))
    files = disc_files(args.ver)
    try:
        source = (MetadataFacts(load_facts(args.facts, args.ver, boot_name(files), modules)) if args.facts
                  else DiscFacts())
    except FactsError as e:
        raise SystemExit(f"pc_link: {e}") from None
    try:
        ps1_objects = load_ps1_objects(args.ps1_objects, args.ver, boot_name(files), modules) if args.ps1_objects else None
        ps1_elf_read = read_ps1_objects(args.ver, modules) if args.write_ps1_objects else None
    except Ps1ObjectsError as e:
        raise SystemExit(f"pc_link: {e}") from None
    facts_used: dict[str, dict] = {}
    defined: dict[str, set[str]] = {}
    undefined: dict[str, dict[str, list[str]]] = {}
    common: dict[str, set[str]] = {}
    data_objects: dict[str, DataObjects] = {}
    references: dict[str, dict[str, list[str]]] = {}
    for mod in modules:
        defined[mod], undefined[mod], common[mod], data_objects[mod], references[mod] = nm(by_module[mod])
    definers: dict[str, set[str]] = {}
    for mod in modules:
        for n in defined[mod]:
            definers.setdefault(n, set()).add(mod)
    if args.platform_names:
        platform_defined, platform_undefined = read_platform_names(args.platform_names)
    else:
        platform_defined, platform_undefined = nm(args.platform, platform=True)[:2] if args.platform else (set(), set())

    def is_function(name: str) -> bool:
        info = syms_all.get(name)
        if info:
            return any(isf for _, isf in info.values())
        return name.startswith("func_") or name in sdk or name in hand or not (name in labels_all or name.startswith("D_"))

    known_addrs: dict[str, list[int]] = {}
    for name, per in labels_all.items():
        for mod, a in per.items():
            known_addrs.setdefault(mod, []).append(a)
    for name, per in syms_all.items():
        for mod, (a, isf) in per.items():
            if not isf:
                known_addrs.setdefault(mod, []).append(a)
    # The end of each module's data bounds its last label (a table at the end of .data had no
    # extent, so it got 16 zero bytes instead of its retail contents).
    for mod, img in images.items():
        if img.mem:
            known_addrs.setdefault(mod, []).append(max(img.mem) + 1)
    # So does the end of its BSS: main's last BSS table (D_8006FAC8, LIBSPU's malloc table) ran
    # on over the overlay area to the next name main uses, 0x800C3664 (~340 KB).
    bss_bounds = module_bss(args.ver)
    bss_ends = {mod: end for mod, (_, end) in bss_bounds.items()}
    for mod, end in bss_ends.items():
        known_addrs.setdefault(mod, []).append(end)

    init_section = "__DATA,__data" if args.darwin else ".data"
    label_prefix = "_" if args.darwin else ""

    def in_data(mod: str, a: int | None) -> str:
        """The section attribute for zero storage that is data on the PS1 (below the BSS of a
        module with known bounds: main). Zero storage goes to .bss on the PC, but main's soft
        reset clears its BSS only, as the PS1's startKernel does."""
        lo = bss_bounds.get(mod, (None, None))[0]
        return f', section("{init_section}")' if lo is not None and a is not None and 0 <= a < lo else ""
    for mod in known_addrs:
        known_addrs[mod] = sorted(set(known_addrs[mod]))

    extents = module_images(args.ver)
    overlay_base = min(lo for m, (lo, _) in extents.items() if m != "main")

    referencers: dict[str, set[str]] = {}
    for mod in modules:
        for n in undefined[mod]:
            referencers.setdefault(n, set()).add(mod)

    def bss_owner(name: str, a: int, user: str) -> str | None:
        """The module whose BSS holds `name` at `a`, outside `user`'s image.

        BSS has no data labels. An overlay's BSS follows its image, and main and the
        overlays it loads name or use it too (battle's sub-overlays name battle's BSS):
        the owner is the module naming or using the name there whose image starts
        highest at or below the address, when that module is unique (or is the user)."""
        cands = {m for m, (ma, f) in syms_all.get(name, {}).items() if ma == a and not f}
        cands = [m for m in cands | referencers.get(name, set()) if m in extents and extents[m][0] <= a]
        if not cands:
            return None
        top = max(extents[m][0] for m in cands)
        best = [m for m in cands if extents[m][0] == top]
        return user if user in best else best[0] if len(best) == 1 else None

    def owner_by_name(name: str, user: str) -> tuple[str, int | None]:
        """(owning module, PS1 address) of a data symbol referenced by module `user`, as the names
        tell it: the address is the one `user` (or main, or the one module naming it) gives the
        name; the owner, what owner_at cannot decide by address alone."""
        for pick in (user, "main"):
            if pick in labels_all.get(name, {}):
                return pick, labels_all[name][pick]
            if pick in syms_all.get(name, {}) and not syms_all[name][pick][1]:
                a = syms_all[name][pick][0]
                holders = [m for m, la in labels_all.get(name, {}).items() if la == a]
                lo, hi = extents.get(pick, (0, 0))
                if pick != "main":
                    # An overlay's symbol file also names addresses it only refers to (JP's are
                    # generated from US by tools/share_symbols.py): main's below the overlays, or
                    # the one other module whose image labels the name there.
                    if extents["main"][0] <= a < overlay_base:
                        return "main", a
                    if not lo <= a < hi and len(holders) == 1:
                        return holders[0], a
                # Unlabelled (BSS) past the module's image: the overlay whose BSS it is.
                if not lo <= a < hi and not holders and a >= overlay_base:
                    host = bss_owner(name, a, pick)
                    if host is not None:
                        return host, a
                return pick, a
        others = sorted(set(labels_all.get(name, {})) | {m for m, (a, f) in syms_all.get(name, {}).items() if not f})
        if len(others) == 1:
            o = others[0]
            a = labels_all.get(name, {}).get(o, syms_all.get(name, {}).get(o, (None, False))[0])
            lo, hi = extents.get(o, (0, 0))
            if name not in labels_all and a is not None and not lo <= a < hi and a >= overlay_base:
                o = bss_owner(name, a, user) or o
            return o, a
        m = re.fullmatch(r"D_([0-9A-F]{8})", name)
        a = int(m.group(1), 16) if m else None
        # Several modules name it: the one address they agree on is its address (JP's symbol files
        # give US names their JP addresses: a D_ name's own digits are the US address there).
        agreed = {labels_all.get(name, {}).get(o, syms_all.get(name, {}).get(o, (None, False))[0]) for o in others}
        if len(others) > 1 and len(agreed) == 1 and None not in agreed:
            a = agreed.pop()
        if a is not None and a < overlay_base and user != "main":
            return "main", a
        lo, hi = extents.get(user, (0, 0))
        if a is not None and not lo <= a < hi and a >= overlay_base:
            host = bss_owner(name, a, user)
            if host is not None:
                return host, a
        return user, a

    exports: dict[str, set[str]] = {m: set() for m in modules}
    exports["main"] |= set(args.export)
    funcs: set[str] = set()
    func_users: dict[str, set[str]] = {}  # stubs.txt: who references each function no module may define
    libc: set[str] = set()
    # What each module's C references: data another module's C defines (exported by name, the
    # PS1 addresses checked below), its own tentative definitions, and data the link generates.
    c_defined: list[tuple[str, str, str]] = []  # (user, name, defining module)
    data_refs: list[tuple[str, str, list[str], bool]] = []  # (user, name, objects, tentative)
    for mod in modules:
        for name, objs in undefined[mod].items():
            if re.match(r"port[A-Z]|_GLOBAL_|__", name) or name in platform_defined:
                continue  # the platform layer's own entry points and definitions, and the toolchain's
            others = definers.get(name, set()) - {mod}
            if name not in common[mod] and len(others) == 1:
                c_defined.append((mod, name, next(iter(others))))
                exports[next(iter(others))].add(name)
                continue
            if name not in common[mod] and len(others) > 1:
                print(f"warning: {mod} references {name}, defined in {sorted(others)}", file=sys.stderr)
                continue
            if name in common[mod]:
                data_refs.append((mod, name, objs, True))
            elif name in HOST_LIBC:
                libc.add(name)
            elif is_function(name):
                funcs.add(name)
                func_users.setdefault(name, set()).add(mod)
            else:
                data_refs.append((mod, name, objs, False))

    probe_input: dict[str, list[str]] = {}
    for _, name, objs, _ in data_refs:
        probe_input.setdefault(name, []).extend(objs)
    # And the data a C file defines that others use: how they declare it (an array of 16 bytes
    # or more at an address the x86-64 ABI does not promise is a hazard, below).
    c_data_refs: list[tuple[str, str, list[str]]] = []  # (defining module, name, referencing objects)
    for mod in modules:
        for name, objs in references[mod].items():
            definer = mod if name in data_objects[mod] else None
            if definer is None and name not in defined[mod]:
                others = [m for m in modules if name in data_objects[m]]
                definer = others[0] if len(others) == 1 and name in exports[others[0]] else None
            if definer is not None:
                c_data_refs.append((definer, name, objs))
                probe_input.setdefault(name, []).extend(objs)
    try:
        sizes = probe_sizes(probe_input, args.ver, args.cc)
    except ProbeError as e:
        raise SystemExit(f"pc_link: {e}") from None

    # Owners by address. On the PS1 a module reaches another loaded module's data by address;
    # names only say where. Every reference's address comes from the names (owner_by_name);
    # its owner, from that address: two names for one address are one object, and the same
    # name in modules that are never loaded together stays two.
    uses: dict[str, list[tuple[int, int]]] = {}  # module -> PS1 ranges it names or uses
    for mod, name, _, _ in data_refs:
        a = owner_by_name(name, mod)[1]
        if a is not None:
            uses.setdefault(mod, []).append((a, a + max(sizes.get(name, {}).get("ps1") or 1, 1)))
    for name, per in labels_all.items():
        for mod, a in per.items():
            uses.setdefault(mod, []).append((a, a + 1))
    for name, per in syms_all.items():
        for mod, (a, isf) in per.items():
            if not isf:
                uses.setdefault(mod, []).append((a, a + 1))
    use_index: dict[str, tuple[list[int], list[int]]] = {}  # module -> range starts, running max of ends
    for mod, ranges in uses.items():
        ranges.sort()
        ends, top = [], 0
        for _, e in ranges:
            top = max(top, e)
            ends.append(top)
        use_index[mod] = ([s for s, _ in ranges], ends)

    def uses_address(mod: str, a: int) -> bool:
        starts, ends = use_index.get(mod, ([], []))
        i = bisect.bisect_right(starts, a) - 1
        return i >= 0 and ends[i] > a

    def owner_at(a: int, user: str) -> str | None:
        """The module whose storage PS1 address `a` is when `user` uses it, or None when the
        address cannot tell: `user`'s own image; main's (data and BSS below the overlays); the
        image of the one module loaded beside `user` that holds it; else the BSS of the module
        loaded beside `user` that starts highest at or below it, among those that use it
        (an overlay's BSS has no recorded bounds: battle's sub-modules use battle's)."""
        lo, hi = extents.get(user, (0, 0))
        if lo <= a < hi:
            return user
        if extents["main"][0] <= a < overlay_base:
            return "main"
        if a < overlay_base:
            return None  # the kernel's RAM or the scratchpad: no module's
        beside = [m for m in extents if m != "main" and extents[m][0] <= a and coresident(user, m, extents)]
        holding = [m for m in beside if a < extents[m][1]]
        if holding:
            return holding[0] if len(holding) == 1 else None
        users = [m for m in beside + ["main"] if uses_address(m, a)]
        if not users:
            return None
        top = max(extents[m][0] for m in users)
        best = [m for m in users if extents[m][0] == top]
        return best[0] if len(best) == 1 else None

    def owner_of(name: str, user: str) -> tuple[str, int | None]:
        """(owning module, PS1 address) of a data symbol referenced by module `user`."""
        owner, a = owner_by_name(name, user)
        if a is not None:
            owner = owner_at(a, user) or owner
        return owner, a

    needed: dict[tuple[str, str], list[str]] = {}  # (owner, name) -> referencing objects
    addr_of: dict[tuple[str, str], int | None] = {}
    for mod, name, objs, tentative in data_refs:
        if tentative:
            key = (mod, name)
            needed.setdefault(key, []).extend(objs)
            addr_of[key] = owner_of(name, mod)[1]
            continue
        owner, a = owner_of(name, mod)
        key = (owner, name)
        known = addr_of.get(key)
        if known is not None and a is not None and known != a:
            raise SystemExit(f"pc_link: {owner} {name} is at 0x{known:08X} for one module and "
                             f"0x{a:08X} for {mod}: one name for two addresses")
        if known is None:
            addr_of[key] = a
        needed.setdefault(key, []).extend(objs)
        if owner != mod:
            exports[owner].add(name)
    # Data another module's C defines is linked by name: the name must be at the address the
    # referencing module gives it.
    for mod, name, definer in c_defined:
        a, d = owner_by_name(name, mod)[1], owner_by_name(name, definer)[1]
        if a is not None and d is not None and a != d:
            raise SystemExit(f"pc_link: {mod} names 0x{a:08X} {name}, but {definer}'s C defines {name} "
                             f"at 0x{d:08X}: one name for two addresses")

    def label_extent(mod: str, addr: int) -> int | None:
        """The bytes from `addr` to the next address `mod` names (a data label, a symbol file's
        name, the end of its data or of its BSS)."""
        lst = known_addrs.get(mod)
        if lst:
            i = bisect.bisect_right(lst, addr)
            if i < len(lst):
                return lst[i] - addr
        return None

    def ps1_extent(name: str, mod: str, addr: int) -> int | None:
        s = sizes.get(name, {})
        if s.get("ps1"):
            return s["ps1"]
        if addr == bss_ends.get(mod):
            return END_MARKER  # the end of the module's BSS (main's D_8006FAF0: the heap start)
        return label_extent(mod, addr)

    generated_by: dict[str, str] = {}
    for gowner, gname in needed:
        generated_by.setdefault(gname, gowner)
    unconverted: list[str] = []
    numeric_refs: list[str] = []
    report = {k: 0 for k in ("bytes", "zero", "pointers", "relaid", "alias", "grown", "pointed-at", "common-init",
                             "unconverted", "no-size", "copies", "copied bytes")}
    module_data: dict[str, dict] = {}
    # Addresses some name there stands for (used by C, named in a symbol file, or pointed at by data),
    # with each module's data end: the extent of data that only other data points at.
    named = {n for _, n in needed} | set(syms_all)
    meaningful: dict[str, list[int]] = {}
    for mod, img in images.items():
        targets = {sym for sym, _ in img.refs.values()}
        addrs = {a for n, per in labels_all.items() if mod in per and (n in named or n in targets) for a in [per[mod]]}
        addrs |= {a for n, per in syms_all.items() for m, (a, f) in per.items() if m == mod and not f}
        if img.mem:
            addrs.add(max(img.mem) + 1)
        addrs |= img.ends
        meaningful[mod] = sorted(addrs)
    out_by_module: dict[str, list[str]] = {}
    generated_symbols: dict[str, set[str]] = {}
    # Every PC object that stands for PS1 memory: (module, name, address, PS1 extent, why it may
    # overlap another: '' when it must not).
    storage: list[tuple[str, str, int, int, str]] = []
    # Objects of their declared size whose label runs on: (module, name, address, size, label extent).
    shorter: list[tuple[str, str, int, int, int]] = []
    alias_offsets: dict[tuple[str, str], int] = {}  # (module, alias) -> its offset in its container
    for owner in modules:
        keys = sorted(k for k in needed if k[0] == owner)
        generated_symbols[owner] = {name for _, name in keys}
        lines = [f"/* Generated by tools/pc_link.py for {owner}; do not edit. The retail bytes are not here: "
                 "xgDataCopies_{owner} fills them from the player's disc at startup. */", ""]
        externs: set[str] = set()
        copies: list[tuple[str, int, int, int, bool]] = []  # (object, offset, PS1 address, size, disc-specific)
        ranges = DISC_RANGES.get(owner, [])

        def add_copies(obj: str, pairs: list[tuple[int, int | None]]) -> None:
            for off, a, n in copy_runs(pairs, img, ranges):
                copies.append((obj, off, a, n, any(lo <= a < hi for lo, hi in ranges)))
        aliases: list[str] = []
        emitted: set[str] = set()
        aliased: set[str] = set()
        pointer_arrays: set[str] = set()
        relaid: set[str] = set()
        placed: dict[str, tuple[int, int, bool]] = {}
        img = images.get(owner)
        entries = []
        for _, name in keys:
            addr = addr_of[(owner, name)]
            s = sizes.get(name, {})
            pc = s.get("pc")
            q = ps1_extent(name, owner, addr) if addr is not None else None
            if pc is None and q and s.get("ps1_elem") and s.get("pc_elem"):
                pc = (q // s["ps1_elem"]) * s["pc_elem"]  # incomplete array: the PS1 element count
            entries.append((addr if addr is not None else -1, -(q or 0), name, q, pc))
        entries.sort()
        # A name inside another one can run past that one's end (a spurious label cut it short,
        # as D_8005A3A0 was cut before g_spuVolumes ended): grow the outermost object over every
        # name that starts inside it, so they all alias one object and none is cut. Only an object
        # whose PC layout is the PS1 one grows: its PC bytes are the PS1 bytes.
        reach: dict[str, int] = {}
        starts = sorted({e[0] for e in entries if e[0] >= 0})
        lead = None  # (name, start, end, same layout)
        for addr, _, name, q, pc in entries:
            if addr < 0:
                continue
            end = addr + (q or pc or 0)
            if lead is not None and lead[1] <= addr < lead[2]:
                if end > lead[2] and lead[3]:
                    lead = (lead[0], lead[1], end, True)
                    reach[lead[0]] = end - lead[1]
            else:
                lead = (name, addr, end, bool(q) and (pc is None or pc == q))
        for addr, _, name, q, pc in entries:
            is_common = name in common[owner]
            if name in reach:
                grown = reach[name]
                numeric_refs.append(f"{owner} {name}: grown from 0x{q:X} to 0x{grown:X} bytes over the names inside it")
                pc, q = (grown if pc is None or pc == q else pc), grown
                report["grown"] += 1
            host = None
            if addr >= 0:
                for hname, (haddr, hext, same) in placed.items():
                    if haddr <= addr < haddr + hext:
                        host = (hname, haddr, same)
                        break
            if host is not None:
                hname, haddr, same = host
                if same or addr == haddr:  # another name for its start is the same object
                    aliases.append(f'__asm__(".globl {label_prefix}{name}\\n.set {label_prefix}{name}, {label_prefix}{hname} + {addr - haddr}");')
                    alias_offsets[(owner, name)] = addr - haddr  # in a container aligned to 16
                    aliased.add(name)
                    report["alias"] += 1
                    nxt = next((a for a in starts if a > addr), None)
                    if pc and q and pc > q and nxt is not None and addr + pc > nxt:
                        unconverted.append(f"{owner} {name}: inside {hname}+0x{addr - haddr:X}, but its PC type "
                                           f"(0x{pc:X} bytes, PS1 0x{q:X}) runs into the next name, 0x{nxt - addr:X} "
                                           f"bytes on: the two overlap on the PC")
                    continue
                unconverted.append(f"{owner} {name}: inside {hname}+0x{addr - haddr:X}, whose PC layout differs; "
                                   f"given its own storage, so it does not alias the container on the PC")
                known = "inside a container whose PC layout differs (unconverted.txt)"
            else:
                known = ""
            if addr >= 0 and q and q == sizes.get(name, {}).get("ps1") and (ext := label_extent(owner, addr)) and ext > q:
                shorter.append((owner, name, addr, q, ext))
            size_pc = pc if pc else q
            if not size_pc:
                size_pc = 16
                report["no-size"] += 1
                unconverted.append(f"{owner} {name}: no size known; 16 bytes")
            decl = f"__attribute__((aligned(16){in_data(owner, addr)})) unsigned char {name}[{size_pc}]"
            have = img is not None and q and addr >= 0
            refs = img.refs_in(addr, q) if have else []
            zero = not refs and not (have and img.nonzero(addr, q))
            same = bool(q) and size_pc == q
            if same and refs:
                numeric_refs.append(f"{owner} {name}: {len(refs)} symbolised word(s) kept as numbers "
                                    f"({', '.join(s for _, s, _ in refs[:4])})")
            if is_common and zero:
                pass  # the tentative definition gives it zero storage
            elif zero or not have:
                lines.append(f"{decl};")
                report["zero"] += 1
            elif same:
                # Zero storage in .data (an overlay's reset and main's soft reset keep it as data),
                # filled from the disc.
                lines.append(f"__attribute__((aligned(16), section(\"{init_section}\"))) unsigned char {name}[{size_pc}];")
                add_copies(name, [(i, addr + i) for i in range(q)])
                report["common-init" if is_common else "bytes"] += 1
            elif q % 4 == 0 and size_pc == 2 * q and all(
                    (a in img.refs) or not img.nonzero(a, 4) for a in range(addr, addr + q, 4)):
                items = []
                for a in range(addr, addr + q, 4):
                    if a in img.refs:
                        sym, add = img.refs[a]
                        externs.add(sym)
                        items.append(f"    (void*)((char*){sym} + {add})," if add else f"    (void*){sym},")
                    else:
                        items.append("    0,")
                lines.append(f"__attribute__((aligned(16))) void* {name}[{q // 4}] = {{\n" + "\n".join(items) + "\n};")
                pointer_arrays.add(name)
                report["pointers"] += 1
            elif refs and (words := relayout(img, addr, q, size_pc, sizes.get(name, {}),
                                             sources := [])) is not None:
                items = []
                for w in words:
                    if isinstance(w, tuple):
                        externs.add(w[0])
                        items.append(f"    (unsigned long long)((char*){w[0]} + {w[1]})," if w[1] else
                                     f"    (unsigned long long){w[0]},")
                    else:
                        items.append("    0ull,")  # its bytes come from the disc
                add_copies(name, list(enumerate(sources)))
                lines.append(f"__attribute__((aligned(16))) unsigned long long {name}[{len(words)}] = {{\n"
                             + "\n".join(items) + "\n};")  # it holds a pointer: .data
                pointer_arrays.add(name)  # declared ahead as an array of 8-byte words
                relaid.add(name)
                report["relaid"] += 1
            else:
                lines.append(f"{decl};")
                why = f"PC size {size_pc}, PS1 size {q}" + (f", {len(refs)} pointer slot(s)" if refs else "")
                unconverted.append(f"{owner} {name} (0x{addr:08X}): {why}")
                report["unconverted"] += 1
            if not (is_common and zero):
                emitted.add(name)
            if addr >= 0:
                placed[name] = (addr, q or size_pc, same or (zero and size_pc == q))
                # The end of main's BSS (the heap start) marks an address; it holds nothing there.
                storage.append((owner, name, addr, 0 if addr == bss_ends.get(owner) else q or 1, known))
        # Declarations first, then the data only other data points at (it may point on).
        decl_lines: list[str] = []
        def_lines: list[str] = []
        pending = sorted(externs)
        seen: set[str] = set()
        while pending:
            sym = pending.pop(0)
            if sym in seen:
                continue
            seen.add(sym)
            if sym in emitted:
                kind = "unsigned long long" if sym in relaid else "void*" if sym in pointer_arrays else "unsigned char"
                decl_lines.append(f"extern {kind} {sym}[];")
                continue
            owners = definers.get(sym, set())
            if owner in owners or sym in aliased:
                decl_lines.append(f"extern unsigned char {sym}[];")
            elif not owners and generated_by.get(sym, owner) != owner:
                # Another module's generated data (main's gameState), by name: the address this
                # module's data means must be that object's.
                a, k = owner_by_name(sym, owner)[1], generated_by[sym]
                if a is not None and (a != addr_of[(k, sym)] or owner_at(a, owner) not in (None, k)):
                    raise SystemExit(f"pc_link: {owner}'s data points at {sym} (0x{a:08X}), but {k}'s {sym} "
                                     f"is at 0x{addr_of[(k, sym)]:08X}, or the address is not {k}'s")
                exports[k].add(sym)
                decl_lines.append(f"extern unsigned char {sym}[];")
            elif len(owners) == 1:
                a, d = owner_by_name(sym, owner)[1], owner_by_name(sym, next(iter(owners)))[1]
                if a is not None and d is not None and a != d:
                    raise SystemExit(f"pc_link: {owner}'s data points at {sym} (0x{a:08X}), but "
                                     f"{next(iter(owners))}'s C defines {sym} at 0x{d:08X}")
                exports[next(iter(owners))].add(sym)
                decl_lines.append(f"extern unsigned char {sym}[];")
            elif is_function(sym):
                funcs.add(sym)
                func_users.setdefault(sym, set()).add(f"{owner}-data")
                decl_lines.append(f"extern unsigned char {sym}[];")
            else:
                # Data that only other data points at (an animation table's frames, a task list...):
                # its retail bytes up to the next name anything uses; a table of pointers (and
                # zeros) becomes a pointer array, and what it points at is emitted the same way.
                pa = labels_all.get(sym, {}).get(owner)
                ext = None
                if pa is not None and img is not None:
                    lst = meaningful.get(owner, [])
                    i = bisect.bisect_right(lst, pa)
                    ext = lst[i] - pa if i < len(lst) else None
                refs = img.refs_in(pa, ext) if ext else []
                if pa is not None:
                    storage.append((owner, sym, pa, ext or 1, ""))
                if ext and not refs:
                    generated_symbols[owner].add(sym)
                    decl_lines.append(f"extern unsigned char {sym}[];")
                    if img.nonzero(pa, ext):  # .data, as an initialiser that is not all zero puts it
                        def_lines.append(f"__attribute__((aligned(16), section(\"{init_section}\"))) unsigned char {sym}[{ext}];"
                                         " /* pointed at only */")
                        add_copies(sym, [(i, pa + i) for i in range(ext)])
                    else:
                        def_lines.append(f"__attribute__((aligned(16))) unsigned char {sym}[{ext}] = {{0}}; "
                                         "/* pointed at only */")
                    report["pointed-at"] += 1
                elif ext and pa % 4 == 0 and ext % 4 == 0 and all(
                        (a in img.refs) or not img.nonzero(a, 4) for a in range(pa, pa + ext, 4)):
                    generated_symbols[owner].add(sym)
                    items = []
                    for a in range(pa, pa + ext, 4):
                        if a in img.refs:
                            t, add = img.refs[a]
                            pending.append(t)
                            items.append(f"    (void*)((char*){t} + {add})," if add else f"    (void*){t},")
                        else:
                            items.append("    0,")
                    decl_lines.append(f"extern void* {sym}[];")
                    def_lines.append(f"__attribute__((aligned(16))) void* {sym}[{ext // 4}] = {{\n" + "\n".join(items)
                                     + "\n}; /* pointed at only */")
                    report["pointed-at"] += 1
                else:
                    generated_symbols[owner].add(sym)
                    decl_lines.append(f"extern unsigned char {sym}[];")
                    def_lines.append(f"__attribute__((aligned(16){in_data(owner, pa)})) unsigned char {sym}[16];"
                                     " /* pointed at only */")
                    unconverted.append(f"{owner} {sym}: only pointed at from data; 16 bytes of storage")
        extern_lines = decl_lines + def_lines
        lines[2:2] = extern_lines + [""]
        lines += ["", *aliases, ""]
        # The copy list: where each object's retail bytes are in the module's file.
        info = files.get(owner)
        if copies and info is None:
            raise SystemExit(f"pc_link: {owner} has data but no file in config/{args.ver}/disc.yaml")
        try:
            items, notes, module_data[owner], facts_used[owner] = copy_list(owner, copies, img, info, source)
        except FactsError as e:
            raise SystemExit(f"pc_link: {e}") from None
        numeric_refs += notes
        if copies:
            report["copies"] += len(copies)
            report["copied bytes"] += sum(c[3] for c in copies)
        lines += ["/* (object + offset, offset in the module's file, size; 0x80000000: each disc has its own) */",
                  "typedef struct { void* dst; unsigned int src; unsigned int size; } XgDataCopy;",
                  f"const XgDataCopy xgDataCopies_{owner}[] = {{", *items, "    {0, 0, 0},", "};", ""]
        exports[owner].add(f"xgDataCopies_{owner}")
        out_by_module[owner] = lines

    # One PS1 address, one PC object: the game C's own data (where the PS1 build put it) and what
    # this link generated must not overlap in modules that can be loaded together.
    try:
        if ps1_elf_read is not None:  # the file written is read back as --ps1-objects reads it, and used so
            ps1_objects_text = ps1_objects_json(args.ver, boot_name(files), ps1_objects_facts(data_objects, ps1_elf_read))
            ps1_objects = parse_ps1_objects(ps1_objects_text, args.ver, boot_name(files), modules)
        # Tables made where no PS1 build stood hold no PS1 object facts, and the images are not opened.
        c_objects = [] if args.asm_layout and ps1_objects is None else ps1_c_objects(args.ver, data_objects, ps1_objects)
    except Ps1ObjectsError as e:
        raise SystemExit(f"pc_link: {e}") from None
    separate: set[frozenset] = set()
    collisions = overlapping_storage(storage + c_objects, extents, SEPARATE, separate)
    # Nor may a module hold storage for another module's address (battle_loader's and
    # battle_result's copies of battle's BSS can never overlap: they are not loaded together).
    for m, n, a, size, why in storage:
        k = owner_at(a, m) if size and not why else None
        if k is not None and k != m:
            collisions.append(f"{m} {n} 0x{a:08X}+0x{size:X}: the address is {k}'s")
    if collisions:
        raise SystemExit("pc_link: two PC objects for one PS1 address (each module's copy would miss the "
                         "other's writes):\n  " + "\n  ".join(collisions))

    # The PS1 data past the declared end of objects of a declared size (tails.txt, xg-htn.35.154):
    # cut at the generated objects only, so a link without the PS1 build's objects writes the same.
    tails = short_tails(shorter, storage, images, extents)

    # Names the link (or the port's bss.c blocks) puts inside another object need not sit on the
    # 16 bytes the x86-64 ABI promises a global array of 16 bytes or more; clang relies on that
    # promise (aligned SSE stores: xg-htn.49). Every such name declared as an array of 16 bytes
    # or more must say so where it is declared (PORT_ALIAS, include/common.h). An aarch64 build
    # has no such promise to keep (array_alignment_promise).
    hazards: dict[str, list[str]] = {}  # name -> referencing objects
    promise = 0 if args.darwin else array_alignment_promise([objs[0] for objs in by_module.values() if objs])
    for (owner, name), off in alias_offsets.items():
        s = sizes.get(name, {})
        if promise and off % promise and (s.get("pc") or 0) >= 16 and s.get("pc_elem"):
            hazards.setdefault(name, []).extend(probe_input.get(name, []))
    residues = {m: data_residues(data_objects[m]) for m in {d for d, _, _ in c_data_refs}} if promise else {}
    for definer, name, objs in c_data_refs if promise else []:
        s = sizes.get(name, {})
        if residues[definer].get(name) != 0 and (s.get("pc") or 0) >= 16 and s.get("pc_elem"):
            hazards.setdefault(name, []).extend(objs)
    try:
        unmarked = alias_declarations(hazards, args.ver, args.cc)
    except ProbeError as e:
        raise SystemExit(f"pc_link: {e}") from None
    alias_arrays = len(hazards)
    if unmarked:
        raise SystemExit("pc_link: arrays at addresses not 16-byte aligned, declared without PORT_ALIAS "
                         "(the compiler may use aligned SSE moves on them):\n  " + "\n  ".join(unmarked))

    all_defined = set().union(*defined.values())
    game_defined = all_defined.union(*generated_symbols.values())
    forbidden = {"getenv", "setenv", "unsetenv", "putenv",
                 "fopen", "fdopen", "freopen", "fopen64", "freopen64"} - game_defined
    game_sources = (ROOT / "src", ROOT / "engine/src", ROOT / "port/src/game")
    host_imports = []
    # Use the original game references so a platform definition cannot hide an import.
    for mod in modules:
        for name in sorted(forbidden & undefined[mod].keys()):
            for obj in undefined[mod][name]:
                if not obj.endswith((".c.o", ".c.obj")):
                    continue
                source = source_of(obj)
                if any(source.is_relative_to(directory) for directory in game_sources):
                    object_name = f"{source.relative_to(ROOT).as_posix()}{Path(obj).suffix}"
                    host_imports.append(f"{object_name}: forbidden host import {name}")
    if host_imports:
        raise SystemExit("pc_link: game objects must use a port function for host operations:\n  "
                         + "\n  ".join(sorted(set(host_imports))))

    # Resolve after emission: generated definitions, aliases and data reached only
    # through another initializer are absent from the original game objects' nm.
    export_platform_symbols(exports, set(platform_undefined), defined, generated_symbols)
    out_stubs = ["/* Generated by tools/pc_link.py; do not edit. */", "", "void portStub(const char* name);", ""]
    stubbed = sorted(n for n in funcs if n not in all_defined)
    # A stub for a function the platform layer implements under another name (the symbol file
    # renamed it after the port took the func_ name: _card_info vs bu.c's
    # func_8004E784, and the game saw no memory card) is a silent regression; stop the link.
    detached = []
    for n in stubbed:
        for mod, (a, _) in syms_all.get(n, {}).items():
            old = f"func_{a:08X}"
            if old != n and (old in platform_defined or old in all_defined):
                detached.append(f"{n} (0x{a:08X}, {mod}) is implemented as {old}")
    if detached:
        raise SystemExit("pc_link: stubs for functions the port implements under their old names "
                         "(rename the definition and its callers):\n  " + "\n  ".join(sorted(set(detached))))
    # And a stub named as a C library function would take that function's place for every caller
    # (HOST_SHADOW above): stop the link and say who asked for it.
    shadowed = shadowing_stubs(stubbed, undefined)
    if shadowed:
        raise SystemExit("pc_link: game modules call C library functions the port does not give them; a stub "
                         "would replace the library's for the whole program. Call a port function instead "
                         "(portOption for an XG_ option), or add the name to HOST_LIBC if the game itself "
                         "calls it:\n  " + "\n  ".join(shadowed))
    out_stubs += [f'long {n}() {{ portStub("{n}"); return 0; }}' for n in stubbed]
    out_stub_list = [stub_line(n, func_users.get(n, set()), syms_all) for n in stubbed]

    overlays = list(modules)  # main first: its BSS is cleared by the soft reset
    # GCC can retain the `..` components of a relative include in DWARF. Use the absolute header path
    # so the release's existing prefix maps remove the source directory even in an out-of-tree build.
    out_modules = module_bounds(overlays, args.darwin, PORT_MODULES_HEADER.as_posix(), module_retail(args.ver))
    # What port/src/system/gamedata.c reads from the player's disc (the same structs there).
    out_modules += ["/* Each module's file on the disc and the copies that fill its data from it",
                    " * (port/src/system/gamedata.c): the boot executable (dir -1) or file `file` of",
                    " * directory `dir` of the game's file table, LZSS-compressed or not; its size as",
                    " * loaded, and the FNV-1a hash of the bytes copied (disc-specific ones left out). */",
                    "typedef struct { void* dst; unsigned int src; unsigned int size; } XgDataCopy;",
                    "typedef struct {", "    const char* name;", "    int dir, file, lzss;", "    unsigned int size;",
                    "    unsigned long long hash;", "    const XgDataCopy* copies;", "    int count;",
                    "} PortModuleData;", ""]
    for m in overlays:
        out_modules.append(f"extern const XgDataCopy xgDataCopies_{m}[];")
    out_modules += ["", f"const PortModuleData portModuleData[{len(overlays)}] = {{"]
    for m in overlays:
        d = module_data[m]
        loc = "-1, -1, 0" if "iso" in d or not d.get("path") else f"0x{d['dir']:X}, 0x{d['file']:X}, {int(d['lzss'])}"
        out_modules.append(f'    {{"{m}", {loc}, 0x{d["size"]:X}, 0x{d["hash"]:016X}ull, xgDataCopies_{m}, '
                           f'{d["count"]}}},')
    out_modules += ["};", f'const char portDataRegion[] = "{args.ver.upper()}";', ""]
    # The game C's own retail bytes, zeroed in each module's object at its link (tools/pc_srcdata.py
    # writes gen/<module>.src.c): filled from the same files, in portModuleData's order.
    out_modules += ["/* The game C's own retail bytes per module (tools/pc_srcdata.py): copies from the module's",
                    " * file, their count and hash. */",
                    "typedef struct { const XgDataCopy* copies; const int* count; const unsigned long long* hash; }"
                    " PortSrcData;"]
    for m in overlays:
        out_modules.append(f"extern const XgDataCopy xgSrcCopies_{m}[]; extern const int xgSrcCount_{m}; "
                           f"extern const unsigned long long xgSrcHash_{m};")
    out_modules += ["", f"const PortSrcData portSrcData[{len(overlays)}] = {{"]
    out_modules += [f"    {{xgSrcCopies_{m}, &xgSrcCount_{m}, &xgSrcHash_{m}}}," for m in overlays]
    out_modules += ["};", ""]

    outside = pointers_outside(out_by_module)
    if outside:
        raise SystemExit("pc_link: generated pointers past the end of the byte object they point into (its "
                         "extent is wrong: a blob or table cut short):\n  " + "\n  ".join(outside[:20]))
    asm_layout_text = None
    if asm_layout is not None:
        for m, f in asm_layout.items():  # the structure as it was read, the answers as the link asked
            f.update(zero_answers(images[m].asked if m in images else {}))
        try:
            asm_layout_text = asm_layout_json(args.ver, boot_name(files), asm_layout, asm_modules)
        except AsmLayoutError as e:
            raise SystemExit(f"pc_link: {e}") from None

    args.outdir.mkdir(parents=True, exist_ok=True)
    for old in args.outdir.glob("*.c"):
        if (old.stem not in modules and old.stem.removesuffix(".src") not in modules
                and old.name not in ("stubs.c", "modules.c")):
            old.unlink()
    for mod in modules:
        write_changed(args.outdir / f"{mod}.c", "\n".join(out_by_module.get(mod, ["/* nothing */"])) + "\n")
        # objcopy --keep-global-symbols rejects an empty list: a name nothing defines keeps it valid.
        write_changed(args.outdir / f"{mod}.exports",
                      "xg_no_exports\n" + "".join(f"{n}\n" for n in sorted(exports[mod])))
    write_changed(args.outdir / "stubs.c", "\n".join(out_stubs) + "\n")
    write_changed(args.outdir / "modules.c", "\n".join(out_modules) + "\n")
    write_changed(args.outdir / "unconverted.txt", "\n".join(unconverted) + ("\n" if unconverted else ""))
    engine = {ROOT: "original", ROOT / "engine": "enhanced"}.get(args.game_root.resolve(), args.game_root.name)
    write_changed(
        args.outdir / "tails.txt",
        f"# xenogears-pc-link-tails region={args.ver} engine={engine}\n"
        "# Objects of a declared size whose PS1 data runs on past it, to the next object the PC has\n"
        "# (tools/pc_link.py): the PC copies the declared size, so a read past it gets other memory on\n"
        "# the PC and these bytes on the PS1. tools/tailcheck.py reviews them (tools/tailcheck_allow.txt).\n"
        "#     <module> <name> <address> declared <size> extent <bytes to the next object> <data|bss>\n"
        + "".join(f"{t}\n" for t in tails))
    write_changed(
        args.outdir / "stubs.txt",
        f"# xenogears-pc-link-stubs region={args.ver} engine={engine}\n"
        "# Functions the game C calls (or its data points at) that no module and no platform code defines\n"
        "# (tools/pc_link.py): gen/stubs.c gives each a stub that reports itself once and returns 0.\n"
        "# tools/stubcheck.py reviews them (tools/stubcheck_allow.txt).\n"
        "#     <name> <referencing modules, comma-separated; <module>-data: its data> <names the symbol files give\n"
        "#     its address, <module>:<name>, comma-separated; - for none>\n"
        + "".join(f"{t}\n" for t in out_stub_list))
    summary = [f"modules {len(modules)}, objects {len(args.objects)}",
               f"exports: " + ", ".join(f"{m} {len(exports[m])}" for m in modules if exports[m]),
               f"functions stubbed {len([n for n in funcs if n not in all_defined])}; host libc {len(libc)} "
               f"({' '.join(sorted(libc))})",
               f"data {len(needed)}: " + ", ".join(f"{k} {v}" for k, v in report.items()),
               f"one object per PS1 address: {len(storage)} generated and {len(c_objects)} C objects checked",
               f"arrays off the ABI's 16-byte alignment, all declared PORT_ALIAS: {alias_arrays}",
               f"declared shorter than their PS1 data (tails.txt, tools/tailcheck.py): {len(tails)}"]
    summary += [f"  apart on purpose: {' and '.join(' '.join(x) for x in sorted(pair))}: {SEPARATE[pair]}"
                for pair in sorted(separate, key=sorted)]
    write_changed(args.outdir / "report.txt", "\n".join(summary + numeric_refs) + "\n")
    if args.write_facts:
        args.write_facts.write_text(facts_json(args.ver, boot_name(files), facts_used))
    if args.write_ps1_objects:
        args.write_ps1_objects.write_text(ps1_objects_text)
    if asm_layout_text is not None:
        args.write_asm_layout.write_text(asm_layout_text)
    print("\n".join(summary))
    return 0


def main() -> int:
    if sys.argv[1:2] == ["platform-names"]:
        if len(sys.argv) < 3:
            raise SystemExit("usage: tools/pc_link.py platform-names FILE OBJ...")
        write_platform_names(Path(sys.argv[2]), sys.argv[3:])
        return 0
    try:
        return link()
    except AsmLayoutError as e:  # a question the layout file cannot answer, before anything is written
        raise SystemExit(f"pc_link: {e}") from None


if __name__ == "__main__":
    sys.exit(main())
