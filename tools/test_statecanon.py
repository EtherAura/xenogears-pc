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


def heap_growth_checks(d: Path, check) -> None:
    """A full heap. A saved object's last field moves, as do its pointers and its mapping's requested size."""
    exe = d / "stateconverttest"

    def layout(name, size):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "functions": [],
            "sections": {"main.data": [0x1000, 0x1030]}, "regions": {"heapArena": [0x4000, 0x4100]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 4096, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "field", "addr": 4104, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "retailHeap", "addr": 4112, "size": 32, "tid": "table", "module": "main", "section": "data"}],
            "types": {
                "i": {"k": "int", "size": 4}, "p": {"k": "ptr", "size": 8, "to": "i"},
                "item": {"k": "struct", "name": "Item", "size": size, "fields": [
                    {"name": "value", "type": "i", "off": 0}, {"name": "tail", "type": "i", "off": size - 4}]},
                "mapping": {"k": "struct", "size": 16, "fields": [
                    {"name": "native", "type": "p", "off": 0}, {"name": "retailSize", "type": "i", "off": 8},
                    {"name": "nativeSize", "type": "i", "off": 12}]},
                "rows": {"k": "arr", "of": "mapping", "n": 2, "size": 32},
                "table": {"k": "struct", "size": 32, "fields": [{"name": "mappings", "type": "rows", "off": 0}]}},
            "type_names": {"Item": "item"}, "heap_types": {"1234abcd": {"name": "Item", "spec": {"tid": "item"}}}}
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    writer, js = layout("small", 12)  # four bytes of allocator padding
    reader, jt = layout("large", 36)  # 24 more bytes requested, 32 more allocated
    src, dst, got, trace = (d / name for name in ("small.xgs", "large.xgs", "converted.xgs", "trace"))
    for before, after, spare in ((64, 0, 0), (0, 64, 0), (16, 16, 0), (12, 20, 0),
                                 (16, 32, 16), (16, 16, 32), (8, 8, 0)):
        case = f"free before {before}, after {after}, spare {spare}"
        item = 32 + before
        end = item + 48 + after
        heap = bytearray(end + spare)
        for at, nxt, user, pct in ((16, item, 0, 0), (item, item + 32, 2, 0x1234abcd),
                                   (item + 32, end, 0, 0), (end, end, 1, 0)):
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        struct.pack_into("<I4xI", heap, item, 13, 42)
        data = struct.pack("<QQQIIQII", 0x4010, 0x4000 + item + 8, 0x4000 + item, 8, 12, 0, 7, 9)
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        got.unlink(missing_ok=True)
        r = conv.c_convert(exe, src, js, dst, jt, False, got, trace)[0]
        if before + after + spare < 32:
            check(r.returncode != 0 and not got.exists(), f"{case}: C refused insufficient free space")
            try:
                conv.reference(src, writer, dst, reader, False, {})
            except SystemExit as e:
                check("mem.heap" in str(e), f"{case}: Python refused insufficient free space")
            else:
                check(False, f"{case}: Python let the block grow past the end")
            continue
        check(r.returncode == 0, f"{case}: C accepted growth: {r.stderr}")
        body, _, _, dec, _ = conv.reference(src, writer, dst, reader, False, {})
        check(trace.read_bytes() == body * 2, f"{case}: C and Python agree before and after the guard")
        blocks = dec.heap
        chunks = {tag: body[o:o + n] for tag, o, n in cn.sc.chunks(body)}
        new = blocks[1]["data"]
        check(blocks[-1]["data"] == 0x4000 + len(heap) and blocks[0]["size"] + blocks[2]["size"] ==
              before + after + spare - 32 and struct.unpack_from("<Q", chunks["mem.heap"], len(heap) - 16)[0] ==
              blocks[-1]["data"], f"{case}: same memory, end points to itself")
        check(struct.unpack_from("<I", chunks["mem.heap"], new - 0x4000 + 32)[0] == 42 and
              struct.unpack("<QQQIIQII", chunks["mem.main.data"]) ==
              (0x4010, new + 32, new, 8, 36, 0, 7, 9),
              f"{case}: moved field, pointer and native request, untouched retail size and unused row")
        if spare == 32:
            check(new == 0x4000 + item, "a layout that already fit did not move")

    # Rounded growth when the struct itself shrinks: a 24-byte block becomes 20 bytes, which rounds up to 32
    # bytes (align16(20) + 24 % 8), needing 8 bytes from the 64-byte free block. Same for a cut 28-byte block.
    for old_sz, new_sz, want_alloc in ((24, 20, 32), (28, 20, 36)):
        w2, js2 = layout(f"shrink-{old_sz}", old_sz)
        r2, jt2 = layout(f"shrink-{old_sz}-to-{new_sz}", new_sz)
        item = 16
        free_sz = 64 - old_sz % 8  # keep mem.heap an 8-byte multiple, as the game's heapArena is
        free_at = item + old_sz + 16
        end = free_at + free_sz + 16
        heap = bytearray(end)
        for at, nxt, user, pct in ((item, free_at, 2, 0x1234abcd), (free_at, end, 0, 0), (end, end, 1, 0)):
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        struct.pack_into("<I", heap, item, 13)
        struct.pack_into("<I", heap, item + old_sz - 4, 42)
        data = struct.pack("<QQQIIQII", 0x4010, 0x4000 + item + old_sz - 4, 0x4000 + item, 8, old_sz, 0, 0, 0)
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        got.unlink(missing_ok=True)
        r = conv.c_convert(exe, src, js2, dst, jt2, False, got, trace)[0]
        check(r.returncode == 0, f"rounded growth {old_sz}->{new_sz}: C accepted with {free_sz} bytes free: {r.stderr}")
        body, _, _, dec, _ = conv.reference(src, w2, dst, r2, False, {})
        check(trace.read_bytes() == body * 2, f"rounded growth {old_sz}->{new_sz}: C == Python before and after guard")
        check(dec.heap[0]["size"] == want_alloc and dec.heap[1]["size"] == free_sz - (want_alloc - old_sz) and
              dec.heap[-1]["data"] == 0x4000 + end,
              f"rounded growth {old_sz}->{new_sz}: allocated {dec.heap[0]['size']}, free {dec.heap[1]['size']}")

    # nativeSize edge cases:
    # (a) block 0 grows while block 1 shrinks (heap shrinks overall, no free block shrinks);
    # (b) padded array: 3 x 8 bytes requested in a 32-byte block (tiled as 4 elements) growing 8->12 gives 36, not 40;
    #     and 3 x 12 = 36 in a 48-byte block shrinking 12->8 gives 24;
    # (c) field 0 removed or moved: C and Python agree on nativeSize, bytes, and warning counts.
    def custom_layout(name, item_size, item_fields, other_size=16):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "functions": [],
            "sections": {"main.data": [0x1000, 0x1030]}, "regions": {"heapArena": [0x4000, 0x4200]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "retailHeap", "addr": 0x1010, "size": 32, "tid": "table", "module": "main", "section": "data"}],
            "types": {
                "i": {"k": "int", "size": 4}, "p": {"k": "ptr", "size": 8, "to": "i"},
                "item": {"k": "struct", "name": "Item", "size": item_size, "fields": item_fields},
                "other": {"k": "struct", "name": "Other", "size": other_size, "fields": [
                    {"name": "v", "type": "i", "off": 0}]},
                "mapping": {"k": "struct", "size": 16, "fields": [
                    {"name": "native", "type": "p", "off": 0}, {"name": "retailSize", "type": "i", "off": 8},
                    {"name": "nativeSize", "type": "i", "off": 12}]},
                "rows": {"k": "arr", "of": "mapping", "n": 2, "size": 32},
                "table": {"k": "struct", "size": 32, "fields": [{"name": "mappings", "type": "rows", "off": 0}]}},
            "type_names": {"Item": "item", "Other": "other"},
            "heap_types": {
                "1234abcd": {"name": "Item", "spec": {"tid": "item"}},
                "2345bcde": {"name": "Other", "spec": {"tid": "other"}}}}
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    # (a) block 0 grows 12->28 (alloc 16->32) while block 1 shrinks 48->16 (overall heap shrinks, no free shrink).
    wa, jsa = custom_layout("ns-shrink-w", 12, [{"name": "a", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": 8}], 48)
    ra, jta = custom_layout("ns-shrink-r", 28, [{"name": "a", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": 24}], 16)
    heap = bytearray(112)
    for at, nxt, user, pct in ((16, 48, 2, 0x1234abcd), (48, 112, 2, 0x2345bcde), (112, 112, 1, 0)):
        struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
    data = struct.pack("<Q8xQIIQII", 0x4010, 0x4010, 8, 12, 0x4030, 40, 48)
    src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
    dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
    r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, jsa, dst, jta, False, got, trace)
    check(r.returncode == 0, f"nativeSize with shrinking neighbor: C ok: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, wa, dst, ra, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
          f"nativeSize with shrinking neighbor: C == Python: {cd} {dw} {guard}")
    chunks = {t: body[o:o + n] for t, o, n in cn.sc.chunks(body)}
    _, n0, rs0, ns0, n1, rs1, ns1 = struct.unpack("<Q8xQIIQII", chunks["mem.main.data"])
    check((rs0, ns0, rs1, ns1) == (8, 28, 40, 16),
          f"nativeSize with shrinking neighbor: got ({rs0}, {ns0}, {rs1}, {ns1}), want (8, 28, 40, 16)")

    # (b) padded array: 3 x 8 = 24 requested in a 32-byte block -> element grows 8->12 gives 36 (not 40);
    #     and 3 x 12 = 36 requested in a 48-byte block -> element shrinks 12->8 gives 24.
    for tag, w_es, r_es, blk_sz, w_req, want_req in (("grow", 8, 12, 32, 24, 36), ("shrink", 12, 8, 48, 36, 24)):
        wb, jsb = custom_layout(f"ns-arr-{tag}-w", w_es, [{"name": "a", "type": "i", "off": 0}])
        rb, jtb = custom_layout(f"ns-arr-{tag}-r", r_es, [{"name": "a", "type": "i", "off": 0}])
        free_at = 16 + blk_sz + 16
        end = free_at + 32 + 16
        heap = bytearray(end)
        for at, nxt, user, pct in ((16, free_at, 2, 0x1234abcd), (free_at, end, 0, 0), (end, end, 1, 0)):
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        data = struct.pack("<Q8xQIIQII", 0x4010, 0x4010, 12, w_req, 0, 0, 0)
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, jsb, dst, jtb, False, got, trace)
        check(r.returncode == 0, f"nativeSize padded array {tag}: C ok: {r.stderr}")
        body, ew, dw, dec, _ = conv.reference(src, wb, dst, rb, False, {})
        check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
              f"nativeSize padded array {tag}: C == Python: {cd} {dw} {guard}")
        chunks = {t: body[o:o + n] for t, o, n in cn.sc.chunks(body)}
        got_ns = struct.unpack_from("<I", chunks["mem.main.data"], 28)[0]
        check(got_ns == want_req, f"nativeSize padded array {tag}: got {got_ns}, want {want_req}")

    # (c) field 0 removed or moved: C and Python agree on nativeSize, bytes, and warning counts.
    wc, jsc = custom_layout("ns-f0-w", 12, [{"name": "a", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": 8}])
    for tag, fields in (
        ("removed", [{"name": "extra", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": 32}]),
        ("moved", [{"name": "extra", "type": "i", "off": 0}, {"name": "a", "type": "i", "off": 4},
                   {"name": "b", "type": "i", "off": 32}]),
    ):
        rc, jtc = custom_layout(f"ns-f0-{tag}", 36, fields)
        # block 0: free 48->16 (at 16..64), block 1: Item 16->48 (at 80..96 -> 48..96), end at 112
        heap = bytearray(112)
        for at, nxt, user, pct in ((16, 80, 0, 0), (80, 112, 2, 0x1234abcd), (112, 112, 1, 0)):
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        data = struct.pack("<Q8xQIIQII", 0x4010, 0x4050, 8, 12, 0, 0, 0)
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, jsc, dst, jtc, False, got, trace)
        check(r.returncode == 0, f"nativeSize field 0 {tag}: C ok: {r.stderr}")
        body, ew, dw, dec, _ = conv.reference(src, wc, dst, rc, False, {})
        check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
              f"nativeSize field 0 {tag}: C == Python (bytes and warnings): C={cd} Py={dw} guard={guard}")
        chunks = {t: body[o:o + n] for t, o, n in cn.sc.chunks(body)}
        got_ns = struct.unpack_from("<I", chunks["mem.main.data"], 28)[0]
        check(got_ns == 36, f"nativeSize field 0 {tag}: got {got_ns}, want 36")

    # (d) union inside heap block: inner field moves 4 -> 12; both C and Python map nativeSize 4 -> 12.
    def union_layout(name, b_off, inner_sz):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "functions": [],
            "sections": {"main.data": [0x1000, 0x1030]}, "regions": {"heapArena": [0x4000, 0x4200]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "retailHeap", "addr": 0x1010, "size": 32, "tid": "table", "module": "main", "section": "data"}],
            "types": {
                "i": {"k": "int", "size": 4}, "p": {"k": "ptr", "size": 8, "to": "i"},
                "inner": {"k": "struct", "name": "Inner", "size": inner_sz, "fields": [
                    {"name": "a", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": b_off}]},
                "u": {"k": "union", "name": "U", "size": inner_sz, "fields": [
                    {"name": "raw", "type": "i", "off": 0}, {"name": "s", "type": "inner", "off": 0}]},
                "item": {"k": "struct", "name": "Item", "size": inner_sz, "fields": [
                    {"name": "u", "type": "u", "off": 0}]},
                "mapping": {"k": "struct", "size": 16, "fields": [
                    {"name": "native", "type": "p", "off": 0}, {"name": "retailSize", "type": "i", "off": 8},
                    {"name": "nativeSize", "type": "i", "off": 12}]},
                "rows": {"k": "arr", "of": "mapping", "n": 2, "size": 32},
                "table": {"k": "struct", "size": 32, "fields": [{"name": "mappings", "type": "rows", "off": 0}]}},
            "type_names": {"Item": "item", "Inner": "inner", "U": "u"},
            "heap_types": {"1234abcd": {"name": "Item", "spec": {"tid": "item"}}}}
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    wu, jsu = union_layout("ns-union-w", 4, 8)
    ru, jtu = union_layout("ns-union-r", 12, 16)
    # block 0: Item (8->16, in 16-byte block: 2 elements -> 32 bytes), block 1: free (64), end at 128
    heap = bytearray(128)
    for at, nxt, user, pct in ((16, 48, 2, 0x1234abcd), (48, 128, 0, 0), (128, 128, 1, 0)):
        struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
    data = struct.pack("<Q8xQIIQII", 0x4010, 0x4010, 4, 4, 0, 0, 0)
    src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
    dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
    r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, jsu, dst, jtu, False, got, trace)
    check(r.returncode == 0, f"nativeSize union field move: C ok: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, wu, dst, ru, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
          f"nativeSize union field move: C == Python: {cd} {dw} {guard}")
    chunks = {t: body[o:o + n] for t, o, n in cn.sc.chunks(body)}
    got_ns = struct.unpack_from("<I", chunks["mem.main.data"], 28)[0]
    check(got_ns == 12, f"nativeSize union field move: got {got_ns}, want 12")

    # Shrunk free block pointers: an old address in a free block's shrunk tail must not land in the next
    # living block or its header, while in-bounds free addresses, headers, and heapFirstBlockData stay put.
    def free_ptr_layout(name, item_size):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "functions": [],
            "sections": {"main.data": [0x1000, 0x1040]}, "regions": {"heapArena": [0x4000, 0x4200]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "hdrPtr", "addr": 0x1008, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "inFree", "addr": 0x1010, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "hitHeader", "addr": 0x1018, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "hitLive", "addr": 0x1020, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "hitLink", "addr": 0x1028, "size": 8, "tid": "tag", "module": "main", "section": "data"},
                {"name": "hitAddr", "addr": 0x1030, "size": 8, "tid": "addr", "module": "main", "section": "data"}],
            "types": {
                "i": {"k": "int", "size": 4}, "p": {"k": "ptr", "size": 8, "to": "i"},
                "addr": {"k": "addr", "size": 8, "name": "uptr"},
                "tag": {"k": "otag", "size": 8, "name": "OTag"},
                "item": {"k": "struct", "name": "Item", "size": item_size, "fields": [
                    {"name": "a", "type": "i", "off": 0}, {"name": "b", "type": "i", "off": item_size - 4}]}},
            "type_names": {"Item": "item"},
            "heap_types": {"1234abcd": {"name": "Item", "spec": {"tid": "item"}}}
        }
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    wf, jsf = free_ptr_layout("fp-w", 12)
    rf, jtf = free_ptr_layout("fp-r", 56)  # alloc 16 -> 64 (+48 bytes taken from free block 0)
    shrank_warn = "pointer into freed memory that shrank (not carried)"
    link_warn = "link to nothing known (the list ends there)"
    count5 = 5 << 56
    for tag, free_sz, p_in, p_hdr, p_live, want_in, want_w in (
        ("partial", 64, 0x4018, 0x4024, 0x4038, 0x4018, 3),  # free 64 -> 16: 0x4018 stays, 0x4024/0x4038/addr dropped
        ("to-zero", 48, 0x4010, 0x4018, 0x4028, 0, 4),       # free 48 -> 0: even 0x4010 dropped (except heapFirstBlockData)
    ):
        item_at = 16 + free_sz + 16
        end_at = item_at + 16 + 16
        heap = bytearray(end_at)
        for at, nxt, user, pct in ((16, item_at, 0, 0), (item_at, end_at, 2, 0x1234abcd), (end_at, end_at, 1, 0)):
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        data = struct.pack("<7Q8x", 0x4010, 0x4000, p_in, p_hdr, p_live, count5 | p_live, p_live)
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, jsf, dst, jtf, False, got, trace)
        check(r.returncode == 0, f"shrunk free ptr {tag}: C ok: {r.stderr}")
        body, ew, dw, dec, _ = conv.reference(src, wf, dst, rf, False, {})
        check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
              f"shrunk free ptr {tag}: C == Python (bytes and warnings): C={cd} Py={dw} guard={guard}")
        chunks = {t: body[o:o + n] for t, o, n in cn.sc.chunks(body)}
        got_vals = struct.unpack("<7Q8x", chunks["mem.main.data"])
        want_vals = (0x4010, 0x4000, want_in, 0, 0, count5 | cn.PRIM_LINK, 0)
        check(got_vals == want_vals and dw == {shrank_warn: want_w, link_warn: 1},
              f"shrunk free ptr {tag}: got {tuple(map(hex, got_vals))}, warnings {dw}")


def sprite_stack_checks(d: Path, check) -> None:
    """SpriteActorCore.m8E_stack holds 24-bit offsets from portHeapStart() alongside loop counters and local bytes.
    When a bytecode block moves, return slots move with it, data slots stay put, and un-relocatable stacks fail."""
    exe = d / "stateconverttest"

    def layout(name, item_size, heap_base=0x4000):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {}, "functions": [],
            "sections": {"main.data": [0x1000, 0x1030]},
            "regions": {"heapArena": [heap_base, heap_base + 0x10000]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "staticCode", "addr": 0x1010, "size": 16, "tid": "code", "module": "main", "section": "data"}],
            "types": {
                "u8": {"k": "int", "size": 1}, "s8": {"k": "int", "size": 1, "signed": True},
                "i": {"k": "int", "size": 4}, "p": {"k": "ptr", "size": 8, "to": "u8"},
                "code": {"k": "arr", "of": "u8", "n": 16, "size": 16},
                "item": {"k": "struct", "name": "Item", "size": item_size, "fields": [
                    {"name": "v", "type": "i", "off": 0}]},
                "actor": {"k": "struct", "name": "SpriteActorCore", "size": 32, "fields": [
                    {"name": "m64_spriteByteCode", "type": "p", "off": 0, "retail": 100},
                    {"name": "m8C_stackPosition", "type": "s8", "off": 8, "retail": 140},
                    {"name": "m8E_stack", "type": "code", "off": 10, "retail": 142}]},
                "p_actor": {"k": "ptr", "size": 8, "to": "actor"},
                "fb_task": {"k": "struct", "name": "BattleSpriteDistanceTask", "size": 24, "fields": [
                    {"name": "m1C_actor", "type": "p_actor", "off": 0, "retail": 28},
                    {"name": "m30_bytecode", "type": "p", "off": 8, "retail": 48}]}},
            "type_names": {"Item": "item", "SpriteActorCore": "actor", "BattleSpriteDistanceTask": "fb_task"},
            "heap_types": {
                "1234abcd": {"name": "Item", "spec": {"tid": "item"}},
                "2234abcd": {"name": "SpriteActorCore", "spec": {"tid": "actor"}},
                "3234abcd": {"name": "BattleSpriteDistanceTask", "spec": {"tid": "fb_task"}}}
        }
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    writer, js = layout("sp-small", 16, 0x4000)
    reader, jt = layout("sp-large", 48, 0x4000)  # Item grows by +32, shifting blocks after it by +32
    reader_shift, jts = layout("sp-shift", 16, 0x5000)  # heapArena moved +0x1000 relative to main.data

    def u24(v):
        return bytes((v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF))

    def run_case(tag, bytecode, bc_off, sp, stack, *, order="item-first", static_bc=False, use_shift=False,
                 task_bc_off=None, task_bc_addr=None):
        src, dst, got, trace = (d / f"sp-{tag}-{n}" for n in ("src.xgs", "dst.xgs", "c.xgs", "trace"))
        code_sz = max(64, (len(bytecode) + 7) & ~7)
        has_task = task_bc_off is not None or task_bc_addr is not None
        heap = bytearray(0x10000)
        if order == "item-first":
            # Block 0: Item (16 -> 48), Block 1: bytecode, Block 2: SpriteActorCore (32),
            # [Block 3: BattleSpriteDistanceTask (24)], free (128), end
            b_item = 0x10
            b_code = b_item + 16 + 16
            b_act = b_code + code_sz + 16
            if has_task:
                b_task = b_act + 32 + 16
                b_free = b_task + 24 + 16
                b_end = b_free + 128 + 16
                hdrs = [(b_item, b_code, 2, 0x1234abcd), (b_code, b_act, 2, 0),
                        (b_act, b_task, 2, 0x2234abcd), (b_task, b_free, 2, 0x3234abcd),
                        (b_free, b_end, 0, 0), (b_end, b_end, 1, 0)]
            else:
                b_task = None
                b_free = b_act + 32 + 16
                b_end = b_free + 128 + 16
                hdrs = [(b_item, b_code, 2, 0x1234abcd), (b_code, b_act, 2, 0),
                        (b_act, b_free, 2, 0x2234abcd), (b_free, b_end, 0, 0), (b_end, b_end, 1, 0)]
        else:
            # Block 0: bytecode (does not move), Block 1: Item (16 -> 48), Block 2: SpriteActorCore (32), free (128), end
            b_code = 0x10
            b_item = b_code + code_sz + 16
            b_act = b_item + 16 + 16
            b_task = None
            b_free = b_act + 32 + 16
            b_end = b_free + 128 + 16
            hdrs = [(b_code, b_item, 2, 0), (b_item, b_act, 2, 0x1234abcd),
                    (b_act, b_free, 2, 0x2234abcd), (b_free, b_end, 0, 0), (b_end, b_end, 1, 0)]
        for at, nxt, user, pct in hdrs:
            struct.pack_into("<QII", heap, at - 16, 0x4000 + nxt, user << 21, pct)
        heap[b_code:b_code + len(bytecode)] = bytecode
        bc_addr = (0x1010 + bc_off) if static_bc else (0x4000 + b_code + bc_off)
        struct.pack_into("<Qbx16s", heap, b_act, bc_addr, sp, bytes(stack))
        if has_task:
            t_bc = task_bc_addr if task_bc_addr is not None else (0x4000 + b_code + task_bc_off)
            struct.pack_into("<QQ", heap, b_task, 0x4000 + b_act, t_bc)
        data = bytearray(0x30)
        struct.pack_into("<Q", data, 0, 0x4010)
        if static_bc:
            data[0x10:0x10 + len(bytecode)] = bytecode
        src.write_bytes(state_bytes([("mem.main.data", data), ("mem.heap", heap)]))
        dst.write_bytes(state_bytes([("mem.main.data", bytes(len(data))), ("mem.heap", bytes(len(heap)))]))
        rd, rj = (reader_shift, jts) if use_shift else (reader, jt)
        got.unlink(missing_ok=True)
        r, ce, cd, cr, guard, _ = conv.c_convert(exe, src, js, dst, rj, False, got, trace)
        return src, dst, got, trace, rd, r, ce, cd, cr, guard, b_code, b_act

    # 1. Simple 0xE2 call + 0x85 return: bytecode moves +32.
    # [0]: 0xE2 +6 -> [6]; [3]: 0x8E; [6]: 0x00, 0x85
    code1 = bytes([0xE2, 6, 0, 0x8E, 0, 0, 0x00, 0x85])
    st1 = bytearray(range(16))
    st1[13:16] = u24(0x30 + 3)  # return to [3] (heap offset 0x33)
    src, dst, got, trace, rd, r, ce, cd, cr, guard, _, _ = run_case("simple", code1, 6, 13, st1)
    check(r.returncode == 0, f"sprite stack simple: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
          f"sprite stack simple: C and Python agree: {ce} {cd} {guard}")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    want1 = bytearray(st1)
    want1[13:16] = u24(0x30 + 3 + 32)
    check(r_heap[0x80 + 32 + 10:0x80 + 32 + 26] == bytes(want1),
          f"sprite stack simple: return shifted +32, rest untouched: {r_heap[0x80 + 32 + 10:0x80 + 32 + 26].hex()}")

    # 2. Nested 0xE2 + loop counter (0xE4) + local byte (0xB8 -1) + fresh push (0xB4) + 0xBE (3B) + 0xF8 + helper call.
    # Layout in bytecode block (base 0x30):
    #   0: 0xE2 +8 (calls outer_sub at 8), ret at 3 -> 0x8E (end)
    #   8: 0xB8 +1 (alloc local), 0xE2 +8 (calls inner_sub at 18), ret at 13 -> 0xB8 -1 (free local), 0x85 (outer ret)
    #  18: 0xBE 0x01 0x02 (3-byte frame op), 0xE4 -3 (loop on saved counter at sp=8),
    #      0xB4 0x02 (fresh push), 0xE4 0x00 (pop fresh), 0xF8 +5 0 (cond jump to 34),
    #      0xE2 +10 (helper at 41), 0x85 (inner ret)
    #  34: 0x85 (inner ret)
    #  41: 0x01, 0x85 (helper returns cleanly)
    code2 = bytearray(48)
    code2[0:4] = bytes([0xE2, 8, 0, 0x8E])
    code2[8:16] = bytes([0xB8, 1, 0xE2, 8, 0, 0xB8, 0xFF, 0x85])
    code2[18:21] = bytes([0xBE, 1, 2])
    code2[21:24] = bytes([0xE4, 0xFD, 0xFF])  # back -3 to 18
    code2[24:29] = bytes([0xB4, 2, 0xE4, 0, 0])  # push fresh byte, pop it
    code2[29:33] = bytes([0xF8, 5, 0, 0])  # cond jump +5 -> 34
    code2[33:37] = bytes([0xE2, 8, 0, 0x85])  # call helper at 41, then ret
    code2[37:38] = bytes([0x85])  # wait: 29+5 == 34, adjust jump to +8 -> 37
    code2[30] = 8
    code2[41:43] = bytes([0x01, 0x85])
    st2 = bytearray(range(16))
    st2[8] = 3  # loop counter (data)
    st2[9:12] = u24(0x30 + 13)  # inner return (after 0xE2 at 10)
    st2[12] = 0x55  # local byte (data, popped by 0xB8 -1)
    st2[13:16] = u24(0x30 + 3)  # outer return (after 0xE2 at 0)
    src, dst, got, trace, rd, r, ce, cd, cr, guard, _, _ = run_case("nested", code2, 18, 8, st2)
    check(r.returncode == 0, f"sprite stack nested: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
          f"sprite stack nested: C and Python agree: {ce} {cd} {guard}")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    want2 = bytearray(st2)
    want2[9:12] = u24(0x30 + 13 + 32)
    want2[13:16] = u24(0x30 + 3 + 32)
    check(r_heap[0x80 + 32 + 10:0x80 + 32 + 26] == bytes(want2),
          f"sprite stack nested: both returns moved, data untouched: {r_heap[0x80 + 32 + 10:0x80 + 32 + 26].hex()}")

    # 3. Loop-only stack (0xE4 ... 0x8E, no 0x85): data byte must not change.
    code3 = bytes([0x00, 0xE4, 0xFF, 0xFF, 0x8E])
    st3 = bytearray([0xAA] * 15 + [4])
    src, dst, got, trace, rd, r, ce, cd, cr, guard, _, _ = run_case("loop", code3, 0, 15, st3)
    check(r.returncode == 0, f"sprite stack loop-only: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and not guard, "sprite stack loop-only: C == Python")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    check(r_heap[0x80 + 32 + 10:0x80 + 32 + 26] == bytes(st3), "sprite stack loop-only: loop counter untouched")

    # 4. Bytecode block does not move (placed before growing Item): stack stays byte-identical.
    st4 = bytearray(st1)
    st4[13:16] = u24(0x10 + 3)
    src, dst, got, trace, rd, r, ce, cd, cr, guard, _, _ = run_case("unmoved", code1, 6, 13, st4, order="code-first")
    check(r.returncode == 0, f"sprite stack unmoved: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2, "sprite stack unmoved: C == Python")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    check(r_heap[0x80 + 32 + 10:0x80 + 32 + 26] == bytes(st4), "sprite stack unmoved: stack unchanged")

    # 5. Un-relocatable stacks MUST be refused by both C and Python (never loaded silently).
    # (a) return target not preceded by 0xE2
    bad_ret = bytearray(st1)
    bad_ret[13:16] = u24(0x30 + 4)  # byte at 0x31 is 6, not 0xE2
    # (b) bad sp (-1)
    # (c) dynamic 0xC8 0xB8 before 0x85
    code_dyn = bytes([0xE2, 6, 0, 0x8E, 0, 0, 0xC8, 0xB8, 0x00, 0x85])
    # (d) slot conflict: branch 1 uses slot 13 as 0xE4 data, branch 2 uses 13..15 as 0x85 return
    code_conf = bytes([0xE2, 6, 0, 0x8E, 0, 0, 0xF8, 8, 0, 0, 0xE4, 0, 0, 0x8E, 0x85])
    # (e) closed wait loop after 0xFB inside 0xE2 WITHOUT a live BattleSpriteDistanceTask -> unread stack must refuse
    # [0]: 0xE2 +6 -> [6]; [3]: 0x8E; [6]: 0xFB +8, 1; [10]: 0x30; [11]: 0xE1 -1 (loop); [14]: 0x85
    code_fb = bytes([0xE2, 6, 0, 0x8E, 0, 0, 0xFB, 8, 0, 1, 0x30, 0xE1, 0xFF, 0xFF, 0x85])
    # (f) conditional stop + closed trap loop without reading stack -> unread stack in non-terminating bytecode must refuse
    code_trap = bytes([0xE2, 6, 0, 0x8E, 0, 0, 0xFA, 0x80, 8, 0, 0x30, 0xE1, 0xFF, 0xFF, 0x8E])
    refusal_cases = [
        ("bad-ret", code1, 6, 13, bad_ret, {}),
        ("bad-sp", code1, 6, -1, st1, {}),
        ("dyn-sp", code_dyn, 6, 13, st1, {}),
        ("conflict", code_conf, 6, 13, st1, {}),
        ("non-heap", code1, 6, 13, st1, {"static_bc": True, "use_shift": True}),
        ("fb-no-task", code_fb, 10, 13, st1, {}),
        ("trap-loop", code_trap, 6, 13, st1, {}),
        ("task-oob", code_fb, 10, 13, st1, {"task_bc_addr": 0x1010}),
    ]
    for tag, code, boff, sp, st, kw in refusal_cases:
        src, dst, got, trace, rd, r, *_ = run_case(tag, code, boff, sp, st, **kw)
        check(r.returncode != 0 and not got.exists(), f"sprite stack {tag}: C refused un-relocatable stack")
        try:
            conv.reference(src, writer, dst, rd, False, {})
        except SystemExit:
            pass
        else:
            check(False, f"sprite stack {tag}: Python refused un-relocatable stack")

    # 6. Wait loop after 0xFB inside 0xE2 WITH a live BattleSpriteDistanceTask pointing to 0x85:
    #    both C and Python must walk from the task's m30_bytecode and relocate m8E_stack[13..15].
    src, dst, got, trace, rd, r, ce, cd, cr, guard, b_code, b_act = run_case(
        "fb-task", code_fb, 10, 13, st1, task_bc_off=14)
    check(r.returncode == 0, f"sprite stack fb-task: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
          f"sprite stack fb-task: C and Python agree: {ce} {cd} {guard}")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    check(r_heap[b_act + 32 + 10:b_act + 32 + 26] == bytes(want1),
          f"sprite stack fb-task: return shifted +32: {r_heap[b_act + 32 + 10:b_act + 32 + 26].hex()}")

    # 7. Unread local bytes proved dead before stop (0xE4 loop -> 0xC8 0xA7 local[3] -> 0x8E):
    #    every reachable state reaches 0x8E, so local slots 12..14 can never be popped by 0x85.
    code_dead = bytes([0x31, 0xE4, 0xFF, 0xFF, 0xC8, 0xA7, 0x03, 0x8E])
    st_dead = bytearray(range(16))
    st_dead[11:16] = bytes([0x06, 0x25, 0x0A, 0x0C, 0x02])
    src, dst, got, trace, rd, r, ce, cd, cr, guard, b_code, b_act = run_case("dead-locals", code_dead, 1, 11, st_dead)
    check(r.returncode == 0, f"sprite stack dead-locals: C accepted: {r.stderr}")
    body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
    check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and not guard,
          "sprite stack dead-locals: C and Python agree")
    r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
    check(r_heap[b_act + 32 + 10:b_act + 32 + 26] == bytes(st_dead),
          "sprite stack dead-locals: local bytes untouched")

    # 8. Real US Disc 1 animations that execute 0xFB + closed 0xE1 wait loop inside an 0xE2 subroutine
    #    (table indices 3701, 3703, 3707, 3847): with live BattleSpriteDistanceTask -> relocated; without -> refused.
    disc1 = ROOT / "bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).bin"
    if disc1.is_file():
        import xenofs
        with xenofs.Disc(disc1) as disc:
            tbl = disc.table
            for idx, call_off, loop_off, task_off in (
                (3701, 0x92, 0x14F, 0x153),
                (3703, 0x9E, 0x15D, 0x161),
                (3707, 0x55, 0xA6, 0xAA),
                (3847, 0x181, 0x4E7, 0x4F3),
            ):
                lba, size = tbl[idx]
                raw = disc.read(lba, abs(size))
                n_sub = struct.unpack_from("<I", raw, 0)[0]
                offs = struct.unpack_from(f"<{n_sub}I", raw, 4)
                b0 = raw[offs[0]:offs[1]]
                st_d = bytearray(range(16))
                st_d[13:16] = u24(0x30 + call_off + 3)
                want_d = bytearray(st_d)
                want_d[13:16] = u24(0x30 + call_off + 3 + 32)
                src, dst, got, trace, rd, r, ce, cd, cr, guard, b_code, b_act = run_case(
                    f"disc-{idx}-task", b0, loop_off, 13, st_d, task_bc_off=task_off)
                check(r.returncode == 0, f"sprite stack disc {idx} with task: C accepted: {r.stderr}")
                body, ew, dw, dec, _ = conv.reference(src, writer, dst, rd, False, {})
                check(trace.read_bytes() == body * 2 and ce == ew and cd == dw and cr == dec.applied and not guard,
                      f"sprite stack disc {idx} with task: C and Python agree: {ce} {cd} {guard}")
                r_heap = next(body[o:o + n] for t, o, n in cn.sc.chunks(body) if t == "mem.heap")
                check(r_heap[b_act + 32 + 10:b_act + 32 + 26] == bytes(want_d),
                      f"sprite stack disc {idx} with task: return shifted +32: "
                      f"{r_heap[b_act + 32 + 10:b_act + 32 + 26].hex()}")
                src2, dst2, got2, trace2, rd2, r2, *_ = run_case(f"disc-{idx}-notask", b0, loop_off, 13, st_d)
                check(r2.returncode != 0 and not got2.exists(),
                      f"sprite stack disc {idx} without task: C refused unread stack")
                try:
                    conv.reference(src2, writer, dst2, rd2, False, {})
                except SystemExit:
                    pass
                else:
                    check(False, f"sprite stack disc {idx} without task: Python refused unread stack")

    # 9. Sprite bytecode walk charges keep() against MAX_MEMORY: a build capped just above the initial
    #    1 MiB pool chunk accepts an unmoved actor (no walk) and refuses a moved actor whose walk exceeds it.
    low_mem_exe = d / "stateconverttest-lowmem"
    sysdir = ROOT / "port/src/system"
    built_low = subprocess.run(
        ["cc", "-std=gnu17", "-O1", "-w", "-DXG_TRACE_STATE_GUARD", "-DMAX_MEMORY=1400000",
         "-o", str(low_mem_exe), str(sysdir / "test/stateconverttest.c"),
         *(str(sysdir / f) for f in ("stateconvert.c", "stateschema.c", "json.c", "statecodec.c"))],
        capture_output=True, text=True)
    check(built_low.returncode == 0, f"sprite stack lowmem build: {built_low.stderr[-400:]}")
    if built_low.returncode == 0:
        src_u, dst_u, got_u, trace_u = (d / f"sp-unmoved-{n}" for n in ("src.xgs", "dst.xgs", "low.xgs", "lowtrace"))
        r_u, *_ = conv.c_convert(low_mem_exe, src_u, js, dst_u, jt, False, got_u, trace_u)
        check(r_u.returncode == 0, f"sprite stack lowmem unmoved: accepted without walk: {r_u.stderr}")
        src_m, dst_m, got_m, trace_m = (d / f"sp-simple-{n}" for n in ("src.xgs", "dst.xgs", "low.xgs", "lowtrace"))
        got_m.unlink(missing_ok=True)
        r_m, *_ = conv.c_convert(low_mem_exe, src_m, js, dst_m, jt, False, got_m, trace_m)
        check(r_m.returncode != 0 and "more to keep" in r_m.stderr and not got_m.exists(),
              f"sprite stack lowmem moved: refused via keep(): rc={r_m.returncode} err={r_m.stderr!r}")

    # 10. Non-heap pointer forms (sound arena {'sb': 0, 'o': 0} and function {'fn': ...}) with sp != 16:
    #     when delta == 0, both C and Python accept unchanged; when delta != 0, both refuse.
    def arena_layout(name, heap_base=0x4000):
        build = d / name
        schema = {
            "version": "us", "exe": str(exe), "parts": {},
            "functions": [{"name": "func_a", "addr": 0x400000, "side": "game"}],
            "symbols": [["func_a", 0x400000, 16, "T"]],
            "sections": {"main.data": [0x1000, 0x1080]},
            "regions": {"heapArena": [heap_base, heap_base + 0x200]},
            "variables": [
                {"name": "heapFirstBlockData", "addr": 0x1000, "size": 8, "tid": "p", "module": "main", "section": "data"},
                {"name": "pcSoundArena", "addr": 0x1010, "size": 64, "tid": "arena", "module": "main", "section": "data"}],
            "types": {
                "u8": {"k": "int", "size": 1}, "s8": {"k": "int", "size": 1, "signed": True},
                "p": {"k": "ptr", "size": 8, "to": "u8"},
                "code": {"k": "arr", "of": "u8", "n": 16, "size": 16},
                "arena": {"k": "arr", "of": "u8", "n": 64, "size": 64},
                "actor": {"k": "struct", "name": "SpriteActorCore", "size": 32, "fields": [
                    {"name": "m64_spriteByteCode", "type": "p", "off": 0, "retail": 100},
                    {"name": "m8C_stackPosition", "type": "s8", "off": 8, "retail": 140},
                    {"name": "m8E_stack", "type": "code", "off": 10, "retail": 142}]}},
            "type_names": {"SpriteActorCore": "actor"},
            "heap_types": {"2234abcd": {"name": "SpriteActorCore", "spec": {"tid": "actor"}}}
        }
        conv.write_schema(build, schema)
        return cn.Schema(build), build / "state_schema.json"

    wa_sb, jsa_sb = arena_layout("sp-sb-w", 0x4000)
    ra_sb, jta_sb = arena_layout("sp-sb-r", 0x4000)
    ra_sb_shift, jta_sb_shift = arena_layout("sp-sb-shift", 0x5000)
    for tag, bc_addr in (("sb", 0x1010 + 32), ("fn", 0x400000)):
        src_s, dst_s, got_s, trace_s = (d / f"sp-nonheap-{tag}-{n}" for n in ("src.xgs", "dst.xgs", "c.xgs", "trace"))
        heap_s = bytearray(0x200)
        for at, nxt, user, pct in ((0x10, 0x40, 2, 0x2234abcd), (0x40, 0x100, 0, 0), (0x100, 0x100, 1, 0)):
            struct.pack_into("<QII", heap_s, at - 16, 0x4000 + nxt, user << 21, pct)
        struct.pack_into("<Qbx16s", heap_s, 0x10, bc_addr, 13, bytes(st1))
        data_s = bytearray(0x80)
        struct.pack_into("<Q", data_s, 0, 0x4010)
        # One sound arena block at pcSoundArena + 0: flags=1 (live), m2=0, m4=0, end=0x1010+64, next=0, pctype=0
        struct.pack_into("<HHIQQI", data_s, 0x10, 1, 0, 0, 0x1010 + 64, 0, 0)
        src_s.write_bytes(state_bytes([("mem.main.data", data_s), ("mem.heap", heap_s)]))
        dst_s.write_bytes(state_bytes([("mem.main.data", bytes(len(data_s))), ("mem.heap", bytes(len(heap_s)))]))
        # delta == 0: both C and Python must succeed identically.
        r0, ce0, cd0, cr0, guard0, _ = conv.c_convert(exe, src_s, jsa_sb, dst_s, jta_sb, False, got_s, trace_s)
        check(r0.returncode == 0, f"sprite stack {tag} delta==0: C accepted: {r0.stderr}")
        body0, ew0, dw0, dec0, _ = conv.reference(src_s, wa_sb, dst_s, ra_sb, False, {})
        check(trace_s.read_bytes() == body0 * 2 and ce0 == ew0 and cd0 == dw0 and cr0 == dec0.applied and not guard0,
              f"sprite stack {tag} delta==0: C and Python agree: {cd0} {dw0} {guard0}")
        # delta != 0: both C and Python must refuse.
        got_s.unlink(missing_ok=True)
        r1, *_ = conv.c_convert(exe, src_s, jsa_sb, dst_s, jta_sb_shift, False, got_s, trace_s)
        check(r1.returncode != 0 and not got_s.exists(), f"sprite stack {tag} delta!=0: C refused")
        try:
            conv.reference(src_s, wa_sb, dst_s, ra_sb_shift, False, {})
        except SystemExit:
            pass
        else:
            check(False, f"sprite stack {tag} delta!=0: Python refused")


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
        heap_growth_checks(d, check)
        sprite_stack_checks(d, check)
        guard_checks(d, states, a, check)
        camera_track_checks(d, check)
        end_packet_checks(d, check)
        chunk_checks(d, a, check)
        hardening_checks(a, check)
    print(f"statecanon tests: {checks} checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
