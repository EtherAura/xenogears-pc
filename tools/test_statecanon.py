#!/usr/bin/env python3
"""tools/statecanon.py across two layouts, on a small program built here twice (gates.sh: statecanon-tests).

The program's module "testmod" holds what a canonical state must carry across builds: a pointer into
another variable's field, a function pointer, a pointer to a string, an ordering-table link (OTag), an
array of structs, and a union of two views. Its heap (HeapBlock headers as the PC's, include/main/memory.h)
holds what include/pc_state.h's annotations say: an array of a struct named at allocation (PC_HEAP_OF), a
struct with a counted array (PC_STATE_COUNTED), a file's bytes where the program keeps a pointer and a struct
(PC_STATE_AT), a free block and the end marker; and a union whose view a member selects (PC_STATE_UNION).
Built at 0x400000 and at 0x1400000, each build runs and writes its module section and heap; the first,
encoded with its schema and decoded with the second's, must come out as the second has it (every pointer
moved by the link's 16 MiB), and a round trip in one build must change nothing."""
import base64, copy, gzip, json, shutil, struct, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import statecanon as cn  # noqa: E402
import test_stateconvert_c as conv  # noqa: E402

SOURCE = r"""
#include <stdio.h>
#include <string.h>
typedef unsigned long long OTag;
typedef struct { int m0_hp; short m4_mp; struct Target* m8_next; } Target;
typedef struct { int m0_id; Target* m8_target; void (*m10_fn)(void); const char* m18_name; OTag m20_link; } Holder;
typedef union { Holder m0_whole; struct { unsigned char m0[16]; void (*m10_fn)(void); } m0_tail; } View;
typedef struct { int m0_count; int m4_flags; Target* m8_items[1]; } List;
#define PC_STATE_COUNTED(T, array, count, extra)
PC_STATE_COUNTED(List, m8_items, m0_count, 0)
typedef struct { Target* m0_target; } PtrView;
typedef struct { short m0[8]; } ShortView;  /* more typed bytes: written last when every view is kept */
typedef struct { unsigned char m0_kind; union { PtrView ptr; ShortView shorts; } m8_view; } Pick;
#define PC_STATE_UNION(T, member, selector, views)
PC_STATE_UNION(Pick, m8_view, m0_kind, (ptr, shorts))
typedef struct HeapBlock { struct HeapBlock* m0_next; unsigned int m4_bits; unsigned int mC_pcType; } HeapBlock;
typedef struct { const void* at; unsigned int type; int count; } StateRange;
static void tick(void) {}
struct HwEventArg;  /* never defined: port/src/system/hw.c's queue keeps an address or a plain number so */
typedef struct { double at; struct HwEventArg* arg; } Pending;
#define DATA __attribute__((section("xgdata_testmod"), used))
DATA Target D_80100000[4] = {{1, 2, 0}, {3, 4, 0}, {5, 6, 0}, {7, 8, 0}};
DATA Holder D_80100100 = {9, &D_80100000[2], tick, "fei", 0};
DATA Holder pcHolders[2] = {{1, &D_80100000[1], tick, "elly", 0}, {2, 0, 0, "citan", 0}};
DATA View D_80100200 = {{3, &D_80100000[3], tick, "bart", 0}};
DATA HeapBlock* heapFirstBlockData = 0;
DATA Target* D_80100300 = 0;  /* into the heap: a counted array's element */
DATA short* D_80100308 = 0;   /* into the heap: a field of a struct in a file's bytes */
DATA Pick D_80100400[2] = {{0, {.ptr = {&D_80100000[1]}}}, {1, {.shorts = {{1, 2, 3, 4, 5, 6, 7, 8}}}}};
DATA struct { int count; int overflow; StateRange ranges[4]; } pcStateRanges = {0};
DATA Pending D_80100500 = {1.5, (struct HwEventArg*)0x27d};  /* a CD event's sequence number */
DATA int pcTick = 0;
DATA struct { int value; } *pcQueue = 0;
unsigned char heapArena[4096] __attribute__((aligned(16)));
extern char __start_xgdata_testmod[], __stop_xgdata_testmod[];

static unsigned int typeId(const char* s) {  /* port/src/game/main/statetypes.c pcStateTypeId */
    unsigned int h = 0x811C9DC5u;
    for (; *s; s++) if (*s != ' ') h = (h ^ (unsigned char)*s) * 0x01000193u;
    return h ? h : 1;
}
#define PC_HEAP_OF(T, size) (pending = typeId(#T), (size))
#define PC_STATE_AT(at_, T, n) (pcStateRanges.ranges[pcStateRanges.count].at = (at_), \
    pcStateRanges.ranges[pcStateRanges.count].type = typeId(#T), pcStateRanges.ranges[pcStateRanges.count++].count = (n))
static unsigned int pending;
static unsigned char* top;
static void* allocate(int size) {  /* first fit at the top, 16-byte grains, as the PC heap */
    HeapBlock* h = (HeapBlock*)top;
    size = (size + 15) & ~15;
    h->m0_next = (HeapBlock*)(top + 16 + size + 16);
    h->m4_bits = (10u << 21) | (0x20u << 26);  /* owner 10, no caller: a round trip leaves it 0 */
    h->mC_pcType = pending; pending = 0;
    top += 16 + size;
    return h + 1;
}
int main(int argc, char** argv) {
    Target* t; List* l; unsigned char* raw; HeapBlock* f; FILE* out;
    D_80100100.m20_link = (OTag)0x05 << 56 | ((OTag)(unsigned long)&pcHolders[1] & 0x00FFFFFFFFFFFFFFull);
    top = heapArena;
    heapFirstBlockData = (HeapBlock*)(heapArena + 16);
    t = allocate(PC_HEAP_OF(Target, 3 * sizeof(Target)));
    t[0].m0_hp = 10; t[0].m8_next = (struct Target*)&t[2]; t[1].m8_next = (struct Target*)&D_80100000[0];
    t[2].m4_mp = 7;
    l = allocate(PC_HEAP_OF(List, sizeof(List) + 2 * sizeof(Target*)));
    l->m0_count = 3; l->m4_flags = 1; l->m8_items[0] = &t[1]; l->m8_items[1] = &t[0]; l->m8_items[2] = &D_80100000[3];
    D_80100300 = (Target*)&l->m8_items[2];
    raw = allocate(64);  /* a file's bytes: a count, a pointer the program keeps at +8, a Target at +16 */
    memset(raw, 0xA5, 64); raw[0] = 2;
    memcpy(raw + 8, &l, sizeof(l)); PC_STATE_AT(raw + 8, List*, 1);
    ((Target*)(raw + 16))->m0_hp = 99; ((Target*)(raw + 16))->m8_next = (struct Target*)&t[0];
    PC_STATE_AT(raw + 16, Target, 1);
    D_80100308 = &((Target*)(raw + 16))->m4_mp;
    f = (HeapBlock*)top;  /* a free block of 32 bytes, then the end marker */
    f->m0_next = (HeapBlock*)(top + 16 + 32 + 16); f->m4_bits = (0x21u << 26); f->mC_pcType = 0;
    top += 16 + 32;
    ((HeapBlock*)top)->m0_next = (HeapBlock*)(top + 16); ((HeapBlock*)top)->m4_bits = 1u << 21;
    out = fopen(argv[1], "wb");
    fwrite(__start_xgdata_testmod, 1, __stop_xgdata_testmod - __start_xgdata_testmod, out);
    fclose(out);
    out = fopen(argv[2], "wb");
    fwrite(heapArena, 1, sizeof(heapArena), out);
    fclose(out);
    return 0;
}
"""


