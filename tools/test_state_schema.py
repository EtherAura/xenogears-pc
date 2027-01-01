#!/usr/bin/env python3
"""tools/state_schema.py on a small program built here with debug information (gates.sh: state-schema-tests).

A module "testmod" with one variable in xgdata_testmod and one in xgbss_testmod, a struct with
offset-tagged fields (m0_, m4_, m8 without a name), a PC-only field, a pointer and a function pointer, and a
splat label whose name is its retail address; a constant in the module's data (from a file of its own, as a
position-independent build's relocated constants land there). Checks the schema's variables, their retail
addresses and the report's counts, the image's identity (the same once the debug information is stripped);
the schema to hand out (--ship: packed, its exe the image's name) and its check (--verify: against the image,
stripped or not, and refused for another image, a wrong name or file offsets, absolute paths, damaged data
or JSON that is not an object); per-ABI schemas and damaged inputs in --verify-apk;
constant data longer than the game's limit for one range, in pieces;
an AArch64 object's location in a block of merged globals;
Clang DWARF 5 globals indexed into separate address tables;
under link-time optimisation, a static's own type whatever another file's static of its name is, and no thread's
variable among the symbols; clang's places in names (a lambda's) without this machine's paths; with MinGW, the same
program as a Windows (PE/COFF) executable."""
import gzip, json, os, re, shutil, struct, subprocess, sys, tempfile
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SOURCE = r"""
typedef struct { int m0_a; short m4_b; short m8; void* pcExtra; void (*m10_fn)(void); } Thing;
static void tick(void) {}
__attribute__((section("xgdata_testmod"), used)) Thing D_80123456 = {1, 2, 3, 0, tick};
__attribute__((section("xgbss_testmod"), used)) Thing pcOnlyThing;
int main(void) { return D_80123456.m0_a + pcOnlyThing.m4_b; }
"""
KONST = r"""
__attribute__((section("xgdata_testmod"), used)) const int D_80123500[2] = {7, 8};
"""
# A clang build (xg-htn.60.8): the generated data as bytes (gen.c, as tools/pc_link.py writes it), the game C's
# declarations of it in a header (THING from the compile command), and a type the C reaches only through one.
CLANG_HEADER = r"""
typedef struct { int m0_a; void* m8_p; } Holder;
typedef struct { short m0_x; short m2_y; } OnlyDeclared; /* nothing clang describes uses it */
#ifdef THING
extern Holder* D_80123600;
#endif
extern Holder D_80123700[2];
extern Holder* D_80123800[];
extern struct Missing* D_80123900;
extern char D_80123A00[4];
extern OnlyDeclared D_80123B00;
#ifdef ANON
extern struct { void* m0_p; } D_80123C00; /* no name to find its type by */
#endif
"""
CLANG_GAME = r"""
#include "thing.h"
static int use(Holder* h) { return h->m0_a; }
int main(void) {
    return use(D_80123600) + D_80123700[1].m0_a + (D_80123800[2] != 0) + (D_80123900 != 0) + D_80123A00[3]
        + D_80123B00.m2_y
#ifdef ANON
        + (D_80123C00.m0_p != 0)
#endif
        ;
}
"""
CLANG_GEN = r"""
#define D(name, n) __attribute__((section("xgdata_testmod"), used, aligned(16))) unsigned char name[n];
D(D_80123600, 8) D(D_80123700, 32) D(D_80123800, 24) D(D_80123900, 8) D(D_80123A00, 4) D(D_80123B00, 4)
D(D_80123C00, 8)
"""


def clang_checks(base: Path, check) -> None:
    """The clang path: GCC reads the declarations, the image's own types are used, the objects are cached, and
    without GCC (or a game C file GCC cannot compile, the compile commands, or a declared type the image lacks)
    the schema says its states cannot convert, and why."""
    import state_schema as ss
    import statecheck as sc
    d = base / "clang"
    (d / "inc").mkdir(parents=True)
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    (d / "inc" / "thing.h").write_text(CLANG_HEADER)
    (d / "game.c").write_text(CLANG_GAME)
    (d / "gen.c").write_text(CLANG_GEN)
    (d / "bad.c").write_text("#ifndef __clang__\n#error a file only clang compiles\n#endif\n")
    def link(*defines, unused_types=True):
        """game.c compiled as the Android build compiles the game C (port/cmake/game-modules.cmake), gen.c, the
        image; and the compile commands, with flags GCC must leave out. DWARF 4, each source by its full name,
        as CMake gives it (its unit is then this repository's)."""
        flags = ["-DTHING=1", *defines, f"-I{d / 'inc'}", "-std=gnu89", "-Wno-everything",
                 *(["-fno-eliminate-unused-debug-types"] if unused_types else []), "-O2"]
        subprocess.run(["clang", "-gdwarf-4", *flags, "-c", str(d / "game.c"), "-o", "game.o"], cwd=d, check=True)
        subprocess.run(["clang", "-gdwarf-4", "-c", str(d / "gen.c"), "-o", "gen.o"], cwd=d, check=True)
        subprocess.run(["clang", "-gdwarf-4", "-o", "xenogears", "game.o", "gen.o"], cwd=d, check=True)
        game = " ".join(["clang", "--target=x86_64-linux-gnu", "--sysroot=/no/such/sysroot", *flags, "-g", "-c",
                         "game.c", "-o", "CMakeFiles/game_testmod.dir/game.c.o"])
        entries = [{"directory": str(d), "command": game, "file": "game.c",
                    "output": "CMakeFiles/game_testmod.dir/game.c.o"},
                   {"directory": str(d), "arguments": ["clang", "-g", "-c", "gen.c"], "file": "gen.c",
                    "output": "CMakeFiles/gen_testmod.dir/gen.c.o"}]  # (not a game target's: not read)
        (d / "compile_commands.json").write_text(json.dumps(entries))
        return entries
    entries = link()

    def run(*extra):
        r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d), *extra],
                           capture_output=True, text=True)
        return r, (json.load(gzip.open(d / "state_schema.json.gz", "rt")) if r.returncode == 0 else {})

    out, schema = run("--ship", str(d / "xenogears.xgschema"))
    check(out.returncode == 0, f"clang: the tool runs ({out.stderr[-400:]})")
    check(schema.get("portable") is True and "portable_why" not in schema,
          f"clang: portable, with GCC's declarations ({schema.get('portable_why')})")
    T = schema["types"]
    v = {x["name"]: x for x in schema["variables"]}

    def t(name):
        return T.get(str(v[name]["tid"]), {})
    holder = T.get(str(t("D_80123600").get("to")), {})
    check(t("D_80123600").get("k") == "ptr" and holder.get("k") == "struct" and holder.get("size") == 16 and
          [(f["name"], f["off"]) for f in holder["fields"]] == [("m0_a", 0), ("m8_p", 8)],
          f"clang: a pointer to the header's struct, by the compile command's define ({t('D_80123600')}, {holder})")
    dies = ss.read_dies(d / "xenogears", d.resolve())
    key = t("D_80123600").get("to")
    check(int(key, 16) in dies and dies[int(key, 16)]["tag"] == "DW_TAG_structure_type",
          "clang: the struct is the image's own (an entry of its DWARF), not GCC's")
    a = t("D_80123700")
    check(a.get("k") == "arr" and a.get("n") == 2 and a.get("of") == key,
          f"clang: an array of the struct ({a})")
    a = t("D_80123800")
    check(a.get("k") == "arr" and a.get("n") == 3 and T.get(str(a.get("of")), {}).get("k") == "ptr",
          f"clang: an array declared without a size, of pointers: its count from the definition ({a})")
    check(t("D_80123900").get("k") == "ptr" and t("D_80123900").get("to") is None,
          f"clang: a pointer to a type the image lacks stays a pointer, to void ({t('D_80123900')})")
    b = t("D_80123A00")
    check(b.get("k") == "arr" and T.get(str(b.get("of")), {}).get("k") == "int", f"clang: bytes stay bytes ({b})")
    check([(f["name"], f["off"]) for f in t("D_80123B00").get("fields", [])] == [("m0_x", 0), ("m2_y", 2)],
          f"clang: a type reached only through a declaration (-fno-eliminate-unused-debug-types) ({t('D_80123B00')})")
    check(schema.get("retyped") == 5, f"clang: five retyped ({schema.get('retyped')})")
    check("1 game C files (1 compiled, 0 cached)" in out.stdout, "clang: the game C compiled once (not gen.c)")
    shipped = json.loads(sc.schema_text((d / "xenogears.xgschema").read_bytes()))
    check(shipped.get("portable") is True, "clang: the shipped schema says portable too")
    verify = [sys.executable, str(ROOT / "tools/state_schema.py"), "--verify", str(d / "xenogears.xgschema"),
              "--image", str(d / "xenogears"), "--portable"]
    check(subprocess.run(verify, capture_output=True).returncode == 0, "clang: --verify --portable passes")
    out, again = run()
    check("(0 compiled, 1 cached)" in out.stdout and again == schema, "clang: a relink reads the cached declarations")
    (d / "inc" / "thing.h").write_text(CLANG_HEADER + "\n")
    out, again = run()
    check("(1 compiled, 0 cached)" in out.stdout and again == schema, "clang: a header's change compiles it again")
    # without GCC, or a game C file it cannot compile, or the compile commands: portable false, and why
    out, bad = run("--gcc", str(d / "no-such-gcc"), "--ship", str(d / "xenogears.xgschema"))
    check(bad.get("portable") is False and "no GCC" in bad.get("portable_why", "") and "warning" in out.stderr,
          f"clang: no GCC: not portable, and why ({bad.get('portable_why')})")
    check(b"cannot convert" in subprocess.run(verify, capture_output=True).stderr,
          "clang: --verify --portable refuses a schema that says its states cannot convert")
    (d / "compile_commands.json").write_text(json.dumps(entries + [
        {"directory": str(d), "arguments": ["clang", "-c", "bad.c"], "file": "bad.c",
         "output": "CMakeFiles/game_testmod.dir/bad.c.o"}]))
    out, bad = run()
    check(bad.get("portable") is False and "bad.c" in bad.get("portable_why", "") and "only clang" in out.stderr,
          f"clang: a game C file GCC cannot compile is named ({bad.get('portable_why')})")
    link(unused_types=False)  # (clang leaves OnlyDeclared out: D_80123B00 would stay bytes)
    out, bad = run()
    check(bad.get("portable") is False and "D_80123B00: no typedef OnlyDeclared" in bad.get("portable_why", ""),
          f"clang: a declared type clang left out: not portable, and which ({bad.get('portable_why')})")
    link("-DANON=1")
    out, bad = run()
    check(bad.get("portable") is False and "D_80123C00: an anonymous struct" in bad.get("portable_why", ""),
          f"clang: a variable declared by an anonymous struct: not portable ({bad.get('portable_why')})")
    (d / "compile_commands.json").unlink()
    out, bad = run()
    check(bad.get("portable") is False and "compile_commands.json" in bad.get("portable_why", ""),
          f"clang: no compile commands: not portable ({bad.get('portable_why')})")


def shared_object_checks(base: Path, check) -> None:
    """A build whose objects a compile cache shares between checkouts (port/CMakeLists.txt XG_SHARED_OBJECTS): it names
    its sources from the build folder and that folder from the repository, and reads as one with full names does."""
    sys.path.insert(0, str(ROOT / "tools"))
    import state_schema as ss

    tree = (base / "a checkout").resolve()
    (tree / "include").mkdir(parents=True)
    (tree / "port/src").mkdir(parents=True)
    (tree / "include/kept.h").write_text("typedef struct { int a; } Kept;\nextern Kept kept;\n")
    (tree / "port/src/one.c").write_text('#include "kept.h"\nKept kept;\nint main(void) { return kept.a; }\n')
    read = {}
    for folder in ("build/pc/x", "build/pc/x/enhanced"):
        build = tree / folder
        build.mkdir(parents=True)
        up = "../" * (folder.count("/") + 1)
        for name, args in (("full", [f"-I{tree}/include", f"{tree}/port/src/one.c"]),
                           ("shared", [f"-I{up}include", f"{up}port/src/one.c", f"-fdebug-prefix-map={build}={folder}"])):
            subprocess.run(["cc", "-g", "-o", str(build / name), *args], cwd=build, check=True)
            with patch.object(ss, "ROOT", tree):
                dies = ss.read_dies(build / name, build, comp_dir=folder if name == "shared" else str(build))
                other = ss.read_dies(build / name, build, comp_dir="build/pc/other")
            check(not other, f"{folder} {name}: nothing for another folder's part")
            read[name] = sorted((d["tag"], str(d["attrs"].get("DW_AT_name")), d["attrs"].get("DW_AT_decl_file", ""))
                                for d in dies.values())
        check(any(row[1:] == ("kept", f"{tree}/include/kept.h") or row[1:] == ("kept", f"{tree}/port/src/one.c")
                  for row in read["full"]), f"{folder}: a variable by its file ({read['full']})")
        check(read["shared"] == read["full"], f"{folder}: a shared object's names are those of a full build "
                                              f"({read['shared']} against {read['full']})")


