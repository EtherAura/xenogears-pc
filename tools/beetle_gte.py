#!/usr/bin/env python3
"""GTE reference vectors measured in a black-box Beetle PSX core.

    python tools/beetle_gte.py [--seed N] [--out port/src/gte/test/gte_vectors.inc]
        [--core SO] [--sysdir DIR]

The port's GTE (port/src/gte/gte.c) and LIBGTE (port/src/gte/libgte.c) are
written from psx-spx, with the points it leaves open settled by measurement.
This records a fixed sample of such measurements for a unit test
(port/src/gte/test/vectortest.c). Two PS-X EXE workloads of our own run in the
Beetle PSX core, the port's accuracy reference, through tools/beetle.py's
frontend, which reads main RAM once they are done. Nothing of the emulator is
used but what it computed.

  commands  every GTE command with each sf/lm combination (MVMVA in all 256
            forms) and a write of each data and control register (mtc2,
            ctc2), each from a register file loaded with ctc2 and lwc2; then
            all 64 registers read back (swc2, cfc2; the data registers by
            mfc2 too, which must give what swc2 stored). Each register file
            read back with no operation in between is the baseline the results
            are stored against (only the registers that differ from it).
  library   calls of the retail LIBGTE: the game's main executable
            (disc/us/main.exe, from the player's disc) is loaded as it is and a
            driver calls each LIBGTE function at its address
            (config/us/symbols/main.txt) with random arguments, from one of the
            same register files or from what the call before left; the return
            value, every argument buffer and the 64 registers after each call.
            None of the game's code runs but the functions called.

The FLAG register: written with each bit alone (ctc2), and the sample keeps
extra commands from a larger measured pool until each of FLAG bits 12-31 is set
in some command's result.

Register files mix four kinds of values: typical (game-like magnitudes), wide
(random magnitudes), chaos (any word, unused bits too) and edge (saturation and
sign boundaries). The workloads are built in $XG_BEETLE_CACHE/gte
(~/.cache/xg-beetle/gte); the core and BIOS are tools/beetle.py's (--core,
$XG_BEETLE_CORE; --sysdir, $XG_BEETLE_SYSDIR).
"""

from __future__ import annotations

import argparse
import random
import re
import struct
import subprocess
import sys
from pathlib import Path

from beetle import CACHE, ROOT, Beetle

BIN = ROOT / "tools/toolchain/bin"
WORK = CACHE / "gte"
LOAD = 0x80010000
DRIVER = 0x80100000  # the library workload's driver, above the game's executable and its data
DONE = 0x600DF00D
SKIP_DATA = (15, 28, 29, 31)  # derived data registers: SXYP, IRGB, ORGB, LZCR (not loaded)
FILES = 32
MODES = ("typical", "wide", "chaos", "edge")
POOL = 1500  # extra command cases measured for the FLAG coverage top-up
FLAG_BITS = range(12, 32)

# GTE commands (psx-spx "GTE Command Summary"): name, the opcode's upper field as the SDK
# writes it (bits 20-24, no effect on the result), the command number (bits 0-5).
COMMANDS = [
    ("RTPS", 0x01, 0x01), ("NCLIP", 0x14, 0x06), ("OP", 0x17, 0x0C), ("DPCS", 0x07, 0x10),
    ("INTPL", 0x09, 0x11), ("NCDS", 0x0E, 0x13), ("CDP", 0x12, 0x14), ("NCDT", 0x0F, 0x16),
    ("NCCS", 0x10, 0x1B), ("CC", 0x13, 0x1C), ("NCS", 0x0C, 0x1E), ("NCT", 0x0D, 0x20),
    ("SQR", 0x0A, 0x28), ("DCPL", 0x06, 0x29), ("DPCT", 0x0F, 0x2A), ("AVSZ3", 0x15, 0x2D),
    ("AVSZ4", 0x16, 0x2E), ("RTPT", 0x02, 0x30), ("GPF", 0x19, 0x3D), ("GPL", 0x1A, 0x3E),
    ("NCCT", 0x11, 0x3F),
]
MVMVA = (0x04, 0x12)