# The state rules (docs/CANONICAL_STATES.md 17.2): one program built before and after a set of changes to saved
# data, each change with its rule (include/pc_state.h's macros, empty here: the schema reads them from the source).
RULES_SOURCE = r"""
#include <stdio.h>
#include <string.h>
#define PC_STATE_REVISION @REV@
#define PC_STATE_WAS(rev, T, member, old)
#define PC_STATE_VAR_WAS(rev, var, old)
#define PC_STATE_TYPE_WAS(rev, T, old)
#define PC_STATE_FN_WAS(rev, fn, old)
#define PC_STATE_VALUES(rev, T, member, map)
#define PC_STATE_VAR_VALUES(rev, var, map)
#define PC_STATE_RESET(rev, T, member)
#define PC_STATE_VAR_RESET(rev, var)
#define PC_STATE_REMOVED(rev, T, value, names)
#define PC_STATE_VAR_REMOVED(rev, value, identities)
#define PC_STATE_DEFAULT(T, member, value)
#define PC_STATE_VAR_DEFAULT(var, value)
#define PC_STATE_HASHES(T, member)
#define DATA __attribute__((section("xgdata_testmod"), used))
typedef struct HeapBlock { struct HeapBlock* m0_next; unsigned int m4_bits; unsigned int mC_pcType; } HeapBlock;
typedef struct { const void* at; unsigned int type; int count; } StateRange;
@HASHES@
@BODY@
DATA HeapBlock* heapFirstBlockData = 0;
DATA struct { int count; int overflow; StateRange ranges[2]; } pcStateRanges = {0};
unsigned char heapArena[1024] __attribute__((aligned(16)));
extern char __start_xgdata_testmod[], __stop_xgdata_testmod[];
static unsigned int typeId(const char* s) {
    unsigned int h = 0x811C9DC5u;
    for (; *s; s++) if (*s != ' ') h = (h ^ (unsigned char)*s) * 0x01000193u;
    return h ? h : 1;
}
#define PC_HEAP_OF(T, size) (pending = typeId(#T), (size))
static unsigned int pending;
static unsigned char* top;
static void* allocate(int size) {
    HeapBlock* h = (HeapBlock*)top;
    size = (size + 15) & ~15;
    h->m0_next = (HeapBlock*)(top + 16 + size + 16);
    h->m4_bits = (10u << 21) | (0x20u << 26);
    h->mC_pcType = pending; pending = 0;
    top += 16 + size;
    return h + 1;
}
int main(int argc, char** argv) {
    FILE* out;
    top = heapArena;
    heapFirstBlockData = (HeapBlock*)(heapArena + 16);
@MAIN@
    ((HeapBlock*)top)->m0_next = (HeapBlock*)(top + 16); ((HeapBlock*)top)->m4_bits = 1u << 21;
    out = fopen(argv[1], "wb");
    fwrite(__start_xgdata_testmod, 1, __stop_xgdata_testmod - __start_xgdata_testmod, out);
    fclose(out);
    out = fopen(argv[2], "wb");
    fwrite(heapArena, 1, sizeof(heapArena), out);
    fclose(out);
    return 0;
}
"""
RULES_BEFORE = {"@REV@": "1", "@HASHES@": "PC_STATE_HASHES(StateRange, type)", "@BODY@": r"""
typedef struct {
    int pcOld;          /* renamed */
    int pcMode;         /* its values change meaning: 0 1 2 */
    int pcGone;         /* removed (an older build gives it 4) */
    int pcMood;         /* reset */
    short pcWide;       /* widened to int */
    unsigned char pcBytes[4];   /* elements widened to u16 */
    int pcPair;         /* becomes a struct of two shorts: by its bytes */
    int pcShape;        /* becomes a pointer: not carried */
} Keep;
typedef struct { unsigned char m0[4]; int m4_b; } Game;
typedef struct OldThing { int m0_a; struct OldThing* m8_self; } OldThing;
static void tickOld(void) {}
DATA Keep pcKeep = {11, 1, 4, 7, -3, {1, 2, 3, 255}, 0x00020001, 5};
DATA int pcOldVar = 41;
DATA int pcLevelVar = 0;
DATA Game D_80100000 = {{0x78, 0x56, 0x34, 0x12}, 9};
DATA void (*pcFn)(void) = tickOld;
DATA OldThing* pcThing = 0;
DATA int pcResetVar = 9;       /* reset */
DATA int pcDropped = 5;        /* removed (an older build gives it 21) */
""", "@MAIN@": r"""
    pcThing = allocate(PC_HEAP_OF(OldThing, sizeof(OldThing)));
    pcThing->m0_a = 6; pcThing->m8_self = pcThing;
    pcStateRanges.count = 1; pcStateRanges.ranges[0].at = pcThing; pcStateRanges.ranges[0].type = typeId("OldThing");
    pcStateRanges.ranges[0].count = 1;
"""}
RULES_AFTER = {"@REV@": "2", "@HASHES@": "PC_STATE_HASHES(StateRange, type)", "@BODY@": r"""
typedef struct {
    int pcNew;
    int pcMode;         /* 5 7 9 */
    int pcMood;
    int pcWide;
    unsigned short pcBytes[4];
    struct { short lo, hi; } pcPair;
    int* pcShape;
    int pcLevel;        /* new, default 3 */
} Keep;
PC_STATE_WAS(2, Keep, pcNew, "pcOld")
PC_STATE_VALUES(2, Keep, pcMode, ((0, 5), (1, 7), (2, 9)))
PC_STATE_REMOVED(2, Keep, 4, ("pcGone"))
PC_STATE_RESET(2, Keep, pcMood)
PC_STATE_DEFAULT(Keep, pcLevel, 3)
typedef struct { int m0_a; int m4_b; } Game;
typedef struct NewThing { int m0_a; struct NewThing* m8_self; } NewThing;
PC_STATE_TYPE_WAS(2, NewThing, "OldThing")
static void tickNew(void) {}
PC_STATE_FN_WAS(2, tickNew, "tickOld")
DATA Keep pcKeep = {11, 7, 0, -3, {1, 2, 3, 255}, {1, 2}, 0, 3};
DATA int pcNewVar = 41;
PC_STATE_VAR_WAS(2, pcNewVar, "pcOldVar")
DATA short pcLevelVar[2] = {0, 0};
PC_STATE_VAR_VALUES(2, pcLevelVar, ((0, 8)))
DATA Game D_80100000 = {0x12345678, 9};
DATA void (*pcFn)(void) = tickNew;
DATA NewThing* pcThing = 0;
DATA int pcResetVar = 8;
PC_STATE_VAR_RESET(2, pcResetVar)
DATA int pcAddedVar = 12;      /* new, default 12 */
PC_STATE_VAR_DEFAULT(pcAddedVar, 12)
PC_STATE_VAR_REMOVED(2, 21, ("testmod:pc:pcDropped"))
""", "@MAIN@": r"""
    pcThing = allocate(PC_HEAP_OF(NewThing, sizeof(NewThing)));
    pcThing->m0_a = 6; pcThing->m8_self = pcThing;
    pcStateRanges.count = 1; pcStateRanges.ranges[0].at = pcThing; pcStateRanges.ranges[0].type = typeId("NewThing");
    pcStateRanges.ranges[0].count = 1;
    pcLevelVar[0] = 8; pcLevelVar[1] = 8;
"""}