def heap_checks(base: Path, check) -> None:
    """PC_HEAP_ONE alone in a file and beside PC_HEAP_OF in another."""
    import state_schema as ss
    d = base / "heap"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    (d / "node.c").write_text("""
#define PC_HEAP_ONE(T, size) (size)
typedef struct Node { struct Node* m0_next; } Node;
__attribute__((section("xgdata_testmod"), used)) Node node;
int nodeSize(void) { return PC_HEAP_ONE(Node, sizeof(Node) + 8); }
""")
    (d / "mixed.c").write_text("""
#define PC_HEAP_OF(T, size) (size)
#define PC_HEAP_ONE(T, size) (size)
typedef struct { void* m0_a; void* m8_b; } Pair;
Pair pair;
int main(void) { return PC_HEAP_OF(Pair, 2 * sizeof(Pair)) + PC_HEAP_ONE(Pair, sizeof(Pair) + 8); }
""")
    subprocess.run(["cc", "-g", "-O0", "-o", str(d / "xenogears"), str(d / "node.c"), str(d / "mixed.c")],
                   check=True)
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"heap: the schema builds ({out.stdout[-800:]}{out.stderr[-800:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    heap = schema["heap_types"]
    tids = schema["type_names"]

    def entry(name):
        return heap.get(f"{ss.type_id(name):08x}")

    check(entry("Node[1]") == {"name": "Node[1]", "spec": {"tid": tids["Node"], "one": True}},
          f"heap: PC_HEAP_ONE alone records Node[1] ({heap})")
    check(entry("Node") is None, "heap: PC_HEAP_ONE alone does not record plain Node")
    check(entry("Pair") == {"name": "Pair", "spec": {"tid": tids["Pair"]}} and
          entry("Pair[1]") == {"name": "Pair[1]", "spec": {"tid": tids["Pair"], "one": True}},
          f"heap: PC_HEAP_OF and PC_HEAP_ONE in one file record both forms ({heap})")
    # The converter once declared its own SpriteTask. Looking up that smaller type instead
    # of the game's task silently removed the draw callback on a converted battle save.
    (d / "shadow.c").write_text("typedef struct { int value; } Pair; Pair privatePair;\n")
    for order in (("shadow.c", "mixed.c"), ("mixed.c", "shadow.c")):
        subprocess.run(["cc", "-g", "-O0", "-o", str(d / "xenogears"), str(d / "node.c"),
                        *(str(d / name) for name in order)], check=True)
        out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                             capture_output=True, text=True)
        check(out.returncode == 1 and "Pair" in out.stdout and "conflicting sizes" in out.stdout,
              f"heap: reject two different layouts for the same allocation type ({order}): {out.stdout[-400:]}")
    shutil.rmtree(d)  # (the other checks read the folder above as their source)


def bitfield_checks(base: Path, check) -> None:
    """A leading word, adjacent fields and a field starting in the next byte of the same word."""
    import state_schema as ss
    types = ss.Types({})
    image = ss.ImageTypes(types.dies, types, base)
    word = image.new("DW_TAG_base_type", {"DW_AT_byte_size": 4})
    member = {"DW_AT_type": word, "DW_AT_bit_size": 3, "DW_AT_bit_offset": 5}
    check(types.bit_offset(member) == 24 and types.bit_offset(dict(member, DW_AT_byte_size=1)) == 0,
          "legacy bitfields: the member's storage size takes precedence over its type's")
    check(types.bit_offset(dict(member, DW_AT_data_bit_offset=0)) == 0,
          "bitfields: even a zero DW_AT_data_bit_offset takes precedence over DW_AT_bit_offset")
    check(types.bit_offset({"DW_AT_bit_size": 3, "DW_AT_data_member_location": 4}) == 32 and
          types.bit_offset({"DW_AT_bit_size": 3}) == 0, "bitfields: without either offset, start at the member")

    def shape(offset):
        field = image.new("DW_TAG_member", dict(member, DW_AT_bit_offset=offset))
        return image.shape(image.new("DW_TAG_structure_type", {"DW_AT_name": "Flags"}, [field]))

    check(shape(5) != shape(4), "legacy bitfields: the bit offset distinguishes layouts of the same name")
    gcc, why = ss.host_gcc("gcc")
    if not gcc:
        print(f"state-schema tests: the legacy bitfield checks skipped ({why})")
        return
    d = base / "bitfields"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    src = d / "flags.c"
    src.write_text("""
struct Flags { unsigned int word; unsigned int first : 3, second : 5, later : 24; };
__attribute__((section("xgdata_testmod"), used)) struct Flags flags;
union View { unsigned int low : 3; unsigned int word; } view;
int main(void) { return flags.first + view.low; }
""")
    layouts = {}
    for version in (4, 5):
        exe = d / "xenogears"
        subprocess.run([gcc, f"-gdwarf-{version}", "-o", str(exe), str(src)], check=True)
        if version == 4:
            # GCC can use a legacy offset for the union even when the struct has absolute offsets.
            members = {m["attrs"]["DW_AT_name"]: m["attrs"] for m in ss.read_dies(exe, d).values()
                       if m["tag"] == "DW_TAG_member"}
            if not all("DW_AT_bit_offset" in members[n] and "DW_AT_data_bit_offset" not in members[n]
                       for n in ("first", "second")):
                print("state-schema tests: the legacy bitfield checks skipped (no legacy DW_AT_bit_offset on the pair)")
                return
        out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                             capture_output=True, text=True)
        check(out.returncode == 0, f"DWARF {version} bitfields: the tool runs ({out.stderr[-400:]})")
        schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
        fields = schema["types"][schema["type_names"]["Flags"]]["fields"]
        layouts[version] = [(f["bit"], f["bits"], f["off"]) for f in fields if "bits" in f]
        low = schema["types"][schema["type_names"]["View"]]["fields"][0]
        check((low["bit"], low["bits"], low["off"]) == (0, 3, 0), f"DWARF {version}: union bitfield ({low})")
    check(layouts[4] == layouts[5] == [(32, 3, 4), (35, 5, 4), (40, 24, 5)],
          f"bitfields (bit, bits, off) by DWARF version: {layouts}")


def addrx_checks(base: Path, check) -> None:
    """Clang DWARF 5: the same address index in two units names two different definitions."""
    import state_schema as ss
    d = base / "addrx"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    exe = d / "xenogears"
    entries = []
    names = ("savedNode", "otherNode")
    for name, fn in zip(names, ("main", "otherValue")):
        src = d / (name + ".c")
        src.write_text(f"""
typedef struct {{ int m0_n; void* m8_p; }} Node;
__attribute__((section("xgdata_testmod"), used)) Node {name} = {{1, 0}};
int {fn}(void) {{ return {name}.m0_n; }}
""")
        args = ["clang", "-gdwarf-5", "-c", str(src), "-o", name + ".o"]
        subprocess.run(args, cwd=d, check=True)
        entries.append({"directory": str(d), "arguments": args, "file": str(src),
                        "output": f"CMakeFiles/game_testmod.dir/{src.name}.o"})
    (d / "compile_commands.json").write_text(json.dumps(entries))
    subprocess.run(["clang", "-o", str(exe), *(n + ".o" for n in names)], cwd=d, check=True)
    info = subprocess.check_output([ss.dwarfdump(), "--debug-info", str(exe)], text=True)
    units = [u for u in info.split("DW_TAG_compile_unit") if any(f'("{n}")' in u for n in names)]
    bases = [re.findall(r"DW_AT_addr_base\s+\((0x[0-9a-f]+)\)", u) for u in units]
    indices = [re.findall(r"DW_AT_location\s+\(DW_OP_addrx (0x[0-9a-f]+)\)", u) for u in units]
    check(len(units) == 2 and all(len(b) == 1 for b in bases) and bases[0] != bases[1],
          f"DWARF 5: two units with distinct address table bases ({bases})")
    check(len(indices[0]) == 1 and indices[0] == indices[1],
          f"DWARF 5: both definitions use the same DW_OP_addrx index ({indices})")
    nm = subprocess.check_output(["nm", "-S", "--defined-only", str(exe)], text=True)
    symbols = {n: (int(a, 16), int(s, 16)) for a, s, n in re.findall(r"^([0-9a-f]+) ([0-9a-f]+) \S (\S+)$", nm, re.M)}
    check(len({symbols[n][0] for n in names if n in symbols}) == 2, "DWARF 5: the globals have distinct addresses")
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"DWARF 5: the tool runs ({out.stderr[-400:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    check(schema.get("portable") is True, f"DWARF 5: portable ({schema.get('portable_why')})")
    variables = {v["name"]: v for v in schema["variables"]}
    for name in names:
        v = variables.get(name, {})
        check(v.get("module") == "testmod" and (v.get("addr"), v.get("size")) == symbols[name],
              f"DWARF 5: {name} in testmod at nm's address and size {symbols[name]} ({v})")
        t = schema["types"].get(v["tid"], {})
        check(t.get("k") == "struct" and any(f["name"] == "m8_p" and schema["types"][f["type"]]["k"] == "ptr"
                                             for f in t["fields"]), f"DWARF 5: {name}'s pointer field ({t})")
    functions = {f["name"]: f["addr"] for f in schema["functions"]}
    check(all(functions.get(n) == symbols[n][0] for n in ("main", "otherValue")),
          "DWARF 5: the functions' low PCs are nm's addresses")

    # A missing table is fatal only for a unit we read (comp_dir selects one engine under --part).
    bad = d / "no-table"
    subprocess.run(["objcopy", "--remove-section=.debug_addr", str(exe), str(bad)], check=True)
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--image", str(bad),
                          "--source", str(d)], capture_output=True, text=True)
    check(out.returncode == 1 and f"state_schema: {bad}: DIE " in out.stderr and "DW_OP_addrx" in out.stderr
          and ".debug_addr" in out.stderr, f"DWARF 5: missing table diagnosed ({out.stderr[-400:]})")
    check(not ss.read_dies(bad, d, comp_dir=str(d / "other")), "DWARF 5: another part's units are skipped")

    # A merged global's offset is added to the address, never to the index.
    tables = {8: [100, 200], 32: [300]}
    loc = ss.parse_value("DW_OP_addrx 0x1, DW_OP_plus_uconst 0x18")
    check(ss.resolve_addrx(exe, 1, tables, 8, loc) == ("addr", 200 + 0x18), "DWARF 5: a merged global")
    for addr_base, why in ((None, "no DW_AT_addr_base"), (9, "no .debug_addr"), (32, "index out of range")):
        try:
            ss.resolve_addrx(exe, 1, tables, addr_base, loc)
        except SystemExit as e:
            check(f"state_schema: {exe}: DIE 0x1: DW_OP_addrx" in str(e) and why in str(e),
                  f"DWARF 5: the error names the image, entry and problem ({e})")
        else:
            check(False, f"DWARF 5: unresolved index accepted ({why})")