# LIBGTE functions and their arguments (include/psyq.h, port/src/gte/libgte.c): m MATRIX,
# M MATRIX whose rows' cross products stay small (MatrixNormal sums squares with a trapping
# add), v VECTOR, V VECTOR to normalise (its squares fit 31 bits), s SVECTOR, S SVECTOR to
# normalise, r SVECTOR of angles, c CVECTOR, o output buffer; scalars: a angle, b colour
# 0-255, w weight, i integer, h screen distance, q non-negative integer, x screen XY word,
# n fog near, f fog far, y ratan2 input.
LIBRARY = {
    "ApplyMatrix": "m s o", "ApplyMatrixLV": "m v o", "ApplyMatrixSV": "m s o", "ApplyRotMatrix": "s o",
    "ApplyRotMatrixLV": "v o", "CompMatrix": "m m o", "InitGeom": "", "LoadAverageShort12": "s s w w o",
    "MatrixNormal": "M o", "MulMatrix": "m m", "MulMatrix0": "m m o", "MulMatrix2": "m m",
    "NormalClip": "x x x", "NormalColor": "s o", "NormalColor3": "s s s o o o", "NormalColorCol": "s c o",
    "NormalColorCol3": "s s s c o o o", "OuterProduct0": "v v o", "OuterProduct12": "v v o",
    "PopMatrix": "", "PushMatrix": "", "ReadGeomOffset": "o o", "ReadGeomScreen": "",
    "RotAverage4": "s s s s o o o o o o", "RotAverageNclip4": "s s s s o o o o o o o",
    "RotMatrixX": "a m", "RotMatrixY": "a m", "RotMatrixYXZ": "r o", "RotMatrixZ": "a m", "RotMatrixZYX": "r o",
    "RotTrans": "s o o", "RotTransPers": "s o o o", "RotTransPers3": "s s s o o o o o",
    "RotTransPers4": "s s s s o o o o o o", "RotTransSV": "s o o", "ScaleMatrix": "m v", "ScaleMatrixL": "m v",
    "SetBackColor": "b b b", "SetColorMatrix": "m", "SetDQA": "i", "SetDQB": "i", "SetFarColor": "b b b",
    "SetFogNearFar": "n f h",
    "SetGeomOffset": "i i", "SetGeomScreen": "h", "SetLightMatrix": "m", "SetMulMatrix": "m m",
    "SetRotMatrix": "m", "SetTransMatrix": "m", "Square0": "v o", "SquareRoot0": "q", "TransMatrix": "m v",
    "TransposeMatrix": "m o", "VectorNormal": "V o", "VectorNormalS": "V o", "VectorNormalSS": "S o",
    "ratan2": "y y",
}
CALLS_PER_FUNCTION = 2
BUFFER = 32  # bytes per argument buffer (a MATRIX)

EDGE16 = [0, 1, -1, 2, 0x7FFF, -0x8000, 0x7FFE, -0x7FFF, 0x1000, -0x1000, 0x3FF, -0x400, 0x400, 0xFF, 0x100,
          0x80]
EDGE32 = [0, 1, -1, 0x7FFFFFFF, -0x80000000, 0xFFFF, 0x10000, -0x10000, 0x7FFF, -0x8000, 0x1000000,
          0x7FFFF000, 0x80000, 0x3FF0000, -0x4000000]


def u32(v: int) -> int:
    return v & 0xFFFFFFFF


def pair(lo: int, hi: int) -> int:
    return (lo & 0xFFFF) | (hi & 0xFFFF) << 16


def command(fake: int, op: int, sf: int = 0, lm: int = 0, mx: int = 0, v: int = 0, cv: int = 0) -> int:
    """The 25-bit command field: fake << 20 | sf << 19 | mx << 17 | v << 15 | cv << 13 | lm << 10 | op."""
    return fake << 20 | sf << 19 | mx << 17 | v << 15 | cv << 13 | lm << 10 | op


def operations() -> list[tuple[str, int]]:
    """(kind, word): kind 'cmd' (word: the command field), 'mtc2'/'ctc2' (word: the register),
    'none' (the register file read back as loaded)."""
    ops = [("none", 0)]
    for _, fake, op in COMMANDS:
        for sf in (0, 1):
            for lm in (0, 1):
                ops.append(("cmd", command(fake, op, sf=sf, lm=lm)))
    for sf in (0, 1):
        for lm in (0, 1):
            for mx in range(4):
                for v in range(4):
                    for cv in range(4):
                        ops.append(("cmd", command(*MVMVA, sf=sf, lm=lm, mx=mx, v=v, cv=cv)))
    ops += [("mtc2", r) for r in range(32)] + [("ctc2", r) for r in range(32)]
    return ops


# ------------------------------------------------------------------- values --