def rules_checks(d: Path, check) -> None:
    """Every rule kind and the automatic type changes, both ways: before -> after (a newer reader: its rules forward),
    after -> before (a newer writer: its rules backward); and the gate: an unknown macro, a rule naming nothing."""
    builds = {}
    for name, sub in (("before", RULES_BEFORE), ("after", RULES_AFTER)):
        b = d / f"rules-{name}"
        b.mkdir()
        (b / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
        text = RULES_SOURCE
        for k, v in sub.items():
            text = text.replace(k, v)
        (b / "thing.c").write_text(text)
        subprocess.run(["cc", "-g", "-O0", "-no-pie", "-w", "-o", str(b / "xenogears"), str(b / "thing.c")], check=True)
        r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(b), "--source", str(b)],
                           capture_output=True, text=True)
        check(r.returncode == 0, f"rules: the schema of {name}: {r.stdout[-1500:]}{r.stderr[-800:]}")
        subprocess.run([str(b / "xenogears"), str(b / "data.bin"), str(b / "heap.bin")], check=True)
        s = b / "state.xgs"
        s.write_bytes(state_bytes([("mem.testmod.data", (b / "data.bin").read_bytes()),
                                   ("mem.heap", (b / "heap.bin").read_bytes())]))
        builds[name] = (b, cn.Schema(b), s)
    (bb, sb, stb), (ab, sa, sta) = builds["before"], builds["after"]
    rules = sa.rules
    kinds = sorted({(r["kind"], next(k for k in ("field", "var", "typename", "fn", "tag", "fields", "vars") if k in r))
                    for r in rules["list"]})
    check(sb.rules["revision"] == 1 and rules["revision"] == 2 and rules["language"] == 1,
          f"rules: the revisions and the language ({sb.rules['revision']}, {rules['revision']})")
    check(sb.rules["list"] and all(r["kind"] == "hashes" for r in sb.rules["list"]) and
          kinds == sorted([("default", "field"), ("default", "var"), ("hashes", "field"), ("removed", "fields"),
                           ("removed", "vars"), ("reset", "field"), ("reset", "var"), ("values", "field"),
                           ("values", "var"), ("was", "field"), ("was", "fn"), ("was", "typename"), ("was", "var")]),
          f"rules: the kinds in the schema ({kinds})")
    was = next(r for r in rules["list"] if r["kind"] == "was" and "field" in r)
    check(was["field"] == "pc:pcNew" and was["old"] == "pc:pcOld" and was["rev"] == 2 and was["tids"] and
          was["type"] == "Keep", f"rules: a member's rename, by its keys and the type's entries ({was})")

    # the C converter (port/src/system/stateconvert.c), built here: it must write the same bytes and count the same
    exe = d / "stateconverttest"
    sysdir = ROOT / "port/src/system"
    built = subprocess.run(["cc", "-std=gnu17", "-O1", "-w", "-DXG_TRACE_STATE_GUARD",
                            "-o", str(exe), str(sysdir / "test/stateconverttest.c"),
                            *(str(sysdir / f) for f in ("stateconvert.c", "stateschema.c", "json.c", "statecodec.c"))],
                           capture_output=True, text=True)
    check(built.returncode == 0, f"rules: the C converter builds ({built.stderr[-600:]})")

    def convert(src, ssrc, tmpl, sdst):
        doc, enc = cn.encode(src, ssrc)
        doc = json.loads(json.dumps(doc))
        body, dec = cn.decode(doc, sdst, tmpl, writer=ssrc)
        out = d / "converted.xgs"
        cn.write_state(tmpl, body, out)
        got = d / "converted-c.xgs"
        r = subprocess.run([str(exe), "convert", str(src), str(ssrc.exe.parent / "state_schema.json"), str(tmpl),
                            str(sdst.exe.parent / "state_schema.json"), str(got)], capture_output=True, text=True)
        rows = {"encode": {}, "decode": {}, "rule": {}}
        for line in r.stdout.splitlines()[1:]:
            side, n, text = line.split(" ", 2)
            rows[side][text] = int(n)
        check(r.returncode == 0 and got.read_bytes() == out.read_bytes() and
              (rows["encode"], rows["decode"], rows["rule"]) == (dict(enc.warn), dict(dec.warn), dict(dec.applied)),
              f"rules: the C converter as statecanon ({ssrc.exe.parent.name} into {sdst.exe.parent.name}): "
              f"{r.stderr.strip()[:300]} C {rows}, statecanon {dict(dec.warn)} {dict(dec.applied)}")
        back, _ = cn.encode(out, sdst)  # what the reader then holds, by identity
        return {r["id"]: r["v"] for r in back["records"] if "v" in r}, back, dec

    fwd, fdoc, fdec = convert(stb, sb, sta, sa)
    keep = fwd["testmod:pc:pcKeep"]
    check(keep["pc:pcNew"] == 11, f"forward: a renamed member ({keep})")
    check(keep["pc:pcMode"] == 7, f"forward: a value mapped old to new (1 -> 7) ({keep['pc:pcMode']})")
    check(keep["pc:pcMood"] == 0, f"forward: a reset member not carried ({keep['pc:pcMood']})")
    check(keep["pc:pcLevel"] == 3, f"forward: an added member gets its default ({keep['pc:pcLevel']})")
    check(keep["pc:pcWide"] == -3, f"forward: a widened integer keeps its value ({keep['pc:pcWide']})")
    check(bytes.fromhex(keep["pc:pcBytes"]["x"]) == bytes([1, 0, 2, 0, 3, 0, 255, 0]),
          f"forward: an integer array's elements widened by value ({keep['pc:pcBytes']})")
    check(keep["pc:pcPair"] == {"pc:lo": 1, "pc:hi": 2}, f"forward: an int become a struct, by its bytes ({keep['pc:pcPair']})")
    check(keep["pc:pcShape"] is None, f"forward: an int become a pointer, not carried ({keep['pc:pcShape']})")
    check(fwd.get("testmod:pc:pcNewVar") == 41, "forward: a renamed variable")
    check(fwd.get("testmod:pc:pcResetVar") == 0 and fwd.get("testmod:pc:pcAddedVar") == 12 and
          fdec.warn.get("variable reset by a state rule (not carried)") == 1 and
          fdec.warn.get("variable not in the state (given its default)") == 1,
          f"forward: a reset variable not carried, an added one its default ({dict(fdec.warn)})")
    check(bytes.fromhex(fwd["testmod:pc:pcLevelVar"]["x"]) == bytes([8, 0, 0, 0]),
          f"forward: a variable's int become a short array, by value; its first element mapped 0 -> 8 "
          f"({fwd['testmod:pc:pcLevelVar']})")
    check(fwd["testmod:80100000"]["+0"] == 0x12345678, f"forward: a game member retyped, by its PS1 bytes ({fwd['testmod:80100000']})")
    check(fwd["testmod:pc:pcFn"]["fn"] == "fn:tickNew", f"forward: a pointer to a renamed function ({fwd['testmod:pc:pcFn']})")
    blk = fdoc["heap"]["blocks"][0]
    check(blk["parts"][0]["t"]["name"] == "NewThing" and blk.get("pct") == cn.type_hash("NewThing"),
          f"forward: a heap block of a renamed type, its header's hash the new name's ({blk})")
    rng = fwd["testmod:pc:pcStateRanges"]["pc:ranges"][0]
    check(rng["pc:type"] == cn.type_hash("NewThing"), f"forward: a recorded range's type hash (PC_STATE_HASHES) ({rng})")
    check(fdec.warn.get("field reset by a state rule (not carried)") == 1 and
          fdec.warn.get("value of another type in the state (not carried)") == 1 and
          fdec.applied.get("renamed by a state rule") == 3 and fdec.applied.get("values mapped by a state rule") == 2 and
          fdec.applied.get("carried by its PS1 bytes") == 1 and fdec.applied.get("type hash remapped by a state rule") == 2,
          f"forward: what the rules did, counted ({dict(fdec.warn)}, {dict(fdec.applied)})")

    bwd, bdoc, bdec = convert(sta, sa, stb, sb)
    keep = bwd["testmod:pc:pcKeep"]
    check(keep["pc:pcOld"] == 11, f"backward: a renamed member, by the newer writer's rule ({keep})")
    check(keep["pc:pcMode"] == 1, f"backward: a value mapped new to old (7 -> 1) ({keep['pc:pcMode']})")
    check(keep["pc:pcGone"] == 4, f"backward: a member the newer build removed gets its rule's value ({keep['pc:pcGone']})")
    check(keep["pc:pcMood"] == 0, f"backward: a reset member not carried ({keep['pc:pcMood']})")
    check(keep["pc:pcWide"] == -3 and bytes.fromhex(keep["pc:pcBytes"]["x"]) == bytes([1, 2, 3, 255]),
          f"backward: narrowed back by value ({keep['pc:pcWide']}, {keep['pc:pcBytes']})")
    check(keep["pc:pcPair"] == 0x00020001 and keep["pc:pcShape"] == 0, f"backward: the struct by its bytes, the pointer "
          f"not carried ({keep['pc:pcPair']:#x}, {keep['pc:pcShape']})")
    check(bwd.get("testmod:pc:pcResetVar") == 0 and bwd.get("testmod:pc:pcDropped") == 21 and
          bdec.warn.get("variable removed by a later build (given the value its rule names)") == 1,
          f"backward: a reset variable not carried, a removed one the newer writer's value ({dict(bdec.warn)})")
    check(bwd.get("testmod:pc:pcOldVar") == 41 and bwd.get("testmod:pc:pcLevelVar") == 0,
          f"backward: a renamed variable; a mapped one 8 -> 0 ({bwd.get('testmod:pc:pcLevelVar')})")
    check(bwd["testmod:80100000"]["+0"] == {"x": "78563412", "w": 1}, f"backward: the game member's PS1 bytes ({bwd['testmod:80100000']})")
    check(bwd["testmod:pc:pcFn"]["fn"] == "fn:tickOld", "backward: the function by its old name")
    blk = bdoc["heap"]["blocks"][0]
    check(blk["parts"][0]["t"]["name"] == "OldThing" and blk.get("pct") == cn.type_hash("OldThing") and
          bwd["testmod:pc:pcStateRanges"]["pc:ranges"][0]["pc:type"] == cn.type_hash("OldThing"),
          f"backward: the heap block and the recorded range by the old type name ({blk})")
    # the same build both ways: nothing applies
    same, _, sdec = convert(sta, sa, sta, sa)
    check(not sdec.applied and not sdec.warn and same["testmod:pc:pcKeep"]["pc:pcMode"] == 7, "the same revision: no rule")

    # a tag's rename, and a renamed game function found by its retail address (schemas edited: the program has no
    # host part and no retail function)
    raw = json.load(gzip.open(ab / "state_schema.json.gz", "rt"))
    raw["parts"] = {"hw": "system/hw.c"}
    raw["rules"]["list"].append({"kind": "was", "rev": 2, "tag": "hw.newName", "old": "hw.oldName", "at": "-"})
    raw["functions"] = [{**f, "retail": 0x80010000} if f["name"] == "tickNew" else f for f in raw["functions"]]
    rs = cn.Rules({"revision": 1, "list": []}, raw["rules"])
    check(rs.forward and rs.tag_source("hw.newName") == "hw.oldName" and rs.tag_source("hw.other") == "hw.other",
          "a tag's rename, forward")
    rs = cn.Rules(raw["rules"], {"revision": 1, "list": []})
    check(rs.backward and rs.tag_source("hw.oldName") == "hw.newName" and rs.tag_source("hw.newName") is None,
          "a tag's rename, backward (the newer writer's own name is another thing to the older reader)")
    edited = d / "rules-edited"
    edited.mkdir()
    (edited / "state_schema.json.gz").write_bytes(gzip.compress(json.dumps(raw).encode()))
    se = cn.Schema(edited)
    check(se.fn_address("fn:80010000:func_80010000") == se.fn_address("fn:tickNew") and
          se.fn_address("fn:80020000:func_80020000") is None,
          "a renamed game function by its retail address alone")
    rs = cn.Rules({"revision": 0, "list": [{"kind": "someday"}]}, {"revision": 3, "list": [{"kind": "someday", "rev": 2}]})
    check(rs.unknown == 1 and not rs.active, "a rule of a kind this converter does not know: ignored, counted")

    # the gate: a macro this tool does not know, a rule naming nothing, an old name still in use
    bad = d / "rules-bad"
    bad.mkdir()
    (bad / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
    text = RULES_SOURCE
    for k, v in RULES_AFTER.items():
        text = text.replace(k, v)
    text = text.replace("PC_STATE_DEFAULT(Keep, pcLevel, 3)", "PC_STATE_DEFAULT(Keep, pcLevel, 3)\n"
                        "PC_STATE_SOMEDAY(2, Keep, pcLevel)\nPC_STATE_WAS(2, Keep, pcNope, \"pcOld2\")\n"
                        "PC_STATE_WAS(2, Keep, pcMode, \"pcMood\")\nPC_STATE_VALUES(3, Keep, pcMode, ((1, 2)))\n"
                        "PC_STATE_DEFAULT(Keep, pcPair, 1)")
    (bad / "thing.c").write_text(text.replace("#define PC_STATE_HASHES(T, member)",
                                              "#define PC_STATE_HASHES(T, member)\n#define PC_STATE_SOMEDAY(a, b, c)"))
    subprocess.run(["cc", "-g", "-O0", "-no-pie", "-w", "-o", str(bad / "xenogears"), str(bad / "thing.c")], check=True)
    r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(bad), "--source", str(bad)],
                       capture_output=True, text=True)
    found = [p for p in ("PC_STATE_SOMEDAY", "no member pcNope", "is a member of Keep", "revision 3",
                         "not an integer member") if p in r.stdout]
    check(r.returncode == 1 and len(found) == 5, f"the gate refuses unknown macros and bad rules ({found}):\n"
          f"{r.stdout[-1200:]}")