def whole_checks(base: Path, check) -> None:
    """Clang stores a static that only ever holds two values as which of the two, and takes a struct apart: such a
    build's states would come without them, so it says that they convert to no other build. With the build's own
    switch (port/CMakeLists.txt) each variable is whole at its address."""
    d = base / "whole"
    (d / "src").mkdir(parents=True)
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    src = d / "src/flags.c"
    src.write_text("""
__attribute__((section("xgdata_testmod"))) static int waiting;
__attribute__((section("xgdata_testmod"))) static int pace = 3;
__attribute__((section("xgdata_testmod"))) static struct { int m0_a, m4_b[4]; } carry;
__attribute__((section("xgdata_testmod"), used)) int plain = 7;
__attribute__((noinline)) int ask(int v) { __asm__ volatile("" : "+r"(v)); return v; }
__attribute__((noinline)) void set(int v) {
    int* local_ptr = &plain;
    if (v) waiting = 5;
    if (v > 3) pace = 9;
    carry.m0_a = v;
    carry.m4_b[2] = v * 2;
    ask(*local_ptr);
}
int main(int c, char** v) { (void)v; set(ask(c)); return ask(waiting) + pace + carry.m0_a + carry.m4_b[2] + plain; }
""")
    # GCC emits DW_OP_addr ..., DW_OP_stack_value for local_ptr: a constant address, never a torn static.
    subprocess.run(["gcc", "-g", "-O2", "-c", str(src), "-o", "flags.o"], cwd=d, check=True)
    subprocess.run(["gcc", "-o", "xenogears", "flags.o"], cwd=d, check=True)
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"whole variables (gcc): the tool runs ({out.stderr[-400:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    check(schema.get("portable") is True,
          f"whole variables (gcc): a local pointer to a static does not mark the schema non-portable ({schema.get('portable_why', '')})")
    switch = "-fkeep-persistent-storage-variables"
    if subprocess.run(["clang", switch, "-c", str(src), "-o", str(d / "probe.o")], capture_output=True).returncode:
        print(f"state-schema tests: the whole variables' checks skipped (this clang has no {switch})")
        return
    for flags in ([], [switch]):
        args = ["clang", "-g", "-O2", *flags, "-c", str(src), "-o", "flags.o"]
        subprocess.run(args, cwd=d, check=True)
        (d / "compile_commands.json").write_text(json.dumps([
            {"directory": str(d), "arguments": args, "file": str(src), "output": "CMakeFiles/game_testmod.dir/flags.c.o"}]))
        subprocess.run(["clang", "-o", "xenogears", "flags.o"], cwd=d, check=True)
        out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                             capture_output=True, text=True)
        check(out.returncode == 0, f"whole variables: the tool runs ({out.stderr[-400:]})")
        schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
        why, have = schema.get("portable_why", ""), {v["name"]: v for v in schema["variables"]}
        if not flags:
            check(schema.get("portable") is False and "3 variables" in why and "carry, pace, waiting" in why and switch in why
                  and why in out.stderr, f"whole variables: a build that takes three apart names them ({why})")
            check("plain" in have and not {"waiting", "pace", "carry"} & set(have), f"whole variables: ({sorted(have)})")
            continue
        nm = subprocess.check_output(["nm", "-S", "--defined-only", str(d / "xenogears")], text=True)
        places = {n: (int(a, 16), int(s, 16)) for a, s, n in re.findall(r"^([0-9a-f]+) ([0-9a-f]+) \S (\S+)$", nm, re.M)}
        check(schema.get("portable") is True, f"whole variables: with the switch its states convert ({why})")
        for name, size in (("waiting", 4), ("pace", 4), ("carry", 20), ("plain", 4)):
            v = have.get(name, {})
            check(v.get("module") == "testmod" and (v.get("addr"), v.get("size")) == places.get(name) == (v.get("addr"), size),
                  f"whole variables: {name} at nm's address and size {places.get(name)} ({v})")


# The state rules' macros (include/pc_state.h; docs/CANONICAL_STATES.md 17.2), as the scan reads them: a file of a
# host part (port/src/system/hw.c: its part "hw" from savestate.c's list) and one of game data.
RULES_HW = r"""
#define PC_STATE_TAG_WAS(rev, tag, old)
#define PC_STATE_FN_WAS(rev, fn, old)
#define PC_STATE_VAR_WAS(rev, var, old)
#define PC_STATE_VAR_DEFAULT(var, value)
static int newTag;
void hwStateIo(void* s) { (void)s; newTag++; }
PC_STATE_TAG_WAS(2, "hw.newTag", "hw.oldTag")
static void tick(void) {}
void (*hwTick)(void) = tick;
PC_STATE_FN_WAS(2, tick, "tock")
"""
RULES_GAME = r"""
#define PC_STATE_REVISION 2
#define PC_STATE_WAS(rev, T, member, old)
#define PC_STATE_VAR_WAS(rev, var, old)
#define PC_STATE_TYPE_WAS(rev, T, old)
#define PC_STATE_VALUES(rev, T, member, map)
#define PC_STATE_VAR_VALUES(rev, var, map)
#define PC_STATE_RESET(rev, T, member)
#define PC_STATE_VAR_RESET(rev, var)
#define PC_STATE_REMOVED(rev, T, value, names)
#define PC_STATE_VAR_REMOVED(rev, value, identities)
#define PC_STATE_DEFAULT(T, member, value)
#define PC_STATE_VAR_DEFAULT(var, value)
#define PC_STATE_HASHES(T, member)
typedef struct Thing {
    int m0_a;
    short m4_b;
    unsigned char m6_flags : 3;
    struct { short pcLevel; int pcKind; } m8_in;
    union { int pcWord; short pcHalf[2]; } m10_u;
    unsigned char m14_kinds[4];
} Thing;
PC_STATE_WAS(2, Thing, m4_b, "m2_b")
PC_STATE_WAS(2, Thing, m8_in.pcLevel, "pcLvl")
PC_STATE_WAS(2, Thing, m10_u.pcHalf, "pcPair")
PC_STATE_VALUES(2, Thing, m6_flags, ((0, 7), (1, 3)))
PC_STATE_VALUES(2, Thing, m14_kinds, ((0x10, 0x20), (-0, 1)))
PC_STATE_RESET(1, Thing, m8_in.pcKind)
PC_STATE_REMOVED(2, Thing, -1, ("m18_gone", "+1c"))
PC_STATE_DEFAULT(Thing, m8_in.pcKind, 5)
PC_STATE_HASHES(Thing, m0_a)
PC_STATE_TYPE_WAS(2, Thing, "OldThing")
__attribute__((section("xgdata_testmod"), used)) Thing D_80123456;
__attribute__((section("xgdata_testmod"), used)) int pcCount = 1;
PC_STATE_VAR_WAS(2, pcCount, "pcTally")
PC_STATE_VAR_VALUES(2, pcCount, ((1, 2)))
PC_STATE_VAR_RESET(2, D_80123456)
PC_STATE_VAR_REMOVED(1, 9, ("testmod:80123500", "testmod:pc:pcOldCount"))
PC_STATE_VAR_DEFAULT(pcCount, 1)
int main(void) { return D_80123456.m0_a + pcCount; }
"""
# Function signatures (xg-89ft.63): the game's function pointer types and functions, built with LTO (each function's
# out-of-line copy then names its prototype by its abstract origin) as gnu89 (an unprototyped `int (*)()`, a K&R
# definition), each field's expected signature
SIG_GAME = r"""
typedef struct Actor { int m0_hp; } Actor;
typedef struct { short m0_x; } Anon;
typedef enum { KIND_A, KIND_B } Kind;
typedef enum { SKIND_NEG = -1, SKIND_POS } SKind;
typedef void (*Callback)(Actor*, int);
int say(const char* fmt, ...);
void hit(Actor* a, int n);
void run(void (*cb)(Anon*), unsigned char k);
int sum(int (*rows)[4]);
double scale(float f, Kind k, SKind s);
int knr();
static int inlined(const Actor* a) { return a->m0_hp * 3; }
typedef struct {
    Callback m0_hit; int (*m8_old)(); void (*m10_run)(void (*)(Anon*), unsigned char); int (*m18_sum)(int (*)[4]);
    double (*m20_scale)(float, Kind, SKind); int (*m28_say)(const char*, ...); int (*m30_inlined)(const Actor*);
    int (*m38_knr)();
} Table;
__attribute__((section("xgdata_testmod"), used)) Table D_80124000 = {hit, 0, run, sum, scale, say, inlined, knr};
int main(int argc, char** argv) {
    Actor a = {argc};
    hit(&a, inlined(&a));
    return D_80124000.m30_inlined(&a) + inlined(&a) + knr(argc);
}
"""
SIG_LIB = r"""
#include <stdarg.h>
#include <stdio.h>
typedef struct Actor { int m0_hp; } Actor;
typedef struct { short m0_x; } Anon;
typedef enum { KIND_A, KIND_B } Kind;
typedef enum { SKIND_NEG = -1, SKIND_POS } SKind;
int say(const char* fmt, ...) { va_list ap; va_start(ap, fmt); int r = vprintf(fmt, ap); va_end(ap); return r; }
void hit(Actor* a, int n) { a->m0_hp -= n; }
void run(void (*cb)(Anon*), unsigned char k) { Anon x = {k}; cb(&x); }
int sum(int (*rows)[4]) { return rows[0][0] + rows[0][3]; }
double scale(float f, Kind k, SKind s) { return f * k * s; }
int knr(a) int a; { return a + 1; }
"""
SIG_WANT = {  # field: its type's signature, and the function it holds
    "m0_hit": ("v(ps:Actor;,i4)", "hit"), "m8_old": ("i4(?)", None), "m10_run": ("v(pFv(ps:Anon;),u1)", "run"),
    "m18_sum": ("i4(pa4i4)", "sum"), "m20_scale": ("f8(f4,u4,i4)", "scale"), "m28_say": ("i4(pi1,...)", "say"),
    "m30_inlined": ("i4(ps:Actor;)", "inlined"), "m38_knr": ("i4(?)", "knr"),
}