class Gen:
    def __init__(self, rng: random.Random):
        self.r = rng

    def s16(self, mode: str, scale: int = 0x1000) -> int:
        r = self.r
        if mode == "typical":
            return r.randint(-scale, scale)
        if mode == "wide":
            return r.randint(-0x8000, 0x7FFF) >> r.randint(0, 12)
        if mode == "edge":
            return r.choice(EDGE16) if r.random() < 0.8 else r.randint(-0x8000, 0x7FFF)
        return r.randint(-0x8000, 0x7FFF)

    def s32(self, mode: str, scale: int) -> int:
        r = self.r
        if mode == "typical":
            return r.randint(-scale, scale)
        if mode == "wide":
            return r.randint(-0x80000000, 0x7FFFFFFF) >> r.randint(0, 24)
        if mode == "edge":
            return r.choice(EDGE32) if r.random() < 0.8 else r.randint(-0x80000000, 0x7FFFFFFF)
        return r.randint(-0x80000000, 0x7FFFFFFF)

    def u8(self, mode: str) -> int:
        if mode == "edge":
            return self.r.choice([0, 1, 0x7F, 0x80, 0xFE, 0xFF])
        return self.r.randint(0, 255)

    def word(self, mode: str) -> int:
        if mode == "edge":
            return u32(self.r.choice(EDGE32))
        return self.r.getrandbits(32)

    def rgbc(self, mode: str) -> int:
        return self.u8(mode) | self.u8(mode) << 8 | self.u8(mode) << 16 | self.u8(mode) << 24

    def register_file(self, mode: str) -> list[int]:
        """Data registers 0-31 then control registers 0-31, as the workloads load them."""
        r = self.r
        c = [0] * 32
        d = [0] * 32
        for base in (0, 8, 16):  # RT, LLM, LCM
            m = [self.s16(mode) for _ in range(9)]
            for i in range(4):
                c[base + i] = pair(m[2 * i], m[2 * i + 1])
            c[base + 4] = u32(m[8]) if mode != "chaos" else self.word(mode)
        for base, scale in ((5, 0x4000), (13, 0x1000), (21, 0x1000)):  # TR, BK, FC
            for i in range(3):
                c[base + i] = u32(self.s32(mode, scale))
        if mode == "typical":
            c[7] = u32(r.randint(-0x400, 0x8000))  # TRZ mostly in front
            c[24] = u32(r.randint(-0x200, 0x200) << 16 | r.getrandbits(16))  # OFX
            c[25] = u32(r.randint(-0x200, 0x200) << 16 | r.getrandbits(16))  # OFY
            c[26] = r.randint(0x100, 0x800)  # H
            c[27] = u32(r.randint(-0x2000, 0x2000))  # DQA
            c[28] = u32(r.randint(-0x2000000, 0x2000000))  # DQB
            c[29] = r.randint(0, 0x600)  # ZSF3
            c[30] = r.randint(0, 0x500)  # ZSF4
        else:
            c[24] = u32(self.s32(mode, 0x1000000))
            c[25] = u32(self.s32(mode, 0x1000000))
            c[26] = self.word(mode) if mode == "chaos" else self.s16(mode) & 0xFFFF
            c[27] = self.word(mode) if mode == "chaos" else u32(self.s16(mode))
            c[28] = u32(self.s32(mode, 0x4000000))
            c[29] = u32(self.s16(mode)) if mode != "chaos" else self.word(mode)
            c[30] = u32(self.s16(mode)) if mode != "chaos" else self.word(mode)
        c[31] = self.word(mode)  # FLAG
        vs = 0x400 if mode == "typical" else 0x1000
        for v in range(3):  # V0-V2
            d[2 * v] = pair(self.s16(mode, vs), self.s16(mode, vs))
            d[2 * v + 1] = u32(self.s16(mode, vs)) if mode != "chaos" else self.word(mode)
        d[6] = self.rgbc(mode)  # RGBC
        d[7] = self.word(mode) if mode == "chaos" else r.getrandbits(16)  # OTZ
        d[8] = u32(self.s16(mode)) if mode != "typical" else r.randint(0, 0x1000)  # IR0
        for i in range(9, 12):  # IR1-3
            d[i] = u32(self.s16(mode, 0x1000)) if mode != "chaos" else self.word(mode)
        for i in range(12, 15):  # SXY0-2
            if mode == "typical":
                d[i] = pair(r.randint(-0x200, 0x200), r.randint(-0x200, 0x200))
            else:
                d[i] = pair(self.s16(mode), self.s16(mode))
        for i in range(16, 20):  # SZ0-3
            d[i] = self.word(mode) if mode == "chaos" else (r.getrandbits(16) >> r.randint(0, 8))
        for i in range(20, 23):  # RGB0-2
            d[i] = self.rgbc(mode)
        d[23] = self.word(mode)  # RES1
        for i in range(24, 28):  # MAC0-3
            d[i] = u32(self.s32(mode, 0x100000))
        d[30] = self.word(mode)  # LZCS
        return d + c

    def value(self, mode: str) -> int:
        """A register write's value."""
        if self.r.random() < 0.3:
            return u32(self.s16("edge"))
        return self.word(mode if mode != "typical" else "wide")


