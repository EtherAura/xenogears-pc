#!/usr/bin/env python3
"""tools/engine_part.py and tools/state_schema.py --part on a small program with two "engines" built here
(gates.sh: engine-part-tests).

Two builds of the same sources, each in a folder of its own as an engine's build is (o/, e/), differing by a
define as the engines differ by their trees: a module "testmod" with data and BSS in xgdata_testmod and
xgbss_testmod, whose bounds the code reads by the names the linker gives them; a global of the same name in
both; a variable only the second has; a C++ inline function's static (a name ELF keeps one of in a whole
program whatever its binding); a file's own static function of a name another file takes from the C library
(getpid), which is no fault. Apart from those: an object whose call frame table has a terminator in its
middle and one at its end, as a part linked from GNU ld's objects has, comes out with the first one part of the
record before it and the last one left, no byte moved. And a link map as GNU ld writes it for two parts, where the
second part's debugging information sits at offsets as large as the image's addresses: a part's ranges are its
loaded sections only. In GNU ld and LLVM lld map rows the first part's .tbss overlaps the second's data.
Only the second owns those bytes with either state_schema's or payloadcheck's ranges. A zero-filled
thread-local array in the first part makes the same overlap in the linked program.

Each engine is linked into one relocatable object and made a part; a main calls
either part's entry. Checks: a part defines its entry and nothing else another object could see; the linked
program runs each engine with its own data, its own module section's bounds (not both engines' joined) and
its own copy of the inline function's static; each engine's state schema, read from the one image, has that
engine's variables at that engine's addresses, its module sections under their plain names, only its own
names, and the image's one identity; an image with both engines read without --part is refused with what to
do.

With MinGW, two files in each part call the same inline function. The first relocatable link both defines
and asks for it. Only the link-once bits change when the sections are made ordinary, and a second link
binds the calls before the names become local. The Windows executable's symbol table shows each part's
own function and its own static. The executable is not run."""
import gzip, json, shutil, struct, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAME = r"""
#include <stdio.h>
typedef struct { int m0_a; short m4_b; short m6_c; } Thing;
__attribute__((section("xgdata_testmod"), used)) Thing D_80123456 = {ENGINE, 2, 3};
__attribute__((section("xgbss_testmod"), used)) Thing D_80123500[ENGINE];
#if ENGINE == 1
__attribute__((used)) static _Thread_local char scratch[16384];
#elif ENGINE == 2
__attribute__((section("xgdata_testmod"), used)) int onlySecond = 22;
#endif
extern char __start_xgdata_testmod[], __stop_xgdata_testmod[], __start_xgbss_testmod[], __stop_xgbss_testmod[];
int shared = 100 * ENGINE;
int bump(void);
static int getpid(void) { return 7; } /* this file's own; inline.cpp calls the C library's */
int ENTRY(int argc, char** argv) {
    (void)argc; (void)argv;
    if (getpid() != 7) return 1;
    bump();
    printf("engine %d shared %d data %d bss %d bumps %d\n", D_80123456.m0_a, shared,
           (int)(__stop_xgdata_testmod - __start_xgdata_testmod), (int)(__stop_xgbss_testmod - __start_xgbss_testmod),
           bump());
    return 0;
}
"""
INLINE = r"""
#include <unistd.h>
inline int& counter() { static int n; return n; }
extern "C" int bump(void) { return getpid() > 0 ? ++counter() : 0; }
"""
MAIN = r"""
#include <string.h>
int firstMain(int, char**);
int secondMain(int, char**);
int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "both") == 0) return firstMain(argc, argv) + secondMain(argc, argv);
    return argc > 1 && strcmp(argv[1], "second") == 0 ? secondMain(argc, argv) : firstMain(argc, argv);
}
"""
ENGINES = (("original", "o", 1, "firstMain"), ("enhanced", "e", 2, "secondMain"))
# GNU ld's map of two parts in small: the second part's .debug_info is listed at its offset in that section,
# which here is an address inside the first part's code.
LINK_MAP = """
Linker script and memory map

.text           0x0000000000401000     0x3000
 .text          0x0000000000401000     0x1000 engine-original.o
 .text          0x0000000000402000     0x2000 enhanced/engine-enhanced.o
.data           0x0000000000500000      0x200
 .data          0x0000000000500000      0x100 engine-original.o
 .data          0x0000000000500100      0x100 enhanced/engine-enhanced.o
.debug_info     0x0000000000000000   0x800000
 .debug_info    0x0000000000000000   0x400800 engine-original.o
 .debug_info    0x0000000000400800   0x3ff800 enhanced/engine-enhanced.o
.comment        0x0000000000000000       0x40
 .comment       0x0000000000000020       0x20 enhanced/engine-enhanced.o
"""
# Both of the Original's .tbss inputs overlap the Enhanced's .data. The similarly named .tbss_extra
# is ordinary data. As in GAME, the tagged module sections have contents in the file.
GNU_TLS_MAP = """
 .tdata         0x1000 0x10 engine-original.o
 .tbss          0x1010 0x10 engine-original.o
 .tbss.cache    0x1020 0x20 engine-original.o
 .data          0x1010 0x20 enhanced/engine-enhanced.o
 .tbss_extra    0x1050 0x10 engine-original.o
 xgobss_testmod 0x1060 0x10 engine-original.o
 xgebss_testmod 0x1070 0x10 enhanced/engine-enhanced.o
 .bss           0x1080 0x10 engine-original.o
"""
LLD_TLS_MAP = """
 VMA  LMA Size Align Out In Symbol
1000 1000   10    16     engine-original.o:(.tdata)
1010 1010   10    16     engine-original.o:(.tbss)
1020 1020   20    16     engine-original.o:(.tbss.cache)
1010 1010   20    16     enhanced/engine-enhanced.o:(.data)
1050 1050   10    16     engine-original.o:(.tbss_extra)
1060 1060   10    16     engine-original.o:(xgobss_testmod)
1070 1070   10    16     enhanced/engine-enhanced.o:(xgebss_testmod)
1080 1080   10    16     engine-original.o:(.bss)
"""
# A call frame table by hand: a 12-byte record, a terminator, another 12-byte record, the table's own terminator.
FRAMES = r"""
    .section .eh_frame,"a",@progbits
    .long 12
    .byte 1,2,3,4,5,6,7,8,9,10,11,12
    .long 0
    .long 12
    .byte 21,22,23,24,25,26,27,28,29,30,31,32
    .long 0
"""
TICK = "inline int tick() { static int n; return ++n; }\n"
WIN_GAME = TICK + r"""
__attribute__((section("xgdata_testmod"), used)) int value = 1;
extern "C" int __start_xgdata_testmod;
int other();
extern "C" int ENTRY() { return __start_xgdata_testmod + tick() + other(); }
"""
WIN_OTHER = TICK + "int other() { return tick(); }\n"
WIN_MAIN = r"""
extern "C" int firstMain();
extern "C" int secondMain();
int main() { return firstMain() + secondMain(); }
"""