def sig_checks(base: Path, check) -> None:
    """Function signatures: each function pointer type's (typedefs and qualifiers looked through, a struct by its tag
    or its typedef, an enum by its sign, a pointer to an array or a function, varargs, no prototype) and each
    function's, the same text for one prototype; with LTO, a function's from its abstract origin."""
    import state_schema as ss
    d = base / "sigs"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    (d / "game.c").write_text(SIG_GAME)
    (d / "lib.c").write_text(SIG_LIB)
    cmd = ["cc", "-g", "-O2", "-std=gnu89", "-w", "-o", str(d / "xenogears"), str(d / "game.c"), str(d / "lib.c")]
    lto = subprocess.run(cmd[:2] + ["-flto"] + cmd[2:], capture_output=True).returncode == 0
    if not lto:
        print("state-schema tests: signatures without LTO (cc -flto failed)")
        subprocess.run(cmd, check=True)
    r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                       capture_output=True, text=True)
    check(r.returncode == 0, f"signatures: the schema builds ({r.stdout[-800:]}{r.stderr[-800:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    T = schema["types"]
    table = T[next(v["tid"] for v in schema["variables"] if v["name"] == "D_80124000")]
    fns = {f["name"]: f.get("sig") for f in schema["functions"]}
    check(schema.get("signatures") == 1, f"signatures: the schema's format ({schema.get('signatures')})")
    for field in table["fields"]:
        sig, fn = SIG_WANT[field["name"]]
        check(T[field["type"]].get("sig") == sig and (fn is None or fns.get(fn) == sig),
              f"signatures: {field['name']} is {sig} ({T[field['type']].get('sig')}), and {fn}'s ({fns.get(fn)})")
    check(fns.get("main") == "i4(i4,ppi1)", f"signatures: main's ({fns.get('main')})")
    check(isinstance(schema.get("symbol_sigs"), dict) and
          all(isinstance(k, str) and isinstance(v, str) for k, v in schema["symbol_sigs"].items()),
          f"signatures: those of code known by its symbols alone, by name ({schema.get('symbol_sigs')})")
    if lto:
        dies = ss.read_dies(d / "xenogears", d.resolve())
        origins = {dies[d_["attrs"]["DW_AT_abstract_origin"]]["attrs"].get("DW_AT_name") for d_ in dies.values()
                   if d_["tag"] == "DW_TAG_subprogram" and "DW_AT_low_pc" in d_["attrs"] and
                   d_["attrs"].get("DW_AT_abstract_origin") in dies}
        check({"inlined", "hit"} <= origins, f"signatures: LTO's functions name their abstract origins ({origins})")
    check(all(ss.CLONE_NAME.search(n) for n in ("f.isra.0", "f.constprop.1", "f.part.0", "f.cold", "f.specialized.2",
                                                 "f.constprop.0.isra.0")) and
          not any(ss.CLONE_NAME.search(n) for n in ("f", "f.lto_priv.0", "f.llvm.123", "isra_count")),
          "signatures: a compiler's copies of a function, by their symbols")
    shutil.rmtree(d)


RULES_BAD = [  # each one alone: what the gate refuses, and what it says
    ("PC_STATE_SOMEDAY(2, Thing, m0_a)", "not a state macro this tool knows"),
    ("PC_STATE_WAS(2, Thing, m0_a)", "3 arguments, it takes 4"),
    ("PC_STATE_WAS(3, Thing, m0_a, \"pcA\")", "revision 3 is not from 1"),
    ("PC_STATE_WAS(2, Thing, pcNope, \"pcA\")", "Thing has no member pcNope"),
    ("PC_STATE_WAS(2, Thing, m0_a, \"m4_old\")", "the old key +4 is a member of Thing"),
    ("PC_STATE_WAS(2, Nothing, m0_a, \"pcA\")", "no struct or union Nothing"),
    ("PC_STATE_VALUES(2, Thing, m6_flags, ((0, 8)))", "does not fit 0..7"),
    ("PC_STATE_VALUES(2, Thing, m8_in, ((0, 1)))", "not an integer member"),
    ("PC_STATE_VALUES(2, Thing, m0_a, ((0, NAME)))", "integer literals"),
    ("PC_STATE_DEFAULT(Thing, m14_kinds, 256)", "does not fit 0..255"),
    ("PC_STATE_VAR_WAS(2, pcCount, \"main:pc:a:b:c\")", "is not one"),
    ("PC_STATE_VAR_WAS(2, pcCount, \"pcOther\")", "two renames of one thing at one revision"),
    ("PC_STATE_VAR_WAS(2, pcCount, \"testmod:80123456\")", "a variable of this build"),
    ("PC_STATE_VAR_WAS(2, D_80123456, \"x\")", "is a retail address"),
    ("PC_STATE_TYPE_WAS(2, Thing, \"Thing\")", "the old name Thing"),
    ("PC_STATE_REMOVED(2, Thing, 0, (\"m0_a\"))", "Thing still has +0"),
    ("PC_STATE_VAR_REMOVED(2, 0, (\"testmod:pc:pcCount\"))", "is a variable of this build"),
    ("PC_STATE_HASHES(Thing, m4_b)", "32-bit integer member"),
    ("PC_STATE_WAS(2, Thing, m0_a, \"m2_b\")", "old name of two things"),
    ("PC_STATE_WAS(2, Thing, m8_in.pcLevel, \"pcLevel2\")", "two renames of one thing at one revision"),
]


def rules_checks(base: Path, check) -> None:
    """The state rules' macros: each kind read into the schema with its target resolved (a member through an
    unnamed struct, a union's view by name, a bitfield, an integer array, a variable, a type, a function, a host
    part's tag), and each kind of mistake refused (the gate fails, naming it)."""
    d = base / "rules"
    (d / "port/src/system").mkdir(parents=True)
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    (d / "game.c").write_text(RULES_GAME)
    (d / "port/src/system/hw.c").write_text(RULES_HW)

    def run(extra=""):
        # (under #if 0: the compiler leaves a broken use out, the scan reads the text)
        (d / "game.c").write_text(RULES_GAME.replace("int main(void)", f"#if 0\n{extra}\n#endif\nint main(void)"
                                                     if extra else "int main(void)"))
        subprocess.run(["cc", "-g", "-O0", "-w", "-o", str(d / "xenogears"), str(d / "game.c"),
                        str(d / "port/src/system/hw.c")], check=True)
        return subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                              capture_output=True, text=True)

    r = run()
    check(r.returncode == 0, f"rules: the schema builds ({r.stdout[-1500:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    rules = schema["rules"]
    check(rules["language"] == 1 and rules["revision"] == 2 and len(rules["list"]) == 17,
          f"rules: the language, the revision, every rule ({len(rules['list'])})")
    T = schema["types"]
    by = {}
    for x in rules["list"]:
        by.setdefault((x["kind"], x.get("member") or x.get("var") or x.get("typename") or x.get("tag") or x.get("fn") or
                       tuple(x.get("fields") or x.get("vars") or ())), x)
    w = by[("was", "m4_b")]
    check(w["field"] == "+4" and w["old"] == "+2" and w["rev"] == 2 and w["type"] == "Thing" and
          all(T[t]["name"] == "Thing" for t in w["tids"]) and w["at"].endswith("game.c:23"),
          f"a member's rename by its offset tags, the type's entries, where it is ({w})")
    w = by[("was", "m8_in.pcLevel")]
    check(w["field"] == "pc:pcLevel" and w["old"] == "pc:pcLvl" and all(T[t]["k"] == "struct" and
          [f["name"] for f in T[t]["fields"]] == ["pcLevel", "pcKind"] for t in w["tids"]),
          f"a member through an unnamed struct: the unnamed struct's entries ({w})")
    w = by[("was", "m10_u.pcHalf")]
    check(w["field"] == "pcHalf" and w["old"] == "pcPair" and all(T[t]["k"] == "union" for t in w["tids"]),
          f"a union's view, by its name ({w})")
    check(by[("values", "m6_flags")]["map"] == [[0, 7], [1, 3]] and by[("values", "m14_kinds")]["map"] == [[16, 32], [0, 1]],
          "values rules on a bitfield and an integer array (hex, -0)")
    check(by[("reset", "m8_in.pcKind")]["rev"] == 1 and by[("default", "m8_in.pcKind")]["value"] == 5 and
          "rev" not in by[("default", "m8_in.pcKind")], "a reset rule; a default (no revision: the reader's own)")
    rm = by[("removed", ("+18", "+1c"))]
    check(rm["value"] == -1 and rm["tids"] == w["tids"] or rm["type"] == "Thing", f"removed members, by keys ({rm})")
    check(by[("hashes", "m0_a")]["field"] == "+0" and by[("was", "Thing")]["old"] == "OldThing",
          "type hashes; a type's rename")
    v = by[("was", "testmod:pc:pcCount")]
    check(v["old"] == "testmod:pc:pcTally" and v["name"] == "pcCount", f"a variable's rename by an old name ({v})")
    check(by[("values", "testmod:pc:pcCount")]["map"] == [[1, 2]] and by[("reset", "testmod:80123456")]["rev"] == 2
          and by[("default", "testmod:pc:pcCount")]["value"] == 1 and
          by[("removed", ("testmod:80123500", "testmod:pc:pcOldCount"))]["value"] == 9,
          "a variable's values, reset, default; removed variables by identity")
    check(by[("was", "hw.newTag")]["old"] == "hw.oldTag" and by[("was", "tick")]["old"] == "tock",
          "a host part's tag and a function renamed")
    for macro, says in RULES_BAD:
        r = run(macro)
        check(r.returncode == 1 and says in r.stdout, f"the gate refuses {macro}: {says!r} ({r.stdout[-700:]})")
    (d / "game.c").write_text(RULES_GAME.replace("#define PC_STATE_REVISION 2", ""))
    subprocess.run(["cc", "-g", "-O0", "-w", "-o", str(d / "xenogears"), str(d / "game.c"),
                    str(d / "port/src/system/hw.c")], check=True)
    r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                       capture_output=True, text=True)
    check(r.returncode == 1 and "is not from 1 to PC_STATE_REVISION (0)" in r.stdout,
          "without PC_STATE_REVISION every history rule is refused")
    shutil.rmtree(d)  # (the other checks read the folder above as their source)


# A static's name in two files, under link-time optimisation (xg-89ft.89): Battling's static u8 names[2][8] in a
# module and another file's static const char* names[2], whose abstract entry (no location) once retyped the first
# as two pointers; generated bytes a global's extern declaration retypes still; a thread's variable, whose nm value
# is an offset into each thread's block and no address (8be79e5e: disc.c's lastError at 0).
STATICS = {
    "arena.c": """__attribute__((section("xgdata_testmod"), used)) static unsigned char names[2][8] = {"PLAYER1", "PLAYER2"};
unsigned char* arenaName(int i) { return names[i & 1]; }
""",
    "sections.c": """static const char* names[2] = {"on", "off"};
const char* offOn(int i) { return names[i & 1]; }
_Thread_local int threadOwn = 3;
""",
    "gen.c": """__attribute__((section("xgdata_testmod"), used)) unsigned char D_80123600[16];
""",
    "main.c": """typedef struct { void* m0_p; void* m8_q; } Pair;
extern Pair D_80123600;
extern _Thread_local int threadOwn;
unsigned char* arenaName(int i);
const char* offOn(int i);
int main(int c, char** v) { (void)v; return arenaName(c)[0] + offOn(c)[0] + threadOwn + (D_80123600.m0_p != 0); }
""",
}


def statics_checks(base: Path, check) -> None:
    d = base / "statics"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    for name, text in STATICS.items():
        (d / name).write_text(text)
    # (absolute source paths, as a build's: a compile unit of another folder is not the repository's)
    if subprocess.run(["cc", "-g", "-O2", "-flto", "-o", str(d / "xenogears"), *(str(d / n) for n in STATICS)],
                      capture_output=True).returncode:
        print("state-schema tests: the link-time optimisation checks skipped (cc -flto failed)")
        return
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d), "--quiet"],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"LTO: the tool runs ({out.stderr[-300:]})")
    s = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    v = {x["name"]: x for x in s["variables"]}
    t = s["types"].get(v.get("names", {}).get("tid"), {})
    inner = s["types"].get(t.get("of"), {})
    check(t.get("k") == "arr" and t.get("n") == 2 and inner.get("k") == "arr" and inner.get("n") == 8 and
          s["types"].get(inner.get("of"), {}).get("k") == "int",
          f"LTO: a static keeps its own type, not another file's static's of that name ({t}, {inner})")
    g = s["types"].get(v.get("D_80123600", {}).get("tid"), {})
    check(g.get("k") == "struct" and [f["name"] for f in g.get("fields", [])] == ["m0_p", "m8_q"],
          f"LTO: generated bytes retyped by a global's extern declaration ({g})")
    check(not any(r[0].startswith("threadOwn") for r in s["symbols"]),
          "a thread's variable is no symbol of the image (its value an offset into each thread's block)")


# A global's name shared by entries that declare nothing (xg-htn.60.9): an optimized-out local of another file (no
# location, no DW_AT_declaration: GCC's port/src/gpu local 'names' once made Battling's names two pointers) and
# another file's static of the same size and another type. Neither retypes the global: generated bytes and a 64-bit
# integer keep their own definitions' types; D_80123740, which main.c declares extern, is retyped by that alone.
SHADOWS = {
    "gen.c": """__attribute__((section("xgdata_testmod"), used)) unsigned char D_80123700[16];
__attribute__((section("xgdata_testmod"), used)) unsigned long long D_80123720;
__attribute__((section("xgdata_testmod"), used)) unsigned char D_80123740[16];
""",
    "gpu.c": """typedef struct { void* m0_p; void* m8_q; } Pair;
__attribute__((noinline)) int gpuDraw(int c) {
    Pair D_80123700;  /* optimized out: no location */
    void* D_80123720;
    void* D_80123740[2];
    (void)D_80123700; (void)D_80123720; (void)D_80123740;
    return c + 1;
}
""",
    "sections.c": """static const char* D_80123700[2] = {"on", "off"};
static double D_80123720 = 2.5;
__attribute__((noinline)) const char* offOn(int i) { return D_80123700[i & 1]; }
__attribute__((noinline)) double half(int i) { return D_80123720 * i; }
""",
    "main.c": """typedef struct { void* m0_p; void* m8_q; } Pair;
extern Pair D_80123740;
extern unsigned char D_80123700[16];
extern unsigned long long D_80123720;
int gpuDraw(int c);
const char* offOn(int i);
double half(int i);
int main(int c, char** v) {
    (void)v;
    return gpuDraw(c) + offOn(c)[0] + (int)half(c) + D_80123700[c & 15] + (int)D_80123720 + (D_80123740.m0_p != 0);
}
""",
}