def state_body(chunks: list[tuple[str, bytes]]) -> bytes:
    return b"".join(bytes([len(t)]) + t.encode() + struct.pack("<I", len(d)) + d for t, d in chunks)


def state_bytes(chunks: list[tuple[str, bytes]]) -> bytes:
    body = state_body(chunks)
    head = bytearray(256)
    head[:8] = b"XGSTATE\0"
    struct.pack_into("<II", head, 8, 1, 256)
    head[32:35] = b"US\0"
    struct.pack_into("<Q", head, 200, len(body))
    struct.pack_into("<Q", head, 208, cn.state_hash(body))
    blocks = struct.pack("<II", len(body), len(body)) + body
    struct.pack_into("<Q", head, 224, len(blocks))
    return bytes(head) + blocks


def chunk_checks(d: Path, a, check) -> None:
    """Repeated host parts, including a raw occurrence, and a queue whose count comes from the writer."""
    s = copy.deepcopy(a)
    s.parts = {"hw": "thing.c"}
    s.platform = {("thing.c", "tick"): s.by_name["pcTick"], ("thing.c", "queue"): s.by_name["pcQueue"]}
    src, dst = d / "chunks-a.xgs", d / "chunks-b.xgs"

    def cross(left, right, writer=s, reader=s):
        src.write_bytes(state_bytes(left))
        dst.write_bytes(state_bytes(right))
        return cn.crosscheck(src, writer, dst, reader)

    def compare(left, right):
        return cn.compare(state_body(left), state_body(right), s)

    one, two = [("hw.tick", struct.pack("<I", i)) for i in (1, 2)]
    check(compare([one], [two]) == ["  hw.tick: 1 bytes differ"] and cross([one], [two])[0] == ["  hw.tick: 1 bytes"],
          "a single tick keeps its original label")
    ticks = [one, two]
    lines, st = cross(ticks, ticks)
    check(not compare(ticks, ticks) and not lines and st["checked"] == 8 and st["differing"] == 0,
          f"equal repeated ticks ({lines}, {st})")
    changed = [two, two]
    check(any("hw.tick[0]" in line for line in compare(ticks, changed)), "compare: the first tick changed")
    lines, st = cross(ticks, changed)
    check(any("hw.tick[0]" in line for line in lines) and st["checked"] == 8 and st["differing"] == 1,
          f"crosscheck: the first tick changed ({lines}, {st})")

    extra = [one, ("hw.queue", bytes(4))]
    for left, right, tag, side in ((ticks, [two], "hw.tick[1]", "B"), ([one], extra, "hw.queue", "A"),
                                   (extra, [one], "hw.queue", "B")):
        for name, lines in (("compare", compare(left, right)), ("crosscheck", cross(left, right)[0])):
            check(any(tag in line and f"missing in {side}" in line for line in lines),
                  f"{name}: missing {tag} in {side} ({lines})")

    wide = [("wide.wide.target", b"upper"), ("wide.wide.target", b"middle")]
    other = [("wide.wide.target", b"lower"), wide[1]]
    check(compare(wide, other), "compare: change the first raw repeat")
    check(compare(wide, wide[1:]), "compare: drop the first raw repeat")
    lines, st = cross(wide + [("mem.stack", b"a")], other + [("mem.stack", b"b")])
    check(not lines and not st["checked"], f"crosscheck: raw parts and stack left out ({lines}, {st})")
    mixed = [("hw.tick", b"a"), one]
    lines, st = cross(mixed, [("hw.tick", b"b"), two])
    check(any("hw.tick[1]" in line for line in lines) and st["checked"] == 4 and st["differing"] == 1,
          f"only the typed tick differs ({lines}, {st})")

    newer = copy.deepcopy(s)
    newer.platform["thing.c", "count"] = newer.platform.pop(("thing.c", "tick"))
    newer.rules = {"revision": 1, "list": [{"kind": "was", "rev": 1, "tag": "hw.count", "old": "hw.tick"}]}
    renamed = [("hw.count", b"b"), ("hw.count", one[1])]
    for left, right, writer, reader in ((mixed, renamed, s, newer), (renamed, mixed, newer, s)):
        lines, st = cross(left, right, writer, reader)
        check(not lines and st["checked"] == 4, f"renamed raw and typed ticks ({lines}, {st})")

    data = ("mem.testmod.data", (s.exe.parent / "data.bin").read_bytes())
    heap = (s.exe.parent / "heap.bin").read_bytes()
    before = [data, ("mem.heap", heap)]
    after = [data, ("mem.heap", heap[:-1] + b"x")]
    check(not compare(before, after) and not cross(before, after)[0], "unused heap bytes masked in both comparisons")

    # A section containing just the tick, with its first byte marked as scratch.
    addr = s.by_name["pcTick"]["addr"]
    s.sections["testmod.data"] = (addr, addr + 4)
    s.scratch = [(addr, addr + 1)]
    section = [("mem.testmod.data", bytes(4))]
    scratch = [("mem.testmod.data", one[1])]
    lines, st = cross(section, scratch)
    check(not compare(section, scratch) and not lines and st["checked"] == 4, "scratch bytes ignored in both comparisons")
    for left, right in ((section + [one], [one]), ([one], section + [one])):
        lines, _ = cross(left, right)
        check(any("mem.testmod.data" in line and "missing" in line for line in lines),
              f"crosscheck: missing typed section ({lines})")

    short = [("hw.queue", struct.pack("<I", 1))]
    long = [("hw.queue", struct.pack("<III", 1, 2, 3))]
    for left, right in ((long, short), (short, long)):
        lines = compare(left, right)
        check(any("hw.queue" in line and "size" in line and "4" in line and "12" in line for line in lines),
              f"compare: queue size mismatch ({lines})")
        lines, st = cross(left, right)
        check(any("hw.queue" in line and "size" in line and "4" in line and "12" in line for line in lines)
              and not st["checked"] and not st["differing"], f"crosscheck: queue size mismatch ({lines}, {st})")