class Args:
    """LIBGTE arguments: buffers (BUFFER bytes) and scalars."""

    def __init__(self, gen: Gen):
        self.g = gen
        self.r = gen.r

    def mode(self) -> str:
        return self.r.choice(["typical", "typical", "wide", "edge", "chaos"])

    def buffer(self, kind: str) -> bytes:
        r, g = self.r, self.g
        mode = self.mode()
        if kind in "mM":
            m = [g.s16("typical" if kind == "M" else mode) for _ in range(9)]
            t = [g.s32(mode, 0x8000) >> 4 for _ in range(3)]  # below 2^28: CompMatrix adds with a trap
            return struct.pack("<9hH3I", *m, r.getrandbits(16), *(u32(x) for x in t))
        if kind in "vV":
            if kind == "V":
                xs = [r.randint(-0x6000, 0x6000) >> r.randint(0, 10) for _ in range(3)]
            elif mode == "chaos":
                xs = [g.s32("chaos", 0) for _ in range(3)]
            else:
                big = r.choice([0x1000, 0x8000, 0x100000, 0x1000000])
                xs = [r.randint(-big, big) for _ in range(3)]
            return struct.pack("<4I", *(u32(x) for x in xs), r.getrandbits(32)) + bytes(16)
        if kind in "sS":
            if kind == "S":
                xs = [r.randint(-0x6000, 0x6000) >> r.randint(0, 10) for _ in range(3)]
            else:
                xs = [g.s16(mode, 0x400) for _ in range(3)]
            return struct.pack("<4h", *xs, g.s16("chaos")) + bytes(24)
        if kind == "r":
            return struct.pack("<4h", *(r.randint(-0x8000, 0x7FFF) for _ in range(4))) + bytes(24)
        if kind == "c":
            return bytes(r.getrandbits(8) for _ in range(4)) + bytes(28)
        return bytes(r.getrandbits(8) for _ in range(BUFFER))  # an output buffer: whatever was there

    def scalar(self, kind: str) -> int:
        r = self.r
        if kind == "a":
            return u32(r.choice([r.randint(-0x8000, 0x8000), r.randint(-0x1000000, 0x1000000)]))
        if kind == "b":
            return r.randint(0, 255)
        if kind == "w":
            return u32(r.choice([r.randint(0, 0x1000), r.randint(-0x8000, 0x7FFF)]))
        if kind == "i":
            return u32(r.choice([r.randint(-0x400, 0x400), r.randint(-0x10000, 0x10000), self.g.s32("edge", 0)]))
        if kind == "h":
            return r.randint(1, 0x800)
        if kind == "q":
            return r.choice([r.randint(0, 0x10000), r.randint(0, 0x7FFFFFFF), r.randint(0, 64)])
        if kind == "y":  # not INT_MIN: ratan2 negates its inputs
            return u32(r.choice([r.randint(-0x400, 0x400), r.randint(-0x1000000, 0x1000000),
                                 r.randint(-0x7FFFFFFF, 0x7FFFFFFF), 0]))
        if kind == "x":
            return u32(r.randint(-0x400, 0x3FF) & 0xFFFF | (r.randint(-0x400, 0x3FF) & 0xFFFF) << 16)
        if kind == "n":
            return r.randint(0, 0x2000)
        if kind == "f":
            return r.randint(0, 0x4000)
        raise ValueError(kind)


# ---------------------------------------------------------------- workloads --

def enable_cop2() -> list[str]:
    """COP2 usable (SR bit 30), interrupts off (SR bit 0)."""
    return ["mfc0 $t0, $12", "nop", "lui $t1, 0x4000", "or $t0, $t0, $t1", "li $t1, 0xFFFFFFFE",
            "and $t0, $t0, $t1", "mtc0 $t0, $12", "nop", "nop"]


def load_file(reg: str) -> list[str]:
    """The register file at reg (data 0-31, control 0-31): control registers by ctc2, then the
    data registers that are not derived by lwc2."""
    out = []
    for i in range(32):
        out += [f"lw $t0, {128 + 4 * i}(${reg})", "nop", f"ctc2 $t0, ${i}"]
    out += [f"lwc2 ${i}, {4 * i}(${reg})" for i in range(32) if i not in SKIP_DATA]
    return out + ["nop", "nop"]


def store_file(reg: str, offset: int) -> list[str]:
    """All 64 registers to reg + offset: data 0-31 (swc2), control 0-31 (cfc2)."""
    out = [f"swc2 ${i}, {offset + 4 * i}(${reg})" for i in range(32)]
    for i in range(32):
        out += [f"cfc2 $t0, ${i}", "nop", f"sw $t0, {offset + 128 + 4 * i}(${reg})"]
    return out


def tool(name: str, *args: str, cwd: Path) -> None:
    p = subprocess.run([str(BIN / f"mips-linux-gnu-{name}"), *args], cwd=cwd, capture_output=True, text=True)
    if p.returncode:
        sys.exit(f"beetle_gte: {name} {' '.join(args)}\n{p.stdout}{p.stderr}")