def shadows_checks(base: Path, check) -> None:
    d = base / "shadows"
    d.mkdir()
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    for name, text in SHADOWS.items():
        (d / name).write_text(text)
    if subprocess.run(["cc", "-g", "-O2", "-flto", "-o", str(d / "xenogears"), *(str(d / n) for n in SHADOWS)],
                      capture_output=True).returncode:
        print("state-schema tests: the shadowed-name checks skipped (cc -flto failed)")
        return
    out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d), "--quiet"],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"shadows: the tool runs ({out.stderr[-300:]})")
    s = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    v = {x["name"]: x for x in s["variables"] if x.get("module") == "testmod"}
    b = s["types"].get(v.get("D_80123700", {}).get("tid"), {})
    check(b.get("k") == "arr" and b.get("n") == 16 and s["types"].get(b.get("of"), {}).get("k") == "int",
          f"shadows: generated bytes keep their type, not an optimized-out local's or another file's static's ({b})")
    w = s["types"].get(v.get("D_80123720", {}).get("tid"), {})
    check(w.get("k") == "int",
          f"shadows: a 64-bit global keeps its type, not a pointer local's or a static double's ({w})")
    g = s["types"].get(v.get("D_80123740", {}).get("tid"), {})
    check(g.get("k") == "struct" and [f["name"] for f in g.get("fields", [])] == ["m0_p", "m8_q"],
          f"shadows: generated bytes still retyped by their extern declaration ({g})")


def converter_name_checks(base, check):
    """The converter's literals and the parts' current tags cannot silently outgrow the size checks."""
    import contextlib, io, zipfile
    import state_schema as ss
    import state_trusted_schemas as trusted
    src = ROOT / "port/src"
    convert = (src / "system/stateconvert.c").read_text()
    named = set(re.findall(r'stateSchemaVarNamed\([^,]+,\s*"(\w+)"', convert))
    check(named == set(ss.CONVERTER_GAME), f"converter's game variables: {named}")
    regions = re.search(r'REGIONS\[\d+\] = \{([^}]+)\}', convert)
    check(regions and set(re.findall(r'"(\w+)"', regions[1])) == set(ss.CONVERTER_REGIONS),
          "converter's address regions")
    expected = {(file, var) for (_, file), sizes in ss.CONVERTER_PARTS.items()
                for names in sizes.values() for var in names.split()}
    parts = {p: f for p, f in ss.CONVERTER_PARTS}
    tables = convert.split("fixedWindowTables[] = {", 1)[1].split("};", 1)[0]
    windows = re.findall(r'\{\s*"(\w+)",\s*"(\w+)"', tables)
    prefixes = convert.split("savedPrefixes[] = {", 1)[1].split("};", 1)[0]
    windows += re.findall(r'SAVED_PREFIX\("(\w+)", "\w+", "(\w+)"\)', prefixes)
    check({f"{p}.{v}" for p, v in windows} == ss.CONVERTER_TABLES, "converter's window tables")
    found = {(parts[p], v) for p, v in windows}
    found.update(re.findall(r'stateSchemaVarById\([^,]+,\s*"pc:([^:]+):(\w+)"', convert))
    # STATE_TAG also names raw chunks. wd.head is a struct prefix, wide.columns a local
    # copy and wide.target the device strips. The saved prefixes name their buffers above.
    tags = set(re.findall(r'\bSTATE_TAG\(([^)]+)\)', convert))
    check(tags == {'part, chunk', 'STATE_WIDE_PART, STATE_WIDE_COLUMNS', 'STATE_WIDE_PART, STATE_WIDE_TARGET'},
          f"review new converter chunk tags for a variable: {tags}")
    # Local copies, length words and buffers saved as bytes under a different name.
    raw = {
        "system/hw.c": "now", "card/image.c": "flagNew hash", "cd/drive.c": "speed",
        "system/quit_at.c": "queued at", "gpu/moviepack.c": "playing disc stream want",
        "cd/movievideo.c": "movie", "gpu/gp0.c": "loadBuf", "gpu/vram.c": "clock runCount runs",
        "gpu/wide.c": "wd.packets wide.rows",
        "system/gametext.c": "used count bytes texts lineCount entries", "system/gametext_font.c": "count glyphs",
        "system/storyend.c": "copySize bytes",
    }
    for path in src.glob("*/*.c"):
        if path.name == "savestate.c":
            continue  # memory chunks, covered by the regions
        file = path.relative_to(src).as_posix()
        c = path.read_text()
        variables = set(re.findall(r'\bXG_STATE_VAR\(\w+,\s*([\w.]+)\)', c))
        variables.update(re.findall(r'\bxgState(?:Io|IoAside|LenMost|Len)\(\w+,\s*"([\w.]+)"', c))
        found.update((file, v) for v in variables - set(raw.get(file, "").split()))
    check(found == expected, f"converter's platform variables and members: {sorted(found ^ expected)}")

    # A small schema with the same shadowing and part-file rules as the game.
    schema = {"variables": [{"name": "strings", "addr": 100, "platform": "system/pad.c", "size": 192, "tid": "s"},
                            {"name": "strings", "addr": 300, "platform": "other.c", "size": 192, "tid": "s"},
                            {"name": "gp", "addr": 500, "platform": "gpu/gp0.c", "size": 16, "tid": "g"}],
              "parts": {"pad": "system/pad.c", "gp0": "gpu/gp0.c"}, "regions": {},
              "types": {"s": {"size": 192}, "i": {"size": 4},
                        "g": {"k": "struct", "size": 16, "fields": [{"name": "count", "off": 8, "type": "i"}]}}}
    with patch.multiple(ss, CONVERTER_GAME={}, CONVERTER_REGIONS={},
                        CONVERTER_PARTS={("pad", "system/pad.c"): {192: "strings"}, ("gp0", "gpu/gp0.c"): {4: "gp.count"}}):
        check(not ss.converter_names(schema), "converter finds variables and members")
        packed = ss.sc.schema_file(json.dumps(schema).encode())
        schema["types"]["i"]["size"] = 8
        schema["variables"][0]["size"] = 191
        errors = ss.converter_names(schema)
        check(len(errors) == 2 and "gp0.gp.count" in errors[1], f"wrong storage and member sizes: {errors}")
        schema["variables"].pop(0)
        check("missing pad.strings" in ss.converter_names(schema)[0], "no substitute from another file")
        package = base / "game.zip"
        with zipfile.ZipFile(package, "w") as z:
            z.writestr("one.xgschema", packed)
        with contextlib.redirect_stdout(io.StringIO()):
            check(trusted.main(["names", str(package)]) == 0, "packed converter names")
            with zipfile.ZipFile(package, "a") as z:
                z.writestr("two.xgschema", ss.sc.schema_file(json.dumps(schema).encode()))
            with contextlib.redirect_stderr(io.StringIO()) as err:
                status = trusted.main(["names", str(package)])
            check(status == 1 and "two.xgschema" in err.getvalue() and "missing pad.strings" in err.getvalue(),
                  "names checks every layout in a package")


def usage_checks(base: Path, check) -> None:
    """The three forms in --help and the guidance for each conflicting argument."""
    def run(*args):
        return subprocess.run([sys.executable, "-B", str(ROOT / "tools/state_schema.py"), *args],
                              cwd=base, capture_output=True, text=True)

    verify_usage = "--verify SHIPPED --image IMAGE [--stripped] [--portable]"
    apk_usage = "--verify-apk APK [--portable]"
    r = run("--help")
    check(r.returncode == 0, f"--help (exit {r.returncode}, {r.stderr})")
    help_text = " ".join(r.stdout.split())
    for phrase in ("state_schema.py BUILD [options]", f"state_schema.py {verify_usage}", f"state_schema.py {apk_usage}",
                   "--verify-apk always checks that every game library is already stripped of debug information, "
                   "even without --stripped. It never modifies the APK.",
                   "In both verification modes, --portable requires a schema whose states can convert to other builds.",
                   "Both modes write no output files and ignore the generation-only options --json, --ship, "
                   "--dwarfdump, --gcc, --quiet, --part, --map, --comp-dir, --top and --source.",
                   "Exit status in all modes 0 Schema built or verification passed. "
                   "1 Schema generation or verification failed. 2 Usage error."):
        check(phrase in help_text, f"--help missing {phrase!r} ({r.stdout})")

    verify = ("--verify", "xenogears.xgschema")
    image = ("--image", "xenogears")
    apk = ("--verify-apk", "game.apk")
    for args, reason, usage in (
            (apk + (".",), "--verify-apk does not take a build folder", apk_usage),
            (apk + image, "--verify-apk does not take --image", apk_usage),
            (apk + verify, "--verify-apk cannot be combined with --verify", apk_usage),
            (verify, "--verify requires --image", verify_usage),
            (verify + image + (".",), "--verify does not take a build folder", verify_usage)):
        r = run(*args)
        check(r.returncode == 2 and f"error: {reason}. Use {usage}" in r.stderr
              and "Traceback" not in r.stderr and "--verify-apk takes nothing else" not in r.stderr,
              f"{args}: expected guidance for {reason} (exit {r.returncode}, {r.stderr})")


def output_checks(base: Path, check, run, status, *args) -> None:
    """Generation's output paths have no effect on a passing or failing verification."""
    out, ship = base / "unused.json.gz", base / "unused.xgschema"
    plain = run(*args)
    extra = run(*args, "--json", str(out), "--ship", str(ship))
    result = "describes " in plain.stdout if status == 0 else "still has debug information" in plain.stderr
    check(plain.returncode == status and result, f"{plain.args}: exit {plain.returncode}, {plain.stdout}{plain.stderr}")
    check((extra.returncode, extra.stdout, extra.stderr) == (plain.returncode, plain.stdout, plain.stderr),
          f"{plain.args}: --json and --ship changed verification (exit {extra.returncode}, {extra.stdout}{extra.stderr})")
    check(not out.exists() and not ship.exists(), f"{plain.args}: verification wrote --json or --ship")


def verify_case(check, packed: Path, image: Path, cause=None, *extra) -> None:
    """One shipped schema against one image, with at most one fault."""
    r = subprocess.run([sys.executable, "-B", str(ROOT / "tools/state_schema.py"), "--verify", packed.name,
                        "--image", str(image), *extra], cwd=packed.parent, capture_output=True, text=True)
    if cause is None:
        check(r.returncode == 0 and not r.stderr and f"describes {image.name} " in r.stdout,
              f"--verify: {packed.name} passes (exit {r.returncode}, {r.stdout}{r.stderr})")
    else:
        check(r.returncode == 1 and "Traceback" not in r.stderr and len(r.stderr.splitlines()) == 1
              and r.stderr.startswith(f"state_schema: {packed.name}: {cause}"),
              f"--verify: {packed.name} refused for {cause} (exit {r.returncode}, {r.stderr})")


def bad_image(base: Path, check, name: str, data: bytes, cause: str) -> Path:
    """A readable schema, but the image itself cannot be read."""
    image = base / name
    image.write_bytes(data)
    r = subprocess.run([sys.executable, "-B", str(ROOT / "tools/state_schema.py"), "--verify",
                        "xenogears.xgschema", "--image", name], cwd=base, capture_output=True, text=True)
    check(r.returncode == 1 and "Traceback" not in r.stderr and r.stderr == f"state_schema: {name}: {cause}\n",
          f"--verify: {name} refused for {cause} (exit {r.returncode}, {r.stderr})")
    return image


def image_checks(base: Path, check) -> None:
    """Short headers, unsupported images and the ELF section table, for both readers."""
    import state_schema as ss
    data = (base / "xenogears").read_bytes()
    unsupported = "not a 64-bit little-endian ELF"
    bad_image(base, check, "empty", b"", unsupported)
    bad_image(base, check, "unknown", b"not an image", unsupported)
    bad_image(base, check, "elf32", data[:4] + b"\x01" + data[5:], unsupported)
    bad_image(base, check, "big-endian", data[:5] + b"\x02" + data[6:], unsupported)
    bad_image(base, check, "short-mz.exe", b"MZ", "truncated image (DOS header)")

    shoff, = struct.unpack_from("<Q", data, 40)
    size, count, index = struct.unpack_from("<HHH", data, 58)
    names_size, = struct.unpack_from("<Q", data, shoff + size * index + 32)
    bad_name = bytearray(data)
    struct.pack_into("<I", bad_name, shoff + size, names_size)  # just past the section names
    for name, raw, cause in (
            ("elf-magic", data[:4], "truncated image (ELF header)"),
            ("elf-header", data[:63], "truncated image (ELF header)"),
            ("elf-table", data[:shoff + size * count - 1], "truncated image (ELF section table)"),
            ("elf-offset", data[:40] + b"\xff" * 8 + data[48:], "section offset out of range (ELF section table)"),
            ("elf-name", bad_name, "invalid image section table (ELF section name offset out of range)")):
        image = bad_image(base, check, name, raw, cause)
        try:
            ss.debug_sections(image)
        except SystemExit as e:
            check(str(e) == f"state_schema: {image}: {cause}", f"debug_sections: {name} refused for {cause} ({e})")
        else:
            check(False, f"debug_sections: accepted {name}")

    absent = data[:40] + bytes(8) + data[48:58] + bytes(6) + data[64:]
    no_table = bad_image(base, check, "elf-no-table", absent, "no section table")
    check(ss.debug_sections(no_table) == [], "ELF: no section table, no debug sections")