def heap_capacity_checks(d: Path, schema, check) -> None:
    """Two 8-byte Targets grow to 16 bytes each in the reader, pushing the raw tail and end marker along."""
    targets = {"t": {"name": "Target"}, "v": [{"+0": 1, "+4": 2}, {"+0": 3, "+4": 4}]}
    tail = bytes(range(16))
    live = {"u": 10, "pin": 0, "ty": 0, "size": 32, "parts": [targets, {"x": tail.hex()}]}
    end = {"end": True, "next": {"hb": 1}, "bits": 1 << 21}
    sentinel = b"after heap"
    doc = {"records": [], "heap": {"first": 16, "blocks": [live, end]},
           "raw": [{"tag": "sentinel", "b64": base64.b64encode(sentinel).decode()}]}
    canon = d / "heap.xgc"
    canon.write_bytes(gzip.compress(json.dumps(doc).encode()))

    def decode(size):
        tmpl, out = d / "heap-template.xgs", d / f"heap-{size}.xgs"
        tmpl.write_bytes(state_bytes([("mem.heap", bytes(size)), ("sentinel", bytes(len(sentinel)))]))
        r = subprocess.run([sys.executable, str(ROOT / "tools/statecanon.py"), "decode", str(canon),
                            str(schema.exe.parent), str(tmpl), str(out)], capture_output=True, text=True)
        return r, out

    failures = []
    for size, what, needed in ((48, "block 0 payload", 64), (64, "end marker header", 80)):
        r, out = decode(size)
        message = f"statecanon: heap {what} needs {needed} bytes in mem.heap, {size} available"
        if r.returncode != 1 or r.stderr.strip() != message or out.exists():
            failures.append(f"{size} bytes: exit {r.returncode}, stderr {r.stderr.strip()!r}, output exists {out.exists()}")
    check(not failures, f"oversized heap should be refused without writing: {failures}")

    r, out = decode(80)
    check(r.returncode == 0, f"exact-fit heap: {r.stderr}")
    _, body = cn.sc.read_state(out)
    chunks = cn.sc.chunks(body)
    check([(tag, n) for tag, _, n in chunks] == [("mem.heap", 80), ("sentinel", len(sentinel))],
          f"exact-fit heap and following chunk: {chunks}")
    (_, at, size), (_, after, _) = chunks
    heap = body[at:at + size]
    check(heap[48:64] == tail, "exact-fit heap: raw bytes after the enlarged Targets")
    check(heap[64:] == struct.pack("<QII", schema.regions["heapArena"][0] + 80, 1 << 21, 0),
          "exact-fit heap: the end marker points to itself")
    check(body[after:] == sentinel, "exact-fit heap: the following chunk's bytes")


def cut_heap_checks(d: Path, schema, check) -> None:
    """A loaded file the game cut at a multiple of 4 only (shrinkAllocation): the blocks made behind it keep their
    places between two multiples of 8, whether its own block stays as it was or its two Targets grow (8 bytes to 16)."""
    targets = {"t": {"name": "Target"}, "v": [{"+0": 1, "+4": 2}, {"+0": 3, "+4": 4}]}
    file, behind = bytes(range(20)), bytes(range(100, 116))
    live = {"u": 10, "pin": 0, "ty": 0x20}
    new = {"field missing in the state (left zero)": 2}  # each Target's m8_next
    for what, parts, own, second, warn in (("as it was", [{"x": bytes(16).hex()}, {"x": file.hex()}], 32, 68, {}),
                                           ("grown", [targets, {"x": file.hex()}], 48, 100, new)):
        blocks = [{**live, "size": 36, "parts": parts}, {**live, "size": 16, "parts": [{"x": behind.hex()}]},
                  {"free": 12, "pin": 0, "ty": 0x21}, {"end": True, "next": {"hb": 3}, "bits": 1 << 21}]
        tmpl, size = d / "cut-template.xgs", second + 60
        tmpl.write_bytes(state_bytes([("mem.heap", bytes(size))]))
        body, dec = cn.decode({"records": [], "heap": {"first": 16, "blocks": blocks}, "raw": []}, schema, tmpl)
        (_, at, n), = cn.sc.chunks(body)
        heap, lo = body[at:at + n], schema.regions["heapArena"][0]
        check(n == size and heap[own:own + 20] == file, f"a cut block {what}: the file's bytes")
        check(second % 8 == 4 and heap[second:second + 16] == behind, f"a cut block {what}: the block behind it")
        nexts = [struct.unpack_from("<Q", heap, x - 16)[0] - lo for x in (16, second, second + 32, second + 60)]
        check(nexts == [second, second + 32, second + 60, second + 60], f"a cut block {what}: the chain is {nexts}")
        check(dict(dec.warn) == warn, f"a cut block {what}: {dict(dec.warn)}")


def write_state_checks(d: Path, check) -> None:
    """The game tries a trusted state's exact moment first. A conversion must drop the template's moment."""
    sc = cn.sc
    moment = state_bytes([("sentinel", b"old")])
    exact = b"XGEXACT\0" + struct.pack("<IIQ", 1, 0, len(moment)) + moment
    exact += struct.pack("<Q", len(exact) + 8)
    thumb = sc.pack(b"thumb")
    template = bytearray(state_bytes([("sentinel", b"anchor")]))
    struct.pack_into("<I", template, 180, sc.FLAG_EXACT)
    struct.pack_into("<I", template, 216, len(thumb) + len(exact))
    template[sc.HEADER_SIZE:sc.HEADER_SIZE] = thumb + exact
    check(sc.exact_state(template) == moment, "write_state: the template carries the old exact moment")

    tmpl, out = d / "template.xgs", d / "written.xgs"
    key_file = d / "test.key"
    key = sc.test_key(key_file)
    body = state_body([("sentinel", b"new")])
    tmpl.write_bytes(sc.sign(bytes(template), key))
    check(sc.exact_state(tmpl.read_bytes()) == moment, "write_state: the old moment precedes the template's MAC")
    cn.write_state(tmpl, body, out)
    data = out.read_bytes()
    head, written = sc.read_state(out)
    check(not head["flags"] & sc.FLAG_EXACT, "write_state: the exact flag is clear")
    check(sc.exact_state(data) is None, "write_state: the old exact moment is gone")
    check(struct.unpack_from("<I", data, 216)[0] == len(thumb) and data[sc.HEADER_SIZE:sc.thumb_end(data)] == thumb,
          "write_state: only the thumbnail remains before the body")
    check(written == body, "write_state: the converted body")

    tmpl.write_bytes(template)
    cn.write_state(tmpl, body, out, key_file)
    data = out.read_bytes()
    check(sc.signed(data, key), "write_state: the MAC signs the conversion")
    check(sc.exact_state(data) is None, "write_state: the signed conversion has no exact moment")
    check(sc.read_state(out)[1] == body, "write_state: the signed conversion's body")


# statecanon sig_fits: (the pointer's signature, the function's, fits); port/src/system/test/stateschematest.c has
# the same table for stateSchemaSigFits
SIG_FITS = [
    ("v(ps:Pair;)", "v(ps:Pair;)", True), ("v(ps:Pair;)", "v(pv)", True), ("v(ps:Pair;,i4)", "v()", True),
    ("v(pu1,pi2,i2)", "i4(pu4)", True), ("v(ps:Pair;)", "v(i4)", False), ("v()", "v(i4)", False),
    ("v(i4)", "v(u1)", True), ("v(i4)", "v(f4)", False), ("v(f8)", "v(f4)", True),
    ("v(f4)", "v(f16)", False), ("v(s:Pair;)", "v(s:Pair;)", True), ("v(s:Pair;)", "v(s:Other;)", False),
    ("i4()", "v()", False), ("i4()", "u1()", True), ("pv()", "i8()", False),
    ("pv()", "ps:Pair;()", True), ("v(?)", "v(i4,pi1)", True), ("v(?)", "i4(i4)", True),
    ("pv(?)", "i4(i4)", False), ("i4(i4)", "i4(?)", True), ("v(?)", "v(...)", True),
    ("i4(pi1,...)", "i4(pi1)", True), ("i4(pi1)", "i4(pi1,...)", False), ("pFv(i4)(?)", "pFv(u4)(u1)", True),
    ("v(pFv(?))", "v(pFv(i4))", True), ("v(s:vector<a, b>;,x)", "v(s:vector<a, b>;)", True),
    ("v(x)", "v(pv)", False), ("v(ps:Pair;)", None, False), ("(?)", "(i4)", False),
    ("v(?", "v(?", True), ("v?", "vi4", False), ("v(?)x", "v(i4)x", False),
    ("v(i4,)", "v(i4)", False), ("v(q)", "v()", False), ("v()", "pv()", True),
    ("v()", "s:Pair;()", False), ("v()", "f16()", False), ("s:Pair;()", "s:Pair;(i4)", False),
]