def link(out: Path, stem: str, source: str, base: int) -> tuple[bytes, dict[str, int]]:
    """Assemble and link at base; the flat image and the symbols."""
    (out / f"{stem}.s").write_text(source)
    tool("as", "-march=r3000", "-EL", "-no-pad-sections", "-o", f"{stem}.o", f"{stem}.s", cwd=out)
    tool("ld", "-EL", "-nostdlib", "-e", "_start", "-Ttext", f"{base:#x}", "-o", f"{stem}.elf", f"{stem}.o",
         cwd=out)
    tool("objcopy", "-O", "binary", "-j", ".text", "-j", ".data", f"{stem}.elf", f"{stem}.bin", cwd=out)
    nm = subprocess.run([str(BIN / "mips-linux-gnu-nm"), f"{stem}.elf"], cwd=out, capture_output=True, text=True)
    syms = {p[2]: int(p[0], 16) for p in (line.split() for line in nm.stdout.splitlines()) if len(p) == 3}
    return (out / f"{stem}.bin").read_bytes(), syms


def exe(path: Path, image: bytes, pc: int) -> None:
    """A PS-X EXE (psx-spx "CDROM File Formats": the header is 2 KB) of the image at LOAD."""
    image += bytes(-len(image) % 0x800)
    if LOAD + len(image) > 0x801F0000:
        sys.exit("beetle_gte: workload too large for main RAM")
    header = bytearray(0x800)
    header[:8] = b"PS-X EXE"
    struct.pack_into("<IIIIIIIIII", header, 0x10, pc, 0, LOAD, len(image), 0, 0, 0, 0, 0x801FFF00, 0)
    marker = b"Sony Computer Entertainment Inc. for North America area"  # the format's region marker
    header[0x4C:0x4C + len(marker)] = marker
    path.write_bytes(bytes(header) + image)


def commands_workload(out: Path, files: list[list[int]], cases: list[tuple[int, int, int]],
                      ops: list[tuple[str, int]]) -> tuple[Path, int, int]:
    """Each case (operation, file, value): load the file, run the operation (with the value in
    $t1), store the 64 registers and the data registers again by mfc2 (96 words a case).
    Returns the EXE, the results' address and the done flag's."""
    asm = [".set noreorder", ".set noat", ".text", ".globl _start", "_start:",
           "la $t0, done", "sw $zero, 0($t0)", *enable_cop2(),
           "la $s0, cases", "la $s1, results", f"li $s2, {len(cases)}", "la $s3, stubs", "la $s4, files",
           "loop:", "lw $t2, 0($s0)", "lw $t3, 4($s0)", "lw $t1, 8($s0)", "addu $t2, $t2, $s4",
           "addu $t3, $t3, $s3", "move $t4, $t2"]
    asm += load_file("t4")
    asm += ["jalr $t3", "nop", "nop", "nop"]
    asm += store_file("s1", 0)
    for i in range(32):
        asm += [f"mfc2 $t0, ${i}", "nop", f"sw $t0, {256 + 4 * i}($s1)"]
    asm += ["addiu $s0, $s0, 12", "addiu $s1, $s1, 384", "addiu $s2, $s2, -1", "bnez $s2, loop", "nop",
            "la $t0, done", f"li $t1, {DONE:#x}", "sw $t1, 0($t0)", "spin:", "b spin", "nop",
            ".align 5", "stubs:"]
    for kind, word in ops:  # 8 instructions each: the case's stub offset is index * 32
        if kind == "cmd":
            body = ["nop", "nop", f"cop2 {word:#x}", "nop", "nop", "jr $ra", "nop", "nop"]
        elif kind == "none":
            body = ["nop", "nop", "nop", "nop", "nop", "jr $ra", "nop", "nop"]
        else:
            body = [f"{kind} $t1, ${word}", "nop", "nop", "nop", "nop", "jr $ra", "nop", "nop"]
        asm += body
    asm += [".data", ".align 4", "done: .word 0", ".align 4", "files:"]
    asm += [".word " + ", ".join(f"{w:#x}" for w in f) for f in files]
    asm += [".align 4", "cases:"]
    asm += [f".word {256 * f:#x}, {32 * op:#x}, {value:#x}" for op, f, value in cases]
    asm += [".align 4", "results:"]
    image, syms = link(out, "commands", "\n".join(asm) + "\n", LOAD)
    if syms["results"] + 384 * len(cases) > 0x801F0000:
        sys.exit("beetle_gte: too many command cases for main RAM")
    path = out / "commands.exe"
    exe(path, image, LOAD)
    return path, syms["results"], syms["done"]