def verify_checks(base: Path, check, packed: bytes) -> None:
    """Change one thing at a time in the ELF image's shipped schema."""
    import statecheck as sc
    text = sc.schema_text(packed)
    schema = json.loads(text)

    def pack(value):
        return sc.schema_file(json.dumps(value).encode())

    def run(name, data, cause=None):
        path = base / (name + ".xgschema")
        path.write_bytes(data)
        verify_case(check, path, base / "xenogears", cause)

    run("name", pack({**schema, "exe": "other"}), "its exe is 'other', not the image's name 'xenogears'")
    run("plain", text, "not the packed form (XGSCHEMA)")
    run("header", packed[:15], "damaged packed schema")
    run("block", packed[:-1], "invalid block sizes")
    run("json", sc.schema_file(text + b"!"), "Extra data")
    run("utf8", sc.schema_file(text.replace(b'"', b'"\xff', 1)), "'utf-8' codec can't decode byte")
    for value, kind in (([schema], "array"), (schema["exe"], "string"), (None, "null"),
                        (1, "number"), (1.5, "number"), (False, "boolean")):
        run(type(value).__name__, pack(value), f"schema JSON is not an object (got {kind})")

    relative = ("port/src/system/hw.c", "build/gen/x.h", "a/b:c")
    run("relative", pack({**schema, "nested": [{s: s for s in relative}]}))
    for path in ("/x", r"C:\x", "C:/x", r"\x",
                 "at /home/someone/x", "at /Users/someone/x", r"at \Users\someone\x"):
        cause = f"1 absolute paths in it: {path}"
        run("key", pack({**schema, "nested": [{path: "value"}]}), cause)
        run("value", pack({**schema, "nested": [{"key": path}]}), cause)

    ro = [row[:] for row in schema["ro"]]
    ro[0][2] += 1
    run("offset", pack({**schema, "ro": ro}),
        "its read-only ranges' file offsets are not those of xenogears stripped")


def pe_verify_checks(base: Path, check, image: Path) -> None:
    """The PE before stripping, then another image with the same name and file offsets."""
    import state_schema as ss
    packed = base / "xenogears.xgschema"
    verify_case(check, packed, base / image.name)
    verify_case(check, packed, base / image.name, f"{image.name} still has debug information", "--stripped")
    other = base / "other" / image.name
    other.parent.mkdir()
    data = bytearray(image.read_bytes())
    text = next(s for s in ss.PeImage(image).sections if s["name"] == ".text")
    data[text["rawptr"]] ^= 1
    other.write_bytes(data)
    verify_case(check, packed, other, "it was read from another image", "--stripped")


def pe_module_checks(base: Path, check, old: dict) -> None:
    """The same objects through the Windows module script, including an empty module."""
    import state_schema as ss
    w = base / "grouped"
    w.mkdir()
    (w / "link.cmake").write_text(f"""
cmake_minimum_required(VERSION 3.25)
include("{ROOT}/port/cmake/windows-modules.cmake")
set(XG_LD x86_64-w64-mingw32-ld)
set(XG_MODULES testmod empty)
xg_windows_modules("test.ld")
""")
    subprocess.run(["cmake", "-P", "link.cmake"], cwd=w, check=True)
    exe = w / "xenogears.exe"
    subprocess.run(["x86_64-w64-mingw32-gcc", "-g", "-O0", "-o", exe, base / "thing.c", base / "konst.c",
                    base / "win/port/src/system/pad.c", "-Wl,--gc-sections,--section-alignment,0x2000,-T,test.ld"], cwd=w, check=True)
    run = subprocess.run([sys.executable, ROOT / "tools/state_schema.py", w, "--source", base, "--quiet"],
                         capture_output=True, text=True)
    check(run.returncode == 0, f"PE: grouped modules ({run.stderr})")
    schema = json.load(gzip.open(w / "state_schema.json.gz", "rt"))
    secs = ss.sections(exe)
    check(not any(n.startswith("xg") for n in secs), "PE: no separate module sections")
    check(schema["sections"].keys() == old["sections"].keys(), "PE: empty ranges stay out of the schema")
    for name, (lo, hi) in schema["sections"].items():
        start, end = secs["." + name.split(".")[1]]
        a, b = old["sections"][name]
        check(start <= lo < hi <= end and lo % 8192 == 0 and hi - lo == b - a,
              f"PE: {name} has the same size and alignment inside its output section")
    check({v["name"]: v["section"] for v in schema["variables"]} ==
          {v["name"]: v["section"] for v in old["variables"]}, "PE: unchanged ownership of module data")


def pe_header_checks(base: Path, check) -> None:
    """Cut the headers and the first long section name of the image with debug information."""
    import state_schema as ss
    data = (base / "xenogears.exe").read_bytes()
    pe, = struct.unpack_from("<I", data, 0x3C)
    nsec, _, symptr, nsym, optsize = struct.unpack_from("<HIIIH", data, pe + 6)
    opt = pe + 24
    table = opt + optsize
    end = table + 40 * nsec
    bad_image(base, check, "pe-coff.exe", data[:opt - 1], "truncated image (PE/COFF header)")
    bad_image(base, check, "pe-optional.exe", data[:table - 1], "truncated image (PE optional header)")
    bad_image(base, check, "pe32.exe", data[:opt] + b"\x0b\x01" + data[opt + 2:], "not a PE32+ (64-bit) image")
    bad_image(base, check, "pe-table.exe", data[:end - 1], "truncated image (PE section table)")

    names = (data[i:i + 8].rstrip(b"\0") for i in range(table, end, 40))
    long_name = next(n for n in names if n.startswith(b"/") and n[1:].isdigit())
    strings = symptr + nsym * 18
    at = strings + int(long_name[1:])
    nul = data.index(b"\0", at)
    bad_image(base, check, "pe-strings.exe", data[:strings + 3], "truncated image (COFF string table)")
    bad_image(base, check, "pe-offset.exe", data[:at], "section name offset out of range in COFF string table")
    bad_image(base, check, "pe-name.exe", data[:nul], "unterminated section name in COFF string table")
    short = bytearray(data)
    struct.pack_into("<I", short, strings, nul - strings)  # the terminator is outside the declared table
    bad_image(base, check, "pe-limit.exe", short, "unterminated section name in COFF string table")
    no_symbols = base / "no-symbols.exe"
    no_symbols.write_bytes(data[:pe + 12] + bytes(4) + data[pe + 16:])
    check(long_name.decode() in ss.debug_sections(no_symbols), "PE: a long name without symbols stays a debug section")


def pe_data_checks(base: Path, check) -> None:
    """A stripped PE can keep its code and identity while losing data the schema references."""
    import state_schema as ss
    import statecheck as sc
    d = base / "pe-data"
    d.mkdir()
    # Short section names need no COFF string table at the end of the stripped file.
    src = d / "thing.c"
    src.write_text(SOURCE.replace("testmod", "m"))
    exe = d / "xenogears.exe"
    subprocess.run(["x86_64-w64-mingw32-gcc", "-g", "-O0", "-o", str(exe), str(src)], check=True)
    tool = [sys.executable, str(ROOT / "tools/state_schema.py")]
    packed = d / "xenogears.xgschema"
    out = subprocess.run([*tool, str(d), "--source", str(d), "--ship", str(packed), "--quiet"],
                         capture_output=True, text=True)
    check(out.returncode == 0, f"PE: ship the image with short section names ({out.stderr[-300:]})")
    schema = json.loads(sc.schema_text(packed.read_bytes()))
    stripped = d / "stripped.exe"
    subprocess.run(["x86_64-w64-mingw32-strip", "--strip-all", "-o", str(stripped), str(exe)], check=True)
    check(all(len(s["name"]) <= 8 for s in ss.PeImage(stripped).sections), "PE: short section names after stripping")
    data = stripped.read_bytes()

    def verify(folder, size):
        image = Path(folder) / exe.name
        (d / folder).mkdir()
        (d / image).write_bytes(data[:size])
        check(ss.image_identity(d / image) == schema["image"], f"PE: {image} keeps the code intact")
        return subprocess.run([*tool, "--verify", packed.name, "--image", str(image), "--stripped"],
                              cwd=d, capture_output=True, text=True)

    ranges = [(fo, fo + hi - lo, lo, hi) for lo, hi, fo in schema["ro"]]
    first = min(ranges)
    last = max(ranges, key=lambda r: r[1])
    check(verify("intact", len(data)).returncode == 0, "PE: the intact stripped image passes")
    check(verify("exact", last[1]).returncode == 0, "PE: the last range may end exactly at EOF")
    for folder, size, missing in (("first", first[0], first), ("last", last[1] - 1, last)):
        r = verify(folder, size)
        fo, end, lo, hi = missing
        expected = (f"state_schema: {Path(folder) / exe.name}: read-only range [{lo:#x}, {hi:#x}), "
                    f"file offsets [{fo:#x}, {end:#x}): data missing from file\n")
        check(r.returncode == 1 and "Traceback" not in r.stderr,
              f"PE: {folder} cut refused cleanly (exit {r.returncode}, {r.stderr})")
        check(r.stderr == expected, f"PE: {folder} cut names the missing range ({r.stderr})")


def long_range_checks(base: Path, check) -> None:
    """Constant data longer than the game's reader takes in one range (Windows' .rdata, both engines in one image)."""
    import state_schema as ss
    import statecheck as sc
    limit = re.search(r"#define ST_MAX_EXTENT \(\(int64_t\)(\d+) << (\d+)\)",
                      (ROOT / "port/src/system/stateschema.c").read_text())
    check(limit is not None and int(limit[1]) << int(limit[2]) == ss.RANGE_LIMIT, "RANGE_LIMIT is the game's own limit")
    d = base / "long-range"
    d.mkdir()
    blob = d / "blob"
    row = [(0x1000, 0x1010, 4, False)]
    for data, want in ((b"....ab\0cd\0efghijkl", [(0x1000, 0x1006, 4), (0x1006, 0x100E, 10), (0x100E, 0x1010, 18)]),
                       (b"....abcdefghijklmnop", [(0x1000, 0x1008, 4), (0x1008, 0x1010, 12)])):
        blob.write_bytes(data)
        with patch.object(ss, "RANGE_LIMIT", 8):
            got = ss.bounded_ranges(blob, row)
        check(got == [(*r, False) for r in want], f"a long range's pieces end after a zero byte, else at the limit ({got})")
    check(ss.bounded_ranges(d / "none", row) is row, "a range the game takes stays whole, its file not read")
    (d / "thing.c").write_text(SOURCE.replace("testmod", "m") +
                               "const char longData[(34 << 20) + 5] = {1};\nconst char* longEnd = longData + (34 << 20);\n")
    targets = [("xenogears", ["gcc"], "strip")]
    if shutil.which("x86_64-w64-mingw32-gcc"):
        targets.append(("xenogears.exe", ["x86_64-w64-mingw32-gcc"], "x86_64-w64-mingw32-strip"))
    for name, cc, strip in targets:
        w = d / name.replace(".", "-")
        w.mkdir()
        exe, packed, image = w / name, w / "xenogears.xgschema", w / "stripped" / name
        subprocess.run([*cc, "-g", "-O0", "-o", str(exe), str(d / "thing.c")], check=True)
        tool = [sys.executable, str(ROOT / "tools/state_schema.py")]
        out = subprocess.run([*tool, str(w), "--source", str(d), "--ship", str(packed), "--quiet"],
                             capture_output=True, text=True)
        check(out.returncode == 0, f"{name}: a schema of long constant data ({out.stderr[-300:]})")
        built = json.load(gzip.open(w / "state_schema.json.gz", "rt"))
        ship = json.loads(sc.schema_text(packed.read_bytes()))
        image.parent.mkdir()
        subprocess.run([strip, "--strip-all", "-o", str(image), str(exe)], check=True)
        at = {r[0]: r[1] for r in built["symbols"]}["longData"]
        for schema, held in ((built, exe.read_bytes()), (ship, image.read_bytes())):
            for key in ("ro", "constants"):
                rows = sorted(schema[key])
                check(all(0 < r[1] - r[0] <= ss.RANGE_LIMIT for r in rows), f"{name}: {key}: no range over the limit")
                inside = [r for r in rows if r[1] > at and r[0] < at + (34 << 20) + 5]
                check(len(inside) == 2 and inside[0][0] <= at and inside[0][1] == inside[1][0] and
                      inside[1][1] >= at + (34 << 20) + 5, f"{name}: {key}: the pieces meet and hold all of it ({inside})")
            lo, hi, fo = next(r for r in schema["ro"] if r[0] <= at < r[1])
            check(held[fo + at - lo] == 1 and not any(held[fo + at - lo + 1:fo + hi - lo]),
                  f"{name}: the first piece's file offset")
        verify_case(check, packed, image, None, "--stripped")