def sig_checks(states, a, b, doc, check) -> None:
    """Function pointers by signature (xg-89ft.63): the schema records each function pointer type's and each
    function's; one carried across layouts is carried onto a function of its signature, and refused onto one of
    another, but not by a schema from before signatures."""
    for want, have, fits in SIG_FITS:
        check(cn.sig_fits(want, have) == fits, f"sig_fits({want!r}, {have!r}) is {fits}")
    fn_types = [t for t in b.types.values() if t["k"] == "ptr" and t.get("fn")]
    tick = [f for f in b.funcs.values() if f["name"] == "tick"]
    check(b.signatures == cn.SIG_FORMAT and fn_types and all(t.get("sig") == "v()" for t in fn_types) and
          len(tick) == 1 and tick[0].get("sig") == "v()",
          f"signatures: void (*)(void) and tick's ({[t.get('sig') for t in fn_types]}, {tick})")
    check(cn.sig_parts("p" * 70 + "v()") is None and cn.sig_parts("v(" + ",".join(["i4"] * 129) + ")") is None,
          "sig_parts: a signature nested or long past stateschema.c's limits is none")
    why = "function pointer to a function of another type (not carried)"
    other = copy.deepcopy(b)
    next(f for f in other.funcs.values() if f["name"] == "tick")["sig"] = "v(pv)"
    _, dec = cn.decode(json.loads(json.dumps(doc)), other, states[1], writer=a)
    check(dec.warn.get(why, 0) >= 1, f"a function pointer onto a function of another signature: not carried ({dict(dec.warn)})")
    other.signatures = 0
    _, dec = cn.decode(json.loads(json.dumps(doc)), other, states[1], writer=a)
    check(why not in dec.warn, f"a schema from before signatures: not checked by them ({dict(dec.warn)})")
    # code known by its symbols alone (LTO left it no entry): by its name's signature
    other = copy.deepcopy(b)
    del other.funcs[tick[0]["addr"]]
    for name_sig, carried in (("v()", True), ("i4(i4)", False)):
        other.symbol_sigs = {"tick": name_sig}
        _, dec = cn.decode(json.loads(json.dumps(doc)), other, states[1], writer=a)
        check((why not in dec.warn) == carried, f"a function known by its symbol, {name_sig}: "
              f"{'carried' if carried else 'not carried'} ({dict(dec.warn)})")


def part_checks(a, check) -> None:
    """A host part's tag names a variable of the part's file or of a file whose StateIo the part's calls (the schema's
    part_more), never another file's of that name (xg-89ft.89: quit_at.c's local double "quitat.at" was typed as
    extras/models.cpp's at, a pointer, and dropped as one)."""
    s = copy.deepcopy(a)
    va, vb = [v for v in s.vars if v.get("tid") in s.types][:2]
    s.parts = {"quitat": "system/quit_at.c", "speed": "system/battlespeed.c"}
    s.part_more = {"speed": ["system/fieldspeed.c"]}
    s.platform = {("extras/models.cpp", "at"): va, ("system/fieldspeed.c", "fieldMovie"): vb}
    s.by_name = {"at": va, "fieldMovie": vb}
    check(cn.part_target(s, "quitat.at") is None, "a part's tag naming another file's variable: none of the schema's")
    pt = cn.part_target(s, "speed.fieldMovie")
    check(pt is not None and pt[0] is vb and pt[1] == [] and pt[3] == 0, "a variable of a file the part's StateIo reaches")
    check(cn.part_target(s, "speed.at") is None and cn.part_target(s, "quitat.fieldMovie") is None,
          "another part's file, or one no part reaches: none")
    s.part_more = {}
    check(cn.part_target(s, "speed.fieldMovie") is None, "a schema without part_more: the part's own file only")


def counted_int_checks(a, check) -> None:
    """List's count and flags followed by integers in place of its pointers."""
    tid = a.type_names["List"]

    def schema(fmt):
        s = copy.deepcopy(a)
        _, field, _ = cn.counted_rule(s, tid)
        width = struct.calcsize(fmt)
        s.types["item"] = {"k": "int", "size": width, "signed": fmt.islower()}
        s.types[field["type"]].update(of="item", size=width)
        s.types[tid]["size"] = field["off"] + width
        return s

    unsigned, signed = (1, 2, 255), (-3, 2, -128)
    sentinel = b"\xa5\x5a"
    for src, dst, values, want in (("H", "B", unsigned, unsigned), ("B", "H", unsigned, unsigned),
                                   ("b", "h", signed, signed), ("h", "b", signed, signed),
                                   ("B", "h", unsigned, (1, 2, -1)), ("b", "H", signed, (253, 2, 128)),
                                   ("H", "H", unsigned, unsigned)):
        writer, reader = schema(src), schema(dst)
        mem = struct.pack("<ii3" + src, 3, 0, *values) + sentinel
        enc = cn.Encoder(writer)
        block = cn.block_layout(writer, mem, 0, len(mem), {"tid": tid}, [])
        parts = [cn.encode_part(enc, mem, p["off"], p) for p in block]
        dec = cn.Decoder(reader, writer)
        layout, size = cn.layout_parts(reader, parts, dec)
        buf = bytearray(size)
        # Write the following part first so it cannot repair an overrun by the array.
        cn.put_parts(dec, parts[::-1], layout[::-1], buf, 0)
        got = struct.unpack_from("<3" + dst, buf, 8)
        label = f"counted integers {src} -> {dst}"
        check(len(buf) == size, f"{label}: buffer length {len(buf)}, expected {size} ({buf.hex()})")
        following = buf[layout[1]["off"]:]
        check(following == sentinel, f"{label}: following part {following.hex()}, expected {sentinel.hex()}")
        check(got == want, f"{label}: got {got}, expected {want}")


def number_checks(states, a, b, doc, check) -> None:
    """A pointer to struct HwEventArg (never defined; hw.c's event queue) holds an address or a plain number: a
    conversion carries the number as it is (xg-89ft.80; the crosscheck shows it in b's bytes), where a pointer to
    anything else holding one is not carried (xg-89ft.6)."""
    marks = [t for t in b.types.values() if t.get("name") == "HwEventArg"]
    check(len(marks) == 1 and marks[0]["k"] == "struct" and not marks[0]["fields"],
          f"the never-defined HwEventArg in the schema ({marks})")
    why = "pointer to nothing known (not carried)"
    _, dec = cn.decode(json.loads(json.dumps(doc)), b, states[1], writer=a)
    check(why not in dec.warn, f"a number in a pointer to HwEventArg: carried ({dict(dec.warn)})")
    other = copy.deepcopy(b)
    next(t for t in other.types.values() if t.get("name") == "HwEventArg")["name"] = "Other"
    _, dec = cn.decode(json.loads(json.dumps(doc)), other, states[1], writer=a)
    check(dec.warn.get(why) == 1, f"a number in a pointer to another type: not carried ({dict(dec.warn)})")


def hardening_checks(a, check) -> None:
    """Parity hardening checks in statecanon.py: negative ptrs/otags count, negative arena hdr, AV_SEL tail zeroing."""
    # 1. layout_part with negative count on ptrs/otags returns None (never negative size).
    mem = bytes(64)
    for spec in ("ptrs", "otags"):
        check(cn.layout_part(a, mem, 0, 64, spec, -1) is None,
              f"layout_part({spec}, count=-1) returns None")
        check(cn.layout_part(a, mem, 0, 64, spec, 0) is None,
              f"layout_part({spec}, count=0) returns None")

    # 2. put_arena drops blocks with negative hdr, leaves bytes before off untouched, and clears next link.
    dec = cn.Decoder(a, a)
    dec.arena = {
        "base": 0x10000,
        "blocks": [
            {"hdr": 0, "data": 0x10020, "size": 16, "parts": [],
             "rec": {"f": 1, "m2": 2, "m4": 3, "pct": 0, "parts": []}},
            {"hdr": -16, "data": 0x10010, "size": 16, "parts": [],
             "rec": {"f": 4, "m2": 5, "m4": 6, "pct": 0, "parts": []}},
        ],
    }
    buf = bytearray(b"\xAA" * 32 + b"\xBB" * 128)
    cn.put_arena(dec, {"blocks": []}, buf, 32, 128)
    check(buf[:32] == b"\xAA" * 32, "put_arena: negative hdr does not overwrite bytes before pcSoundArena")
    check(int.from_bytes(buf[32 + 16:32 + 24], "little") == 0,
          "put_arena: block 0 next pointer does not point to dropped negative-hdr block 1")
    check(dec.warn.get("sound arena block past the arena's end (left out)", 0) == 1,
          f"put_arena: negative hdr emits decode warning ({dict(dec.warn)})")

    # 3. AV_SEL selected union zeroes unused tail bytes when a smaller view is active.
    s = copy.deepcopy(a)
    s.types["u_int"] = {"k": "int", "size": 4, "signed": False, "name": "u32"}
    s.types["u_arr"] = {"k": "arr", "of": "u_int", "n": 4, "size": 16}
    s.types["u_uni"] = {
        "k": "union", "size": 16, "name": "SmallBig", "owner": "port",
        "fields": [
            {"name": "small", "off": 0, "type": "u_int"},
            {"name": "big", "off": 0, "type": "u_arr"},
        ],
    }
    s.types["u_holder"] = {
        "k": "struct", "size": 16, "name": "SelHolder", "owner": "port",
        "fields": [
            {"name": "u", "off": 0, "type": "u_uni", "retail": None},
        ],
    }
    dec2 = cn.Decoder(s, s)
    ubuf = bytearray(b"\xDD" * 16)
    dec2.put("u_holder", {"pc:u": {"sel": "small", "v": 0x12345678}}, ubuf, 0, "u_holder")
    check(ubuf[:4] == struct.pack("<I", 0x12345678) and ubuf[4:] == bytes(12),
          f"selected union zeroes tail bytes past active view ({ubuf.hex()})")