def coff_comdats(data):
    """Offsets of the flags words of the link-once sections in a COFF object."""
    count, optional = struct.unpack_from("<2xH12xH", data)
    start = 20 + optional
    return [at for at in range(start + 36, start + 40 * count, 40) if struct.unpack_from("<I", data, at)[0] & 0x1000]


def check_windows(d, check, engine_part):
    need = ["x86_64-w64-mingw32-" + tool for tool in ("g++", "ld", "objcopy", "nm")]
    missing = [tool for tool in need if not shutil.which(tool)]
    if missing:
        print(f"  Windows engine-part tests: skipped (missing {', '.join(missing)})")
        return
    cxx, ld, objcopy, nm = need

    def symbols(obj, *options):
        out = subprocess.check_output([nm, *options, str(obj)], text=True)
        return [line.split() for line in out.splitlines() if line.strip()]

    parts = []
    for name, tag, _, entry in ENGINES:
        label = f"Windows {name}"
        b = d / tag
        b.mkdir()
        (b / "game.cpp").write_text(WIN_GAME)
        (b / "other.cpp").write_text(WIN_OTHER)
        subprocess.run([cxx, "-O0", f"-DENTRY={entry}", "-c", "game.cpp", "other.cpp"], cwd=b, check=True)
        check(all(coff_comdats((b / obj).read_bytes()) for obj in ("game.o", "other.o")),
              f"{label}: both input objects have link-once sections")
        subprocess.run([cxx, "-r", "-nostdlib", "-Wl,-d", "-o", "raw.o", "game.o", "other.o"], cwd=b, check=True)
        raw, ordinary, part = b / "raw.o", b / "ordinary.o", b / f"engine-{name}.o"
        before = raw.read_bytes()
        tick = [s[-2] for s in symbols(raw) if s[-1] == "_Z4tickv"]
        check("T" in tick and "U" in tick, f"{label}: the first link both defines and asks for _Z4tickv ({tick})")

        flags = coff_comdats(before)
        expected = bytearray(before)
        for at in flags:
            expected[at + 1] ^= 0x10  # 0x1000 in a little-endian flags word
        count = engine_part.coff_ordinary_sections(raw, ordinary)
        check(count == len(flags) > 0, f"{label}: {count} link-once sections counted, {len(flags)} in the headers")
        after = ordinary.read_bytes()
        check(after == expected and not coff_comdats(after), f"{label}: only the link-once bits are cleared")

        cmd = [sys.executable, engine_part.__file__, "part", "--objcopy", objcopy, "--nm", nm,
               "--entry", entry, "--tag", tag, str(raw), str(part)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        check(r.returncode != 0 and "--ld" in r.stderr and not part.exists(),
              f"{label}: without --ld the part is refused, saying why")
        r = subprocess.run([*cmd, "--ld", ld], capture_output=True, text=True)
        check(r.returncode == 0 and part.is_file(), f"{label}: the part is made ({(r.stderr or r.stdout).strip()})")
        check(raw.read_bytes() == before, f"{label}: the input is unchanged")
        if not part.is_file():
            continue
        parts.append(part)
        check(not coff_comdats(part.read_bytes()), f"{label}: no section in the part is link-once")
        defined = symbols(part, "--defined-only")
        asked = {s[-1] for s in symbols(part, "--undefined-only")} & {s[-1] for s in defined}
        check(not asked, f"{label}: the part asks for no name it defines ({sorted(asked)})")
        globals_ = [s[-1] for s in symbols(part, "-g", "--defined-only")]
        check(globals_ == [entry], f"{label}: the part's only global definition is its entry ({globals_})")
        tick = [s[-2] for s in defined if s[-1] == "_Z4tickv"]
        check(tick == ["t"], f"{label}: the part has one local _Z4tickv ({tick})")

    if len(parts) == 2:
        exe = d / "both.exe"
        (d / "main.cpp").write_text(WIN_MAIN)
        subprocess.run([cxx, "main.cpp", *parts, "-o", exe], cwd=d, check=True)
        defined = symbols(exe, "--defined-only")
        for symbol in ("_Z4tickv", "_ZZ4tickvE1n"):
            addresses = [s[0] for s in defined if s[-1] == symbol]
            check(len(addresses) == 2 and addresses[0] != addresses[1],
                  f"Windows: two copies of {symbol} at different addresses in the executable ({addresses})")


def main() -> int:
    need = ("cc", "c++", "objcopy", "nm")
    if any(not shutil.which(t) for t in need):
        print("engine-part tests: skipped (no C and C++ compiler or binutils)")
        return 0
    failed = []

    def check(cond, what):
        print(f"  {'ok  ' if cond else 'FAIL'} {what}")
        if not cond:
            failed.append(what)

    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d / "main.c").write_text(MAIN)
        (d / "frames.s").write_text(FRAMES)
        subprocess.run(["cc", "-c", str(d / "frames.s"), "-o", str(d / "frames.o")], check=True)
        sys.path.insert(0, str(ROOT / "tools"))
        import engine_part
        from payload_pe import map_spans
        check(engine_part.part_ranges(LINK_MAP, "original") == [(0x401000, 0x402000), (0x500000, 0x500100)] and
              engine_part.part_ranges(LINK_MAP, "enhanced") == [(0x402000, 0x404000), (0x500100, 0x500200)],
              f"a part's ranges leave its debugging information's offsets out ({engine_part.part_ranges(LINK_MAP, 'enhanced')})")
        check(engine_part.part_ranges(LINK_MAP, "enhanced", [(0x401000, 0x403000)]) == [(0x402000, 0x403000)],
              "and stay inside the image's loaded sections when those are given")
        # payloadcheck takes loaded sections with file contents. state_schema takes all allocated
        # sections, including .tbss (both inputs together) and .bss.
        contents = [(0x1000, 0x1010), (0x1010, 0x1030), (0x1050, 0x1060), (0x1060, 0x1070), (0x1070, 0x1080)]
        bss = (0x1080, 0x1090)
        allocated = sorted(contents + [(0x1010, 0x1040), bss])
        original = [(0x1000, 0x1010), (0x1050, 0x1070)]
        enhanced = [(0x1010, 0x1030), (0x1070, 0x1080)]
        for linker, text in (("GNU ld", GNU_TLS_MAP), ("lld", LLD_TLS_MAP)):
            check(engine_part.part_ranges(text, "original") == original + [bss] and
                  engine_part.part_ranges(text, "enhanced") == enhanced,
                  f"{linker}: .tdata, .tbss_extra, ordinary and tagged BSS count, .tbss and .tbss.cache do not")
            for caller, loaded, expected in (("state_schema", allocated, original + [bss]),
                                             ("payloadcheck", contents, original)):
                check(engine_part.part_ranges(text, "original", loaded) == expected and
                      engine_part.part_ranges(text, "enhanced", loaded) == enhanced,
                      f"{linker}: only the Enhanced owns the data under the Original's .tbss with {caller}'s ranges")
        folded = engine_part.elf_whole_frame_tables(d / "frames.o", d / "whole.o")
        tables = []
        for name in ("frames.o", "whole.o"):
            subprocess.run(["objcopy", "-O", "binary", "--only-section=.eh_frame", str(d / name), str(d / "table.bin")], check=True)
            tables.append((d / "table.bin").read_bytes())
        before, after = tables
        check(folded == 1 and len(after) == len(before) == 40 and after[:4] == (16).to_bytes(4, "little") and
              after[4:] == before[4:] and after[16:20] == bytes(4) and after[20:24] == (12).to_bytes(4, "little") and
              after[36:] == bytes(4),
              f"a call frame table's middle terminator joins the record before it, the last one stays ({folded})")
        check(engine_part.elf_whole_frame_tables(d / "main.c", d / "none.o") is None and not (d / "none.o").exists(),
              "a file that is no ELF object is left alone")
        parts = []
        for name, tag, number, entry in ENGINES:
            b = d / ("build" if name == "original" else "build/enhanced")  # as an XG_ENGINE=both build's folders are
            b.mkdir(parents=True)
            (b / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
            # (each engine's sources in its build's folder: the schema reads the compile units of the repository
            # and of the build it is given)
            (b / "game.c").write_text(GAME)
            (b / "inline.cpp").write_text(INLINE)
            subprocess.run(["cc", "-g", "-O0", "-fno-pie", f"-DENGINE={number}", f"-DENTRY={entry}", "-c",
                            str(b / "game.c"), "-o", "game.o"], cwd=b, check=True)
            subprocess.run(["c++", "-g", "-O0", "-fno-pie", "-c", str(b / "inline.cpp"), "-o", "inline.o"], cwd=b, check=True)
            subprocess.run(["c++", "-g", "-r", "-nostdlib", "-Wl,-d", "-Wl,--force-group-allocation", "-o", "raw.o",
                            "game.o", "inline.o"], cwd=b, check=True)
            part = b / f"engine-{name}.o"
            r = subprocess.run([sys.executable, str(ROOT / "tools/engine_part.py"), "part", "--entry", entry, "--tag", tag,
                                str(b / "raw.o"), str(part)], capture_output=True, text=True)
            check(r.returncode == 0 and part.is_file(), f"{name}: the part is made ({(r.stderr or r.stdout).strip()[:120]})")
            if not part.is_file():
                continue
            parts.append(part)
            seen = [line.split() for line in subprocess.run(["nm", str(part)], capture_output=True, text=True).stdout.splitlines()]
            globals_ = sorted(f[-1] for f in seen if len(f) >= 2 and f[-2] in "TDBRCWV")
            check(globals_ == [entry], f"{name}: the part's only global definition is its entry ({globals_})")
            unique = [f[-1] for f in seen if len(f) >= 2 and f[-2] == "u"]
            check(unique and all(u.endswith(f".xg{tag}") for u in unique), f"{name}: a unique name carries the part's tag ({unique})")
            check(any(f[-1] == f"__start_xg{tag}data_testmod" and f[-2] == "U" for f in seen if len(f) >= 2),
                  f"{name}: the module section's bounds are named for the part")
            wrong = subprocess.run([sys.executable, str(ROOT / "tools/engine_part.py"), "part", "--entry", "noSuchMain",
                                    "--tag", tag, str(b / "raw.o"), str(b / "wrong.o")], capture_output=True, text=True)
            check(wrong.returncode != 0 and "does not define its entry" in wrong.stderr and not (b / "wrong.o").exists(),
                  f"{name}: a part without its entry is refused")
        if len(parts) != 2:
            print(f"engine-part tests: FAIL ({len(failed)})")
            return 1
        exe = d / "build" / "xenogears"
        subprocess.run(["cc", "-g", "-O0", "-fno-pie", "-c", str(d / "main.c"), "-o", str(d / "main.o")], check=True)
        subprocess.run(["c++", "-g", "-no-pie", "-o", str(exe), str(d / "main.o"), *map(str, parts),
                        f"-Wl,-Map,{exe}.map"], cwd=d / "build", check=True)
        spans = map_spans(Path(f"{exe}.map").read_text())

        def bounds(part, section):
            for s in spans:
                if s.section == section and engine_part.is_part(s.obj, part):
                    return s.address, s.address + s.size
            return 0, 0

        lo, hi = bounds("original", ".tbss")
        start, end = bounds("enhanced", "xgedata_testmod")
        check(lo <= start < end <= hi,
              f"the Original's .tbss [{lo:#x}, {hi:#x}) covers the Enhanced's xgedata_testmod [{start:#x}, {end:#x})")
        out = {which: subprocess.run([str(exe), which], capture_output=True, text=True).stdout.strip()
               for which in ("first", "second", "both")}
        check(out["first"] == "engine 1 shared 100 data 8 bss 8 bumps 2", f"the first engine runs with its own data ({out['first']})")
        check(out["second"] == "engine 2 shared 200 data 12 bss 16 bumps 2", f"the second engine runs with its own data ({out['second']})")
        check(out["both"].splitlines() == [out["first"], out["second"]],
              "both in one run: each its own copy of an inline function's static")

        schemas = {}
        for name, tag, number, entry in ENGINES:
            b = d / ("build" if name == "original" else "build/enhanced")
            r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(b), "--source", str(d),
                                "--image", str(exe), "--part", name, "--ship", str(d / "build" / f"{name}.xgschema"), "--quiet"],
                               capture_output=True, text=True, cwd=ROOT)
            check(r.returncode == 0 and (b / "state_schema.json.gz").is_file(), f"{name}: its schema is read from the image "
                  f"({(r.stderr or r.stdout).strip()[-160:]})")
            if (b / "state_schema.json.gz").is_file():
                schemas[name] = json.loads(gzip.decompress((b / "state_schema.json.gz").read_bytes()))
        if len(schemas) == 2:
            first, second = schemas["original"], schemas["enhanced"]
            var = {n: {v["name"]: v for v in s["variables"]} for n, s in schemas.items()}
            check(first["image"] == second["image"], "one image: both schemas carry its identity")
            check(set(first["sections"]) == {"testmod.data", "testmod.bss"} == set(second["sections"]),
                  f"each schema has its module's sections under their plain names ({sorted(first['sections'])})")
            check(first["sections"]["testmod.data"] != second["sections"]["testmod.data"], "at each engine's own addresses")
            a, b_ = var["original"].get("D_80123456"), var["enhanced"].get("D_80123456")
            check(a and b_ and a["addr"] != b_["addr"] and a["retail"] == b_["retail"] == 0x80123456,
                  "a variable both have: one retail address, each engine's own")
            check(a and first["sections"]["testmod.data"][0] <= a["addr"] < first["sections"]["testmod.data"][1] and
                  b_ and second["sections"]["testmod.data"][0] <= b_["addr"] < second["sections"]["testmod.data"][1],
                  "each inside its own engine's module section")
            check("onlySecond" in var["enhanced"] and "onlySecond" not in var["original"],
                  "a variable only one engine has is in that engine's schema alone")
            check(var["original"].get("D_80123500", {}).get("size") == 8 and var["enhanced"].get("D_80123500", {}).get("size") == 16,
                  "a variable's size is its own engine's")
            names = {n: {row[0]: row[1] for row in s["symbols"]} for n, s in schemas.items()}
            check("firstMain" in names["original"] and "secondMain" not in names["original"] and
                  "secondMain" in names["enhanced"] and "firstMain" not in names["enhanced"],
                  "each schema names its own part's functions only")
            check("onlySecond" not in names["original"] and "onlySecond" in names["enhanced"] and
                  start <= names["enhanced"]["onlySecond"] < end,
                  "only the Enhanced's schema names onlySecond in its module data")
            check(all(sum(row[0] == "shared" for row in s["symbols"]) == 1 for s in schemas.values()),
                  "each schema names shared exactly once")
            check(names["original"].get("shared") != names["enhanced"].get("shared") and names["original"].get("shared"),
                  "a name both parts define: each engine's own address")
            check("main" not in names["original"] and "main" not in names["enhanced"], "the picking main is neither's")
        r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d / "build"), "--source", str(d),
                            "--image", str(exe), "--quiet"], capture_output=True, text=True, cwd=ROOT)
        check(r.returncode != 0 and "--part" in r.stderr, "an image with both engines read without --part is refused, saying so")
        r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d / "build"), "--source", str(d),
                            "--image", str(exe), "--part", "original", "--comp-dir", "/nowhere", "--quiet"],
                           capture_output=True, text=True, cwd=ROOT)
        check(r.returncode != 0 and "no compile unit" in r.stderr, "a folder nothing was compiled in is refused")
        (d / "build" / "xenogears.map").rename(d / "build" / "gone.map")
        r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d / "build"), "--source", str(d),
                            "--image", str(exe), "--part", "original", "--quiet"], capture_output=True, text=True, cwd=ROOT)
        check(r.returncode != 0 and "link map" in r.stderr, "without the image's link map --part is refused")
        check_windows(d, check, engine_part)
    print(f"engine-part tests: {'FAIL (' + str(len(failed)) + ')' if failed else 'ok'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