def library_workload(out: Path, files: list[list[int]],
                     calls: list[tuple[str, int | None, list]]) -> tuple[Path, int, int, list[int]]:
    """Each call (function, file or None, arguments: scalars or ('buf', bytes)): load the file
    (or keep the GTE as it is), call the function at its retail address with up to 12 argument
    words (a0-a3, the rest on the stack), store v0 and the 64 registers. Returns the EXE, the
    results' address, the done flag's and each buffer's address in call order."""
    syms = main_symbols()
    asm = [".set noreorder", ".set noat", ".text", ".globl _start", "_start:",
           "li $sp, 0x801FFE00", *enable_cop2(), "la $t0, done", "sw $zero, 0($t0)",
           "la $s0, calls", "la $s1, results",
           "loop:", "lw $t9, 0($s0)", "nop", "beqz $t9, finish", "nop",
           "lw $t4, 4($s0)", "nop", "beqz $t4, 1f", "nop"]
    asm += load_file("t4")
    asm += ["1:"]
    for i in range(8):
        asm += [f"lw $t1, {24 + 4 * i}($s0)", "nop", f"sw $t1, {16 + 4 * i}($sp)"]
    asm += ["lw $a0, 8($s0)", "lw $a1, 12($s0)", "lw $a2, 16($s0)", "lw $a3, 20($s0)", "nop",
            "jalr $t9", "nop", "sw $v0, 0($s1)"]
    asm += store_file("s1", 4)
    asm += ["addiu $s1, $s1, 260", "addiu $s0, $s0, 56", "b loop", "nop",
            "finish:", "la $t0, done", f"li $t1, {DONE:#x}", "sw $t1, 0($t0)", "spin:", "b spin", "nop",
            ".data", ".align 4", "done: .word 0", ".align 4", "files:"]
    asm += [".word " + ", ".join(f"{w:#x}" for w in f) for f in files]
    asm += [".align 4", "calls:"]
    bufs: list[bytes] = []
    for name, f, argv in calls:
        words = []
        for a in argv:
            if isinstance(a, tuple):
                words.append(f"buf{len(bufs)}")
                bufs.append(a[1])
            else:
                words.append(f"{a:#x}")
        words += ["0"] * (12 - len(words))
        asm.append(f".word {syms[name]:#x}, {'files + ' + str(256 * f) if f is not None else '0'}, "
                   + ", ".join(words))
    asm += [".word 0, 0"]
    for k, b in enumerate(bufs):
        asm.append(f".align 3\nbuf{k}: .byte " + ", ".join(str(x) for x in b))
    asm += [".align 4", "results:"]
    driver, dsyms = link(out, "library", "\n".join(asm) + "\n", DRIVER)
    if dsyms["results"] + 260 * len(calls) > 0x801F0000:
        sys.exit("beetle_gte: too many library calls for main RAM")
    main_exe = (ROOT / "disc/us/main.exe").read_bytes()
    t_addr, t_size = struct.unpack_from("<II", main_exe, 0x18)
    if t_addr != LOAD or LOAD + t_size > DRIVER:
        sys.exit("beetle_gte: disc/us/main.exe is not the US executable this expects")
    image = main_exe[0x800:0x800 + t_size] + bytes(DRIVER - LOAD - t_size) + driver
    path = out / "library.exe"
    exe(path, image, DRIVER)
    return path, dsyms["results"], dsyms["done"], [dsyms[f"buf{k}"] for k in range(len(bufs))]


def main_symbols() -> dict[str, int]:
    out = {}
    for line in (ROOT / "config/us/symbols/main.txt").read_text().splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            out[m.group(1)] = int(m.group(2), 16)
    missing = sorted(set(LIBRARY) - set(out))
    if missing:
        sys.exit(f"beetle_gte: config/us/symbols/main.txt names no {', '.join(missing)}")
    return out


def run(path: Path, done: int, args) -> Beetle:
    b = Beetle(path, core=args.core, sysdir=args.sysdir, savedir=WORK / "save")
    for _ in range(600):
        b.run(1)
        if b.u32(done) == DONE:
            return b
    b.close()
    sys.exit(f"beetle_gte: {path.name} did not finish in 600 vblanks")


# ------------------------------------------------------------------ fixture --

def words(values: list[int], indent: str = "    ", per_line: int = 8) -> str:
    lines = []
    for i in range(0, len(values), per_line):
        lines.append(indent + " ".join(f"0x{v:X}," for v in values[i:i + per_line]))
    return "\n".join(lines)