def guard_checks(d: Path, states, a, check) -> None:
    """The reference decodes a function's address, but the guard ends a drawing list there.
    A second, unknown link already ends during decode. Both contribute to the same warning."""
    pair = d / "links"
    pair.mkdir()
    _, original = cn.sc.read_state(states[0])
    body = bytearray(original)
    start = next(off for tag, off, _ in cn.sc.chunks(body) if tag == "mem.testmod.data")
    holders = start + a.by_id["testmod:pc:pcHolders"]["addr"] - a.sections["testmod.data"][0]
    body[holders + 32:holders + 39] = body[holders + 16:holders + 23]  # first holder's tick
    struct.pack_into("<Q", body, holders + 40 + 32, 0x05000000DEAD0000)
    cn.write_state(states[0], body, pair / "a.xgs")
    shutil.copyfile(states[1], pair / "t.xgs")
    result = subprocess.run([sys.executable, str(ROOT / "tools/test_stateconvert_c.py"), "--a", str(d / "a"),
                             "--b", str(d / "b"), "--converter", str(d), str(pair)], capture_output=True, text=True)
    check(result.returncode == 0 and "guard {'link to nothing known (the list ends there)': 1}" in result.stdout,
          f"decoded and guarded links compared separately: {result.stdout} {result.stderr}")


def camera_track_checks(d: Path, check) -> None:
    """One track pool shared by the camera and bones, in processes with different load biases."""
    exe = d / "stateconverttest"
    kinds = (0, 1, 2, 3, 0x31, 1, 1, 0x31)
    stride = 32
    numbers = [struct.pack("<6h", 470 + i, -123, 800, 7, -91, 4) for i in range(5)]
    unknown = "pointer to nothing known (kept as a number: same build only)"
    dropped = "pointer to nothing known (not carried)"
    every = "union TrackData encoded through every view"
    name = "sMechaInitVar2Sub"
    schema = {
        "version": "us", "exe": str(exe), "parts": {}, "functions": [],
        "sections": {"main.data": [0x1000, 0x1010], "battle.bss": [0x2000, 0x2050]},
        "regions": {"heapArena": [0x4000, 0x4200]},
        "variables": [
            {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
            {"name": "samples", "addr": 0x1008, "size": 8, "tid": "bytes", "module": "main", "section": "data"},
            {"name": "mechaEventAnimTracks", "addr": 0x2008, "size": 72, "tid": "slots", "module": "battle", "section": "bss"}],
        "types": {
            "byte": {"k": "int", "size": 1}, "short": {"k": "int", "size": 2, "signed": True},
            "bytes": {"k": "arr", "of": "byte", "n": 8, "size": 8},
            "p": {"k": "ptr", "size": 8, "to": "byte"}, "trackPtr": {"k": "ptr", "size": 8, "to": "track"},
            "slots": {"k": "arr", "of": "trackPtr", "n": 9, "size": 72},
            "stream": {"k": "struct", "size": 16, "fields": [
                {"name": "start", "type": "p", "off": 0}, {"name": "cursor", "type": "p", "off": 8}]},
            "values": {"k": "struct", "size": 12, "fields": [
                {"name": f"x{i}", "type": "short", "off": 2 * i} for i in range(6)]},
            "u": {"k": "union", "name": "TrackData", "size": 16, "fields": [
                {"name": "stream", "type": "stream", "off": 0}, {"name": "v", "type": "values", "off": 0}]},
            "track": {"k": "struct", "name": name, "size": stride, "fields": [
                {"name": "m2_type", "type": "byte", "off": 2}, {"name": "m4", "type": "u", "off": 8}]}},
        "type_names": {name: "track"}, "heap_types": {"1234abcd": {"name": name, "spec": {"tid": "track"}}},
        "unions": {"track": {"name": name, "member": "m4", "selector": "m2_type", "views": ["stream"] * 3 + ["v"] * 6}},
        "symbols": [["samples", 0x1008, 8, "d"]], "ro": [[0x3000, 0x3010, 0]],
    }

    def state(path, bias, case):
        pool = bias + 0x4010
        end = pool + len(kinds) * stride + 16
        heap = bytearray(512)
        struct.pack_into("<QII", heap, 0, end, 2 << 21, 0x1234ABCD)
        struct.pack_into("<QII", heap, 16 + len(kinds) * stride, end, 1 << 21, 0)
        for i, kind in enumerate(kinds):
            off = 16 + i * stride
            heap[off + 2] = kind
            if i < 5:
                heap[off + 8:off + 20] = numbers[i]
            elif i == 6:
                struct.pack_into("<Q", heap, off + 8, 0xBAD000000)
            else:
                struct.pack_into("<QQ", heap, off + 8, bias + 0x1008, bias + 0x100B)
        slots = [pool + i * stride for i in (2, 0, 3, 4)] + [0] * 4 + [pool + stride]
        if case == "damaged":
            slots[4:8] = [pool, pool - 16, pool + 6 * stride + 8, 0xFFFF0000000040B0]
        chunks = [("mem.heap", heap), ("mem.main.data", struct.pack("<Q8s", pool, b"abcdefgh"))]
        if case != "no section":
            bss = struct.pack("<8x9Q", *slots)
            if case == "short slot" and path == src:
                bss = bss[:-1]  # zero-extending the last seven bytes would name track 1
            chunks.append(("mem.battle.bss", bss))
        path.write_bytes(state_bytes(chunks))
        conv.with_bias(path, bias, path)

    build = d / "tracks"
    src, dst, js = build / "src.xgs", build / "dst.xgs", build / "state_schema.json"
    got, trace, ref = build / "c.xgs", build / "guard.trace", build / "ref.xgs"
    for case in ("camera", "damaged", "short slot", "no section", "no slots", "other struct", "no v"):
        layout = copy.deepcopy(schema)
        if case == "no slots":
            layout["variables"][-1]["name"] = "spare"
        if case == "other struct":
            layout["types"]["track"]["name"] = layout["unions"]["track"]["name"] = "Other"
            layout["type_names"] = {"Other": "track"}
            layout["heap_types"]["1234abcd"]["name"] = "Other"
        if case == "no v":
            layout["types"]["u"]["fields"][1]["name"] = "other"
        conv.write_schema(build, layout)
        writer, reader = cn.Schema(build, conv.BIAS_R), cn.Schema(build, conv.BIAS_W)
        state(src, writer.bias, case)
        state(dst, reader.bias, case)
        body, ew, dw, dec, doc = conv.reference(src, writer, dst, reader, False, {})
        tracks = doc["heap"]["blocks"][0]["parts"][0]["v"]
        views = [t["pc:m4"].get("sel") for t in tracks]
        camera = case in ("camera", "damaged", "short slot")
        want = ["v"] * 5 if camera else ["stream"] * 3 + ["v" if case != "no v" else None, None]
        if case == "short slot":
            want[1] = "stream"
        want += ["stream", "stream", None]
        check(views == want, f"{case}: selected views for types {kinds}: {views}")
        heap = next(body[o:o + n] for tag, o, n in cn.sc.chunks(body) if tag == "mem.heap")
        values = [heap[o + 8:o + 24] for o in range(16, 16 + len(kinds) * stride, stride)]
        live = struct.pack("<QQ", reader.bias + 0x1008, reader.bias + 0x100B)
        check(values == [v + bytes(4) if want[i] == "v" else bytes(16) for i, v in enumerate(numbers)] +
              [live, bytes(16), live], f"{case}: camera numbers and bone streams: {values}")
        lost = 1 + (case == "damaged") + 2 * sum(v != "v" for v in want[:5])
        check(ew == {unknown: lost, every: want.count(None)} and dw == {dropped: lost},
              f"{case}: only unknown pointers and unselected unions warn: {ew}, {dw}")
        cn.write_state(dst, body, ref)
        r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, js, dst, js, False, got, trace)
        check(r.returncode == 0 and ce == ew and cd == dw and cr == dec.applied and not guard and
              trace.read_bytes() == body * 2 and got.read_bytes() == ref.read_bytes(),
              f"{case}: C bytes before and after the guard and warnings agree with Python: {r.stderr} {ce} {cd} {guard}")