def apk_checks(base: Path, check) -> None:
    """Two host libraries of one name under different ABI names, each stripped after --ship."""
    import errno, zipfile
    import statecheck as sc
    d = base / "apk"
    d.mkdir()
    env = dict(os.environ, TMPDIR=str(d))
    tool = [sys.executable, "-B", str(ROOT / "tools/state_schema.py")]
    src, image, packed = d / "thing.c", d / "libxenogears.so", d / "libxenogears.xgschema"

    def build(value):
        src.write_text(SOURCE + f"int variant(void) {{ return {value}; }}\n")
        subprocess.run(["cc", "-g", "-fPIC", "-shared", "-o", str(image), str(src)], env=env, check=True)
        out = subprocess.run([*tool, str(d), "--image", str(image), "--source", str(d), "--ship", str(packed),
                              "--quiet"], env=env, capture_output=True, text=True)
        check(out.returncode == 0, f"APK: ship library {value} ({out.stderr})")
        debug = image.read_bytes()
        subprocess.run(["objcopy", "--strip-debug", str(image)], env=env, check=True)
        return image.read_bytes(), packed.read_bytes(), debug

    arm, arm_schema, debug = build(1)
    x86, x86_schema, _ = build(2)
    first, second = json.loads(sc.schema_text(arm_schema)), json.loads(sc.schema_text(x86_schema))
    check(first["exe"] == second["exe"] == image.name and first["image"] != second["image"],
          "APK: the same library name but distinct image identities")
    lib, other = f"lib/arm64-v8a/{image.name}", f"lib/x86_64/{image.name}"
    asset, later = f"assets/schemas/arm64-v8a/{packed.name}", f"assets/schemas/x86_64/{packed.name}"
    apk = d / "game.apk"

    def write(members, compression=zipfile.ZIP_STORED):
        with zipfile.ZipFile(apk, "w", compression) as z:
            for name, data in members.items():
                z.writestr(name, data)

    def run(*extra, path=apk):
        return subprocess.run([*tool, "--verify-apk", str(path), *extra], env=env, capture_output=True, text=True)

    summary = f"state-schema: {apk.name}: 2 game libraries, each with its schema"

    def passes(*extra):
        r = run(*extra)
        check(r.returncode == 0 and summary in r.stdout.splitlines(),
              f"APK: both libraries pass {extra} (exit {r.returncode}, {r.stdout}{r.stderr})")

    def refused(what, *faults, portable=False):
        r = run("--portable") if portable else run()
        check(r.returncode == 1 and "Traceback" not in r.stderr and summary not in r.stdout and str(d) not in r.stderr,
              f"APK: {what} refused cleanly (exit {r.returncode}, {r.stderr})")
        for member, cause in faults:
            check(any(line.startswith(f"state_schema: {apk.name}: ") and member in line and cause in line
                      for line in r.stderr.splitlines()), f"APK: {what} names {member} and {cause} ({r.stderr})")

    apk.write_bytes(b"not a ZIP")
    for path, why in ((d / "missing.apk", os.strerror(errno.ENOENT)), (d, os.strerror(errno.EISDIR)),
                      (apk, "File is not a zip file")):
        r = run(path=path)
        check(r.returncode == 1 and len(r.stderr.splitlines()) == 1 and r.stderr.startswith("state_schema: ")
              and path.name in r.stderr and why in r.stderr and "Traceback" not in r.stderr,
              f"APK: {path.name} refused with {why} (exit {r.returncode}, {r.stderr})")

    # Write the later ABI first. The scan sorts by library path, independently of the ZIP's order.
    missing = {other: x86, lib: arm, asset: arm_schema}
    good = {**missing, later: x86_schema}
    write(good, zipfile.ZIP_DEFLATED)
    passes()
    passes("--portable")
    passes("--stripped")
    output_checks(d, check, run, 0, "--portable")
    absent = (other, f"has no state schema ({later})")
    write(missing)
    refused("missing schema", absent)
    orphan = "assets/schemas/arm64-v8a/extra.xgschema"
    extra = (orphan, "is no game library's")
    write({**good, orphan: arm_schema})
    refused("orphan schema", extra)
    write({"lib/arm64-v8a/libother.so": arm})
    refused("no game", ("lib/<abi>/libxenogears*.so", "no game library"))
    write({**good, asset: x86_schema, later: arm_schema})
    refused("swapped schemas", (asset, "read from another image"), (later, "read from another image"))
    write({**good, asset: sc.schema_file(json.dumps([first]).encode()), later: arm_schema})
    refused("non-object schema", (asset, "schema JSON is not an object (got array)"),
            (later, "read from another image"))
    why = "missing declarations"
    unportable = sc.schema_file(json.dumps({**first, "portable": False, "portable_why": why}).encode())
    write({**good, asset: unportable})
    passes()
    cannot = (asset, f"cannot convert to other builds: {why}")
    refused("non-portable schema", cannot, portable=True)
    unstripped = (lib, "still has debug information")
    write({**good, lib: debug})
    refused("unstripped library", unstripped)
    output_checks(d, check, run, 1)
    write({**missing, orphan: arm_schema, lib: debug, asset: unportable})
    refused("several faults", extra, unstripped, cannot, absent, portable=True)

    # ELF64 e_shoff beyond the file offset type, then e_shstrndx pointing at the empty section.
    bad_offset = arm[:40] + b"\xff" * 8 + arm[48:]
    bad_names = arm[:62] + b"\0\0" + arm[64:]
    for member, data, cause in ((lib, b"not an ELF", "not a 64-bit little-endian ELF"),
                                (lib, arm[:4], "truncated image"),
                                (lib, arm[:16], "truncated image"),
                                (lib, bad_offset, "section offset out of range"),
                                (lib, bad_names, "invalid image section table"),
                                (asset, arm_schema[:8], "damaged packed schema")):
        write({**missing, member: data})
        refused(f"{cause} ({len(data)} bytes)", (member, cause), absent)
    write(missing)
    data = bytearray(apk.read_bytes())
    data[data.index(arm_schema)] ^= 1  # Stored bytes only, leaving the recorded CRC intact.
    apk.write_bytes(data)
    refused("bad CRC", (asset, "Bad CRC"), absent)
    write(good, zipfile.ZIP_DEFLATED)
    data = bytearray(apk.read_bytes())
    data[data.index(lib.encode()) + len(lib)] |= 6  # Reserved block type at the start of the deflate stream.
    apk.write_bytes(data)
    refused("damaged deflate stream", (lib, "invalid block type"))


def state_functions_hardening_checks(base: Path, check) -> None:
    """Battling coroutine switching primitives in port/src/game/battling/thread.c are never allowed in
    state_functions, while pcBattlingMainTask/recordBattlingGpuTime remain allowed; HW_EVENT_HANDLER
    is scoped to its defining file so a generic static name in another file cannot collide under LTO."""
    d = base / "sfn_harden"
    (d / "port/src/game/battling").mkdir(parents=True)
    (d / "port/src/system").mkdir(parents=True)
    (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    (d / "port/src/game/battling/thread.c").write_text("""
volatile int threadSink;
__attribute__((noinline)) void func_8008BB1C(void) { threadSink += 1; }
__attribute__((noinline)) void yieldBattlingThread(void) { threadSink += 2; }
__attribute__((noinline)) void resumeBattlingThread(void) { threadSink += 3; }
__attribute__((noinline)) void initBattlingThread(void) { threadSink += 4; }
__attribute__((noinline)) void pcBattlingThreadRestart(void) { threadSink += 5; }
__attribute__((noinline)) void portBattlingSwitch(void) { threadSink += 6; }
__attribute__((noinline)) void pcBattlingMainTask(void) { threadSink += 7; }
__attribute__((noinline)) void recordBattlingGpuTime(void) { threadSink += 8; }
""")
    (d / "port/src/system/hw.c").write_text("""
#define HW_EVENT_HANDLER(fn)
extern volatile int threadSink;
__attribute__((noinline)) static int complete(int x) { threadSink += x + 11; return 1; }
HW_EVENT_HANDLER(complete)
int (*hwHandler)(int) = complete;
""")
    (d / "port/src/system/other.c").write_text("""
extern volatile int threadSink;
__attribute__((noinline)) static void complete(void) { threadSink += 22; }
void (*otherHandler)(void) = complete;
""")
    (d / "main.c").write_text("""
__attribute__((section("xgdata_testmod"), used)) int dummyData = 1;
extern void func_8008BB1C(void);
extern void yieldBattlingThread(void);
extern void resumeBattlingThread(void);
extern void initBattlingThread(void);
extern void pcBattlingThreadRestart(void);
extern void portBattlingSwitch(void);
extern void pcBattlingMainTask(void);
extern void recordBattlingGpuTime(void);
extern int (*hwHandler)(int);
extern void (*otherHandler)(void);
void (*volatile keep[])(void) = {
    func_8008BB1C, yieldBattlingThread, resumeBattlingThread, initBattlingThread,
    pcBattlingThreadRestart, portBattlingSwitch, pcBattlingMainTask, recordBattlingGpuTime,
};
int main(void) { otherHandler(); return hwHandler(3) + (keep[0] != 0); }
""")
    srcs = [
        str(d / "port/src/game/battling/thread.c"),
        str(d / "port/src/system/hw.c"),
        str(d / "port/src/system/other.c"),
        str(d / "main.c"),
    ]
    cmd = ["cc", "-g", "-O2", "-w", "-o", str(d / "xenogears"), *srcs]
    if subprocess.run(cmd[:2] + ["-flto"] + cmd[2:], capture_output=True).returncode != 0:
        subprocess.run(cmd, check=True)
    r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                       capture_output=True, text=True)
    check(r.returncode == 0, f"state_functions hardening: schema builds ({r.stdout[-800:]}{r.stderr[-800:]})")
    schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
    allowed = set(schema.get("state_functions", []))
    by_name = {}
    for f in schema["functions"]:
        by_name.setdefault(f["name"], []).append(f)
    forbidden = ("func_8008BB1C", "yieldBattlingThread", "resumeBattlingThread",
                 "initBattlingThread", "pcBattlingThreadRestart", "portBattlingSwitch")
    for fn in forbidden:
        addrs = [f["addr"] for f in by_name.get(fn, [])]
        check(addrs and not (set(addrs) & allowed),
              f"state_functions excludes thread.c primitive {fn} ({addrs})")
    for fn in ("pcBattlingMainTask", "recordBattlingGpuTime"):
        addrs = [f["addr"] for f in by_name.get(fn, [])]
        check(addrs and set(addrs) <= allowed,
              f"state_functions keeps allowed thread.c function {fn} ({addrs})")
    hw_complete = [f["addr"] for f in by_name.get("complete", []) if f.get("sig") == "i4(i4)"]
    other_complete = [f["addr"] for f in by_name.get("complete", []) if f.get("sig") == "v()"]
    check(hw_complete and set(hw_complete) <= allowed,
          f"state_functions keeps hw.c's HW_EVENT_HANDLER(complete) ({hw_complete})")
    check(other_complete and not (set(other_complete) & allowed),
          f"state_functions does not admit unrelated other.c's static complete ({other_complete})")
    shutil.rmtree(d)