def diff(base: list[int], result: list[int]) -> list[int]:
    """mask (registers 0-31: data), mask (32-63: control), then the registers that differ."""
    changed = [i for i in range(64) if result[i] != base[i]]
    lo = sum(1 << i for i in changed if i < 32)
    hi = sum(1 << (i - 32) for i in changed if i >= 32)
    return [lo, hi] + [result[i] for i in changed]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--seed", type=int, default=2, help="the sample's seed (2: the one in the repository)")
    ap.add_argument("--out", type=Path, default=ROOT / "port/src/gte/test/gte_vectors.inc")
    ap.add_argument("--core", type=Path, help="the Beetle PSX core (default: tools/beetle.py's)")
    ap.add_argument("--sysdir", help="the BIOS directory (default: tools/beetle.py's)")
    args = ap.parse_args()
    if not (ROOT / "disc/us/main.exe").is_file():
        sys.exit("beetle_gte: disc/us/main.exe missing (python tools/extract.py us)")
    rng = random.Random(args.seed)
    gen = Gen(rng)
    WORK.mkdir(parents=True, exist_ok=True)

    files = [gen.register_file(MODES[k % len(MODES)]) for k in range(FILES)]
    by_mode = {m: [k for k in range(FILES) if MODES[k % len(MODES)] == m] for m in MODES}
    ops = operations()

    # The sample: each register file read back alone, two cases of each command variant and
    # register write, one of each MVMVA form (register files by mode in turn), and FLAG written
    # with each bit alone.
    sample: list[tuple[int, int, int]] = [(0, f, 0) for f in range(FILES)]
    turn = 0
    for index, (kind, word) in enumerate(ops):
        if kind == "none":
            continue
        is_mvmva = kind == "cmd" and (word & 0x3F) == MVMVA[1]
        for _ in range(1 if is_mvmva else 2):
            mode = MODES[turn % len(MODES)]
            turn += 1
            f = rng.choice(by_mode[mode])
            sample.append((index, f, gen.value(mode) if kind != "cmd" else 0))
    # FLAG written one bit at a time: which bits it keeps and which set bit 31.
    flag_write = ops.index(("ctc2", 31))
    sample += [(flag_write, bit % FILES, 1 << bit) for bit in range(32)]
    pool = [(rng.choice([i for i, (k, _) in enumerate(ops) if k == "cmd"]), rng.randrange(FILES), 0)
            for _ in range(POOL)]

    path, results, done = commands_workload(WORK, files, sample + pool, ops)
    b = run(path, done, args)
    raw = [struct.unpack_from("<96I", b.read(results + 384 * k, 384)) for k in range(len(sample) + len(pool))]
    b.close()
    measured = [list(r[:64]) for r in raw]
    for k, r in enumerate(raw):
        if r[64:] != r[:32]:
            bad = [i for i in range(32) if r[64 + i] != r[i]]
            sys.exit(f"beetle_gte: case {k}: mfc2 read other values than swc2 stored (data registers {bad})")
    base = measured[:FILES]

    # FLAG coverage: commands from the pool for each bit the sample leaves unset.
    def flag_bits(k: int) -> int:
        return measured[k][32 + 31] if ops[(sample + pool)[k][0]][0] == "cmd" else 0
    covered = 0
    for k in range(len(sample)):
        covered |= flag_bits(k)
    chosen = list(range(len(sample)))
    for bit in FLAG_BITS:
        if covered >> bit & 1:
            continue
        hit = next((len(sample) + j for j in range(len(pool)) if flag_bits(len(sample) + j) >> bit & 1), None)
        if hit is None:
            counts = {x: sum(1 for k in range(len(measured)) if flag_bits(k) >> x & 1) for x in FLAG_BITS}
            sys.exit(f"beetle_gte: FLAG bit {bit} set by no measured command (try another --seed); "
                     f"commands setting each bit: {counts}")
        chosen.append(hit)
        covered |= flag_bits(hit)
    cases = sample + pool

    # The library: InitGeom first, then each function's calls shuffled, PopMatrix never
    # before as many PushMatrix calls (the stack's empty and full cases print and do nothing).
    argen = Args(gen)
    calls: list[tuple[str, int | None, list]] = [("InitGeom", rng.randrange(FILES), [])]
    names = sorted(LIBRARY)
    body = []
    for _ in range(CALLS_PER_FUNCTION):
        for name in names:
            argv: list = []
            for kind in LIBRARY[name].split():
                if kind in "mMvVsSrco":
                    argv.append(("buf", argen.buffer(kind)))
                elif name == "SetFogNearFar" and kind == "f":
                    argv.append(argv[0] + rng.choice([rng.randint(0, 99), rng.randint(100, 0x4000)]))
                else:
                    argv.append(argen.scalar(kind))
            f = rng.randrange(FILES) if rng.random() < 0.85 else None
            body.append((name, f, argv))
    rng.shuffle(body)
    depth = 0
    for i in range(len(body)):
        if body[i][0] == "PopMatrix" and depth == 0:
            j = next(j for j in range(i + 1, len(body)) if body[j][0] == "PushMatrix")
            body[i], body[j] = body[j], body[i]
        depth += {"PushMatrix": 1, "PopMatrix": -1}.get(body[i][0], 0)
    calls += body

    path, results, done, buf_addrs = library_workload(WORK, files, calls)
    b = run(path, done, args)
    lib_out = []
    k = 0
    for c, (name, f, argv) in enumerate(calls):
        rec = struct.unpack_from("<65I", b.read(results + 260 * c, 260))
        bufs_after = []
        for a in argv:
            if isinstance(a, tuple):
                bufs_after.append((buf_addrs[k], b.read(buf_addrs[k], BUFFER)))
                k += 1
        lib_out.append((rec[0], list(rec[1:]), bufs_after))
    b.close()

    # The fixture.
    flags_cmd = [k for k in chosen if ops[cases[k][0]][0] == "cmd"]
    stream: list[int] = []
    for k in chosen:
        op, f, value = cases[k]
        d = diff(base[f], measured[k])
        stream += [op | f << 10 | (len(d) - 2) << 16, value] + d
    fn_names = sorted(set(n for n, _, _ in calls))
    cstream: list[int] = []
    prev = None
    for (name, f, argv), (v0, regs, bufs_after) in zip(calls, lib_out):
        before = base[f] if f is not None else prev
        bufmask = 0
        argwords = []
        bi = 0
        ret_arg = None
        for i, a in enumerate(argv):
            if isinstance(a, tuple):
                bufmask |= 1 << i
                addr, after = bufs_after[bi]
                bi += 1
                if v0 == addr:
                    ret_arg = i
                before_w = list(struct.unpack("<8I", a[1]))
                after_w = list(struct.unpack("<8I", after))
                changed = [j for j in range(8) if after_w[j] != before_w[j]]
                argwords += before_w + [sum(1 << j for j in changed)] + [after_w[j] for j in changed]
            else:
                argwords.append(a)
        d = diff(before, regs)
        header = fn_names.index(name) | (0 if f is None else f + 1) << 8 | len(argv) << 16
        if ret_arg is not None:
            header |= 1 << 20 | ret_arg << 24
        cstream += [header, bufmask] + argwords + [v0] + d
        prev = regs

    seen = sorted({bit for bit in FLAG_BITS if covered >> bit & 1})
    text = [
        "/* Generated by tools/beetle_gte.py --seed {}: GTE results measured in the Beetle PSX core".format(args.seed),
        " * (a black box running our own workloads). Do not edit; port/src/gte/test/vectortest.c reads it.",
        " *",
        " * A register set is data registers 0-31 then control registers 0-31 (64 words). A change",
        " * list is two masks (bit i of the first: data register i; of the second: control register",
        " * i) and the new value of each register set in them, in register order. */",
        "",
        f"#define GTEV_FILES {FILES}",
        f"#define GTEV_OPS {len(ops)}",
        f"#define GTEV_CASES {len(chosen)}",
        f"#define GTEV_CALLS {len(calls)}",
        f"#define GTEV_FUNCTIONS {len(fn_names)}",
        "",
        "/* Register files as loaded: control registers by ctc2, then data registers by lwc2 (not",
        " * 15, 28, 29, 31: SXYP, IRGB, ORGB and LZCR follow from the others). */",
        "static const u32 gtevFiles[GTEV_FILES][64] = {",
    ]
    for fw in files:
        text += ["  {", words(fw), "  },"]
    base_changes = [w for f in range(FILES) for w in diff(files[f], base[f])]
    text += ["};", "",
             "/* Each file read back right after loading it (swc2 for data, cfc2 for control): its",
             " * change list from gtevFiles, file by file. This is the baseline of the cases. */",
             f"static const u32 gtevBaseChanges[{len(base_changes)}] = {{", words(base_changes), "};", "",
             "/* Operations: kind << 28 | word; kind 0 none, 1 command (the 25-bit command field),",
             " * 2 mtc2 (word: the data register), 3 ctc2 (word: the control register). */",
             "static const u32 gtevOps[GTEV_OPS] = {"]
    kinds = {"none": 0, "cmd": 1, "mtc2": 2, "ctc2": 3}
    text += [words([kinds[kd] << 28 | w for kd, w in ops]), "};", "",
             "/* Cases: op | file << 10 | n << 16, the value written ($t1, mtc2/ctc2 only), then the",
             " * change list from the file's baseline (n registers). FLAG bits set in the commands' results:",
             " * " + " ".join(str(x) for x in seen) + ". */",
             f"static const u32 gtevCases[{len(stream)}] = {{", words(stream), "};", "",
             "/* LIBGTE functions the calls name, by index. */",
             "static const char* const gtevFunctions[GTEV_FUNCTIONS] = {"]
    for i in range(0, len(fn_names), 6):
        text.append("    " + " ".join(f'"{n}",' for n in fn_names[i:i + 6]))
    text += ["};", "",
             "/* Calls, in order: function | file << 8 (file + 1; 0: the GTE as the call before left",
             " * it) | argument count << 16 | (1 << 20 | arg << 24 when the function returned argument",
             " * arg's buffer), the buffer mask (bit i: argument i is a buffer), then per argument its",
             " * word or, for a buffer, its 8 words before the call, a mask of the words the call",
             " * changed and their new values; then v0 as the call left it and the change list of",
             " * the registers from the GTE before the call. */",
             f"static const u32 gtevCalls[{len(cstream)}] = {{", words(cstream), "};", ""]
    args.out.write_text("\n".join(text))
    size = args.out.stat().st_size
    print(f"beetle_gte: {len(chosen)} command cases ({len(flags_cmd)} commands, FLAG bits "
          f"{seen[0]}-{seen[-1]}: {len(seen)} of 20), {len(calls)} calls of {len(fn_names)} LIBGTE functions; "
          f"{args.out.relative_to(ROOT) if args.out.is_relative_to(ROOT) else args.out} ({size // 1024} KB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