def end_packet_checks(d: Path, check) -> None:
    """Compare both stages and the final file to Python. The unknown link accounts for the one loss."""
    exe = d / "stateconverttest"
    lost = "link to nothing known (the list ends there)"
    count = 5 << 56

    def chunks(packet, last, stackless=False):
        data = struct.pack("<4Q", 5, packet, count | packet, count | last)
        return [("mem.main.data", data), ("mem.stack.sp", struct.pack("<Q", 0 if stackless else 8)),
                ("mem.stack", b"" if stackless else b"frame123")]

    def layout(name, base, bias):
        packet = base + 0x2000
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "regions": {}, "functions": [],
            "sections": {"main.data": [base, base + 32]},
            "types": {"i": {"k": "int", "size": 4}, "tag": {"k": "otag", "name": "OTag", "size": 8},
                      "tags": {"k": "arr", "of": "tag", "size": 24, "n": 3}},
            "variables": [
                {"name": "safePointId", "addr": base, "size": 4, "tid": "i", "module": "main", "section": "data"},
                {"name": "links", "addr": base + 8, "size": 24, "tid": "tags", "module": "main", "section": "data"},
                {"name": "terminator", "addr": packet, "size": 8, "tid": "tag", "platform": "gpu/libgpu.c"}],
            "symbols": [["terminator", packet, 8, "d"]], "ro": [[base + 0x1000, base + 0x1010, 0]],
        }
        cn.rebase(schema, -bias)
        build = d / name
        conv.write_schema(build, schema)
        state = build / "state.xgs"
        state.write_bytes(state_bytes(chunks(packet, 0xDEAD0000)))
        conv.with_bias(state, bias, state)
        return state, cn.Schema(build, bias & cn.MASK64), build / "state_schema.json", packet

    got, trace, ref = d / "end-c.xgs", d / "end.trace", d / "end-ref.xgs"
    failures = []
    for wa, wb in ((0, 0), (conv.BIAS_W, -conv.BIAS_R)):
        a = layout("end-a", 0x400000, wa)
        b = layout("end-b", 0x1400000, wb)
        for (src, writer, js, _), (dst, reader, jt, packet) in ((a, b), (b, a)):
            cache = {}
            for stackless in (True, False):
                body, ew, dw, dec, doc = conv.reference(src, writer, dst, reader, stackless, cache)
                own, same = cn.decode(doc, writer, src)
                cn.write_state(dst, body, ref)
                r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, js, dst, jt, stackless, got, trace)
                if not (own == conv.body_of(src) and not same.warn and
                        body == state_body(chunks(packet, cn.PRIM_LINK, stackless)) and
                        r.returncode == 0 and ce == ew and cd == dw == {lost: 1} and cr == dec.applied and not guard and
                        trace.read_bytes() == body * 2 and got.read_bytes() == ref.read_bytes()):
                    failures.append((src.parent.name, writer.bias, stackless, r.stderr, dw, cd, guard))
    check(not failures, f"GPU end packet, forward and reverse, both stack modes and load biases: {failures}")


def main() -> int:
    if not shutil.which("cc"):
        print("statecanon tests: skipped (no C compiler)")
        return 0
    checks = 0

    def check(cond, what):
        nonlocal checks
        checks += 1
        if not cond:
            print(f"statecanon tests: FAIL {what}")
            sys.exit(1)

    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="statecanon_test.") as t:
        d = Path(t)
        builds, states = [], []
        for name, base in (("a", "0x400000"), ("b", "0x1400000")):
            b = d / name
            b.mkdir()
            (b / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
            (b / "thing.c").write_text(SOURCE)
            subprocess.run(["cc", "-g", "-O0", "-no-pie", f"-Wl,-Ttext-segment={base}", "-o", str(b / "xenogears"),
                            str(b / "thing.c")], check=True)
            r = subprocess.run([sys.executable, str(ROOT / "tools/state_schema.py"), str(b), "--source", str(b)],
                               capture_output=True, text=True)
            check(r.returncode == 0, f"schema of build {name}: {r.stdout}{r.stderr}")
            subprocess.run([str(b / "xenogears"), str(b / "data.bin"), str(b / "heap.bin")], check=True)
            s = b / "state.xgs"
            s.write_bytes(state_bytes([("mem.testmod.data", (b / "data.bin").read_bytes()),
                                       ("mem.heap", (b / "heap.bin").read_bytes()),
                                       ("wide.wide.target", b"upper"), ("wide.wide.target", b"middle")]))
            builds.append(cn.Schema(b)); states.append(s)
        a, b = builds
        check({"List", "List*", "Target"} <= {e["name"] for e in a.heap_types.values()},
              f"the heap types named in the source ({sorted(e['name'] for e in a.heap_types.values())})")
        doc, enc = cn.encode(states[0], a)
        ids = {r["id"] for r in doc["records"]}
        check({"testmod:80100000", "testmod:80100100", "testmod:pc:pcHolders", "testmod:80100200"} <= ids, f"identities {ids}")
        rec = {r["id"]: r["v"] for r in doc["records"]}
        holder = rec["testmod:80100100"]
        check(holder["+8"] == {"v": "testmod:80100000", "p": [2, "+0"]}, f"a pointer into an array element ({holder['+8']})")
        check(holder["+10"]["fn"].endswith("tick"), "a function pointer by name")
        check(holder["+18"].get("str") == "fei", "a string by its content")
        check(holder["+20"]["l"].get("v") == "testmod:pc:pcHolders", f"an OT link by its target ({holder['+20']})")
        blocks = doc["heap"]["blocks"]
        check([("free" in x, x.get("end", False)) for x in blocks] ==
              [(False, False)] * 3 + [(True, False), (False, True)], f"the heap's blocks ({blocks})")
        check(blocks[0]["by"] == "source" and blocks[0]["parts"][0]["t"]["tid"] == a.type_names["Target"]
              and len(blocks[0]["parts"][0]["v"]) == 3, "a block of the type its allocation named, as many as fit")
        lst = blocks[1]["parts"][0]
        check(lst.get("counted") and len(lst["v"][0]["+8"]) == 3, f"a counted array, all its elements ({lst})")
        kinds = [("x" if "x" in p else p["t"] if isinstance(p["t"], str) else "struct") for p in blocks[2]["parts"]]
        check(kinds == ["x", "ptrs", "struct", "x"], f"a file's bytes with the recorded pointer and struct ({kinds})")
        check(blocks[2]["parts"][1]["v"][0] == {"hb": 1, "pt": 0, "e": 0, "p": ["+0"]}, f"the kept pointer, to its block ({blocks[2]['parts'][1]})")
        check(rec["testmod:80100300"] == {"hb": 1, "pt": 0, "e": 0, "p": ["+8", 2]},
              f"a pointer past a counted array's declared length ({rec['testmod:80100300']})")
        check(rec["testmod:80100308"] == {"hb": 2, "pt": 2, "e": 0, "p": ["+4"]},
              f"a pointer into a recorded struct's field ({rec['testmod:80100308']})")
        pick = rec["testmod:80100400"]
        check(pick[0]["+8"].get("sel") == "ptr" and pick[1]["+8"].get("sel") == "shorts",
              f"a union's view by its selector ({pick})")
        check([v for _, v in enc.unknown] == [0x27d], f"no unknown pointer but the queue's number ({dict(enc.unknown)})")
        lines, st = cn.crosscheck(states[0], a, states[1], b)
        check(st["checked"] > 0 and not lines, "decoded into build b as b has it:\n" + "\n".join(lines))
        number_checks(states, a, b, doc, check)
        part_checks(a, check)
        counted_int_checks(a, check)
        heap_capacity_checks(d, a, check)
        cut_heap_checks(d, a, check)
        sig_checks(states, a, b, doc, check)
        doc2 = json.loads(json.dumps(doc))
        body, dec = cn.decode(doc2, a, states[0])
        _, orig = cn.sc.read_state(states[0])
        diff = [i for i in range(min(len(body), len(orig))) if body[i] != orig[i]][:8]
        check(body == orig and not dec.warn, f"a round trip in one build changes nothing ({dict(dec.warn)}, {len(body)} {len(orig)} {diff} {[(body[i], orig[i]) for i in diff]})")
        write_state_checks(d, check)
        rules_checks(d, check)
        guard_checks(d, states, a, check)
        camera_track_checks(d, check)
        end_packet_checks(d, check)
        chunk_checks(d, a, check)
        hardening_checks(a, check)
    print(f"statecanon tests: {checks} checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