def main() -> int:
    sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    if not shutil.which("cc") or not (shutil.which("llvm-dwarfdump") or list(sdk.glob("ndk/*"))):
        print("state-schema tests: skipped (no C compiler or llvm-dwarfdump)")
        return 0
    base = ROOT / "build"
    base.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base, prefix="state_schema_test.") as t:
        d = Path(t)
        (d / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
        src = d / "thing.c"
        src.write_text(SOURCE)
        (d / "konst.c").write_text(KONST)
        subprocess.run(["cc", "-g", "-O0", "-o", str(d / "xenogears"), str(src), str(d / "konst.c")], check=True)
        out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d)],
                             capture_output=True, text=True)
        checks = 0

        def check(cond, what):
            nonlocal checks
            checks += 1
            if not cond:
                print(f"state-schema tests: FAIL {what}\n{out.stdout}{out.stderr}")
                sys.exit(1)

        check(out.returncode == 0, "the tool runs")
        schema = json.load(gzip.open(d / "state_schema.json.gz", "rt"))
        byname = {v["name"]: v for v in schema["variables"]}
        check(set(byname) == {"D_80123456", "pcOnlyThing", "D_80123500"}, f"the module's variables ({sorted(byname)})")
        check(byname["D_80123500"].get("const") is True and "const" not in byname["D_80123456"], "a constant, marked")
        check(byname["D_80123456"]["module"] == "testmod" and byname["D_80123456"]["section"] == "data", "data section")
        check(byname["pcOnlyThing"]["section"] == "bss", "bss section")
        check(byname["D_80123456"]["retail"] == 0x80123456, "a splat label's retail address")
        check(byname["pcOnlyThing"]["retail"] is None, "a PC-only variable has none")
        check(byname["D_80123456"]["size"] == 24, f"the size from DWARF ({byname['D_80123456']['size']})")
        report = out.stdout
        check(re.search(r"game module variables: 3 .*2 with a retail address, 1 without", report) is not None, "the count")
        # pcExtra has no offset tag; m0_a, m4_b and m8 do (m8 without a name yet)
        check(re.search(r"without an offset tag, game types \(need an offset tag\): 1 in 1 types", report) is not None,
              "untagged fields")
        check(re.search(r"^state-schema: 2 of 3 game variables", report, re.M) is not None, "the summary line")
        check("Thing: 1 (pcExtra)" in report, "the untagged field is named")
        check(re.search(r"pointer fields: game 1 data, 1 function", report) is not None, "pointer fields")
        check(any(f["name"] == "tick" for f in schema["functions"]), "functions listed")
        fn_types = [t for t in schema["types"].values() if t.get("k") == "ptr" and t.get("fn")]
        check(schema.get("signatures") == 1 and [t.get("sig") for t in fn_types] == ["v()"] and
              next(f for f in schema["functions"] if f["name"] == "tick").get("sig") == "v()",
              f"signatures: void (*)(void) and tick's ({fn_types})")
        check("signatures (format 1): 1 of 1 function pointer types" in report, "signatures: the report's line")
        # what a build converting this one's states needs without its executable (statecanon.py)
        sym = {r[0]: r for r in schema.get("symbols", [])}
        check("tick" in sym and sym["tick"][3] in "tT" and sym["tick"][1] == next(
            f["addr"] for f in schema["functions"] if f["name"] == "tick"), "symbols: a function's name, address and kind")
        check(len(schema.get("ro", [])) > 0 and all(lo < hi for lo, hi, _ in schema["ro"]), "read-only ranges")
        # the image it describes, by an identity stripping does not change (the game computes it from itself)
        sys.path.insert(0, str(ROOT / "tools"))
        import state_schema as ss
        stripped = d / "stripped"
        subprocess.run(["objcopy", "--strip-debug", str(d / "xenogears"), str(stripped)], check=True)
        image = schema.get("image", {})
        check(image.get("format") == "elf" and len(image.get("id", "")) == 32 and
              ss.image_identity(stripped)["id"] == image["id"], f"the image's identity, stripped too ({image})")
        # the schema to hand out, and its check against the image it ships with
        import statecheck as sc
        out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(d), "--source", str(d),
                              "--ship", str(d / "xenogears.xgschema"), "--quiet"], capture_output=True, text=True)
        packed = (d / "xenogears.xgschema").read_bytes() if (d / "xenogears.xgschema").exists() else b""
        shipped = json.loads(sc.schema_text(packed)) if packed[:8] == b"XGSCHEMA" else {}
        check(out.returncode == 0 and "describes" not in out.stdout and "game module variables" not in out.stdout,
              "--ship --quiet writes it and leaves the report out")
        check(shipped == {**json.load(gzip.open(d / "state_schema.json.gz", "rt")), "exe": "xenogears"},
              "the shipped schema is the build's with its exe the image's name, packed")
        (d / "strip").mkdir()
        (d / "other").mkdir()
        subprocess.run(["objcopy", "--strip-debug", str(d / "xenogears"), str(d / "strip" / "xenogears")], check=True)

        def verify(image, *extra):
            return subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), "--verify",
                                   str(d / "xenogears.xgschema"), "--image", str(image), *extra],
                                  capture_output=True, text=True)
        check(verify(d / "xenogears").returncode == 0, "--verify: the schema describes its image")
        check(verify(d / "xenogears", "--stripped").returncode == 1, "--verify --stripped: refused, debug information")
        check(verify(d / "strip" / "xenogears", "--stripped").returncode == 0, "--verify --stripped: the stripped image")
        converter_name_checks(d, check)
        usage_checks(d, check)
        output_checks(d, check, verify, 0, d / "xenogears", "--portable")
        output_checks(d, check, verify, 1, d / "xenogears", "--stripped")
        verify_checks(d, check, packed)
        image_checks(d, check)
        subprocess.run(["cc", "-g", "-O1", "-o", str(d / "other" / "xenogears"), str(src), str(d / "konst.c")],
                       check=True)  # (other code: another image)
        check("another image" in verify(d / "other" / "xenogears").stderr, "--verify: another image is refused")
        check(ss.parse_value("DW_OP_addr 0xc06558, DW_OP_plus_uconst 0x18") == ("addr", 0xc06558 + 0x18)
              and ss.parse_value("DW_OP_addr 0x1000") == ("addr", 0x1000),
              "a location in a block of merged globals (AArch64's clang) is its address")
        check(schema.get("portable") is True and not (d / "state_schema_gcc").exists(),
              "a GCC image: portable, its own declarations (no GCC step)")
        check(schema.get("rules") == {"language": 1, "revision": 0, "list": []},
              f"a source without state rules: none, revision 0 ({schema.get('rules')})")
        heap_checks(d, check)
        shared_object_checks(d, check)
        rules_checks(d, check)
        sig_checks(d, check)
        state_functions_hardening_checks(d, check)
        statics_checks(d, check)
        shadows_checks(d, check)
        bitfield_checks(d, check)
        apk_checks(d, check)
        long_range_checks(d, check)
        # clang's places in a name (a lambda's, an unnamed struct's) as a build to hand out names them (xg-89ft.87)
        check(ss.place_names(f"f<(lambda at {ROOT}/port/src/ui/l10n.cpp:12:3) &>", "/b/x") ==
              "f<(lambda at port/src/ui/l10n.cpp:12:3) &>" and
              ss.place_names("(unnamed struct at /b/x/gen/font.h:3:1)", "/b/x") == "(unnamed struct at build/gen/font.h:3:1)"
              and ss.place_names("(lambda at /usr/include/a.h:1:2)", "/b/x") == "(lambda at /usr/include/a.h:1:2)",
              "a lambda's place: relative to the repository, the build folder as build/, others as they are")
        if shutil.which("clang") and shutil.which("gcc"):
            clang_checks(d, check)
            addrx_checks(d, check)
            whole_checks(d, check)
        else:
            print("state-schema tests: the clang path skipped (no clang or gcc)")
        if shutil.which("x86_64-w64-mingw32-gcc"):  # the Windows executable (MinGW, long section names with -g)
            w = d / "win"
            w.mkdir()
            (w / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
            # A function's own table, when the Windows compiler supplies its
            # address and type. A COFF symbol alone carries neither file nor size.
            pad = w / "port/src/system/pad.c"
            pad.parent.mkdir(parents=True)
            pad.write_text("char* lookup(int k) { static char strings[64][3]; return strings[k]; }\n")
            subprocess.run(["x86_64-w64-mingw32-gcc", "-g", "-O0", "-o", str(w / "xenogears.exe"), str(src), str(pad),
                            str(d / "konst.c")], check=True)
            out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(w), "--source", str(d)],
                                 capture_output=True, text=True)
            check(out.returncode == 0, "the tool reads a PE executable")
            pe = json.load(gzip.open(w / "state_schema.json.gz", "rt"))
            wv = {v["name"]: v for v in pe["variables"]}
            local = wv.pop("strings", {})
            check(local.get("size") == 192 and local.get("platform") == "system/pad.c" and local.get("tid"),
                  f"PE: function-local table ({local})")
            check(set(wv) == set(byname) and wv["D_80123456"]["size"] == 24 and wv["D_80123500"].get("const"),
                  f"PE: the module's variables from DWARF ({sorted(wv)})")
            sec = pe["sections"].get("testmod.data")
            check(sec is not None and sec[0] <= wv["D_80123456"]["addr"] < sec[1], f"PE: the module's section ({sec})")
            tick = next((f for f in pe["functions"] if f["name"] == "tick"), None)
            sym = {r[0]: r for r in pe["symbols"]}
            check(tick is not None and sym.get("tick", [0, -1])[1] == tick["addr"], "PE: symbols (nm)")
            check(sym.get("D_80123500", [0, 0, 0])[2] == 8, "PE: a variable's symbol sized from DWARF (COFF has none)")
            check(pe["ro"] and all(lo < hi for lo, hi, _ in pe["ro"]), "PE: read-only ranges")
            subprocess.run(["x86_64-w64-mingw32-strip", "--strip-debug", "-o", str(stripped), str(w / "xenogears.exe")],
                           check=True)
            check(pe["image"]["format"] == "pe" and ss.image_identity(stripped)["id"] == pe["image"]["id"],
                  f"PE: the image's identity, stripped too ({pe['image']})")
            # shipped: the read-only ranges where the stripped image has them (its section table shorter, its raw
            # data earlier), so statecanon.py reads a string from the shipped image as from the build's
            out = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(w), "--source", str(d),
                                  "--ship", str(w / "xenogears.xgschema"), "--quiet"], capture_output=True, text=True)
            (w / "strip").mkdir()
            image = w / "strip" / "xenogears.exe"
            subprocess.run(["x86_64-w64-mingw32-strip", "--strip-all", "-o", str(image), str(w / "xenogears.exe")],
                           check=True)
            ship = json.loads(sc.schema_text((w / "xenogears.xgschema").read_bytes())) if out.returncode == 0 else {}
            built, shipped_image = (w / "xenogears.exe").read_bytes(), image.read_bytes()
            check(ship.get("ro") == ss.read_only(image) != pe["ro"] and all(
                built[fo:fo + hi - lo] == shipped_image[sfo:sfo + hi - lo]
                for (lo, hi, fo), (_, _, sfo) in zip(pe["ro"], ship["ro"])),
                f"PE: shipped with the stripped image's file offsets ({out.stderr[-300:]})")

            def verify_pe(packed):
                return subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), "--verify", str(packed),
                                       "--image", str(image), "--stripped"], capture_output=True, text=True)
            check(verify_pe(w / "xenogears.xgschema").returncode == 0, "PE: --verify --stripped: the shipped image")
            pe_verify_checks(w, check, image)
            pe_header_checks(w, check)
            pe_module_checks(d, check, pe)
            (w / "old.xgschema").write_bytes(sc.schema_file(json.dumps({**ship, "ro": pe["ro"]}).encode()))
            check("file offsets" in verify_pe(w / "old.xgschema").stderr,
                  "PE: --verify: the build's file offsets are refused for the stripped image")
            pe_data_checks(d, check)
    print(f"state-schema tests: {checks} checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
