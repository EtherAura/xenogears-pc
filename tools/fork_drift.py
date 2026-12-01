#!/usr/bin/env python3
"""Find PC changes made in src/ and include/ that have not reached engine/ (the drift gate).

    python tools/fork_drift.py              # report the files changed since the sync point
    python tools/fork_drift.py --gate       # the same; exit 1 on a hunk missing or in conflict
    python tools/fork_drift.py --update     # after mirroring: advance the sync point to HEAD
    python tools/fork_drift.py --from REV   # check from another commit (history, reconciliation)
    python tools/fork_drift.py --rev REV    # read src/ and engine/ at a commit, not the working tree
    python tools/fork_drift.py --calibrate  # measure the rules on hunks whose answer is known
    python tools/fork_drift.py --regrown    # PLATFORM_PC conditionals that have come back into engine/

engine/ is a fork of src/ and include/ with every PLATFORM_PC conditional resolved to the PC side
(tools/fork_engine.py), edited freely since. A PC change made in src/ (a fix, a hook, a PC-only
block) has to be mirrored into engine/ by hand; this finds the ones that were not.

engine/FORK_MANIFEST.json records `synced_through`, the commit through which engine/ has every
change of src/. For each src/ or include/ file changed since then, the change engine/ should have
received is the difference of two resolutions, R(file at the sync point) and R(file now), with
R the fork's own resolver (fork_engine.resolve). A change on the PS1 side only (an
`#ifndef PLATFORM_PC` block) resolves away and counts for nothing; so does a hunk that changes
only comments, spacing or INCLUDE_ASM lines (`cosmetic`: the PC build expands INCLUDE_ASM to
nothing). The engine/ file is read resolved the same way, so a PLATFORM_PC conditional that came
back into it (fork_drift.py --regrown) is read as the Enhanced engine compiles it.

Each other hunk of that difference is applied on its own to a copy of the engine/ file by a
three-way merge (git merge-file: base R(sync), ours the engine file, theirs R(sync) plus that one
hunk). Then:

    present    the merge is clean and changes nothing: engine/ has the hunk where src/ has it
    present*   the merge would change the file or cannot say (engine/ rewrote those lines), but
               a rule below finds the hunk in engine/ (moved, or the same lines broken otherwise)
    missing    the merge is clean and would change the file, and no rule finds it
    conflict   the merge conflicts and no rule finds it: for a person (mirror it, or allow it)

THE RULES compare code: comments dropped, spacing collapsed. The line rule takes the hunk's lines
with a letter or digit that are not a bare #else/#endif, the ones it adds and the ones it drops
(net, as a multiset): found when engine/ has each added line at least as often as src/ now has it
and none of the dropped lines src/ no longer has anywhere (a dropped line src/ still has elsewhere
says nothing: engine/ may have copies of its own). The stream rule takes the hunk's new code as
one string without spacing (at least STREAM_MIN characters): found when engine/'s code has it at
least as often as src/'s and none of those dropped lines. --calibrate measures both on the hunks a
clean merge finds present: on the engine/ file (a miss is a false `absent`) and on that file with
the hunk taken back out by the reverse merge (a find there is a false `present`: a missing hunk
the gate would let through). On the fork's first five weeks (22d0ffc9..f6f35a79): 683 hunks,
no false present and no false absent for either rule.

A file new in src/ since the sync point is missing when engine/ lacks it. When engine/ has it,
it counts as copied when src/ added it: the base is then that first version, and the changes
since are checked as above. A deleted one engine/ still has, unchanged since the sync point, is
missing too (an edited one is a conflict).

The gate fails on any hunk missing or in conflict that is not allowed. `drift_allow` in the
manifest lists the deliberate differences (an Original-only change), each with a reason:
{"path": ..., "reason": ...} covers every hunk of a file, {"path", "hunk", "reason"} one hunk,
named by the fingerprint the report prints (a hash of its code lines, not of where they are).

--update moves `synced_through` to HEAD when nothing is missing or in conflict but what the
allow-list covers, and drops the allow-list entries that then match nothing (it prints them: a
lasting difference belongs in docs/ENGINE_PLAN.md). Run it after mirroring, with the mirrored
engine/ committed, or about to be in the same commit; regenerating the fork (fork_engine.py
--force) resets both. The manifest is always the working tree's, --rev or not.
"""

from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import time
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fork_engine  # noqa: E402

TREES = fork_engine.TREES
EXCLUDE = tuple(e.relative_to(fork_engine.ROOT).as_posix() + "/" for e in fork_engine.EXCLUDE)
TEXT_SUFFIXES = fork_engine.TEXT_SUFFIXES
MANIFEST_REL = "engine/FORK_MANIFEST.json"
TRIVIAL = re.compile(r"#\s*(else|endif)\b.*")
NO_CODE = re.compile(r"INCLUDE_(ASM|RODATA)\s*\(")  # empty on the PC (include/include_asm.h)
FAILING = ("missing", "conflict")
STREAM_MIN = 16  # the shortest new code the stream rule judges by (spacing aside)


# --- the repository ---------------------------------------------------------------------------

class Repo:
    """Reads src/, include/ and engine/ at a commit or in the working tree."""

    def __init__(self, root: Path):
        self.root = root
        self._cat = None

    def git(self, *args: str) -> str:
        p = subprocess.run(["git", "-C", str(self.root), *args], capture_output=True, text=True)
        if p.returncode != 0:
            raise RuntimeError(f"git {' '.join(args)}: {p.stderr.strip()}")
        return p.stdout

    def commit(self, rev: str) -> str:
        return self.git("rev-parse", "--verify", f"{rev}^{{commit}}").strip()

    def blob(self, rev: str, path: str) -> bytes | None:
        """The file at a commit, or None when it does not exist there."""
        if self._cat is None:
            self._cat = subprocess.Popen(["git", "-C", str(self.root), "cat-file", "--batch"],
                                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self._cat.stdin.write(f"{rev}:{path}\n".encode())
        self._cat.stdin.flush()
        header = self._cat.stdout.readline().decode().split()
        if len(header) < 3:  # "<name> missing"
            return None
        data = self._cat.stdout.read(int(header[2]))
        self._cat.stdout.read(1)
        return data if header[1] == "blob" else None

    def read(self, rev: str | None, path: str) -> bytes | None:
        """The file at a commit, or in the working tree when rev is None."""
        if rev is not None:
            return self.blob(rev, path)
        p = self.root / path
        return p.read_bytes() if p.is_file() else None

    def changed(self, base: str, rev: str | None) -> list[str]:
        """src/ and include/ files that differ between base and rev (None: the working tree)."""
        names = set(self.git("diff", "--name-only", "--no-renames", base, *([rev] if rev else []),
                             "--", *TREES).split("\n"))
        if rev is None:
            names |= set(self.git("ls-files", "--others", "--exclude-standard", "--", *TREES).split("\n"))
        return sorted(n for n in names if n and not n.startswith(EXCLUDE) and "__pycache__" not in n)

    def added_at(self, base: str, rev: str | None, path: str) -> str | None:
        """The last commit after base that added path (None: none, e.g. an untracked file)."""
        out = self.git("log", "--diff-filter=A", "--format=%H", "-1", f"{base}..{rev or 'HEAD'}", "--", path).strip()
        return out or None

    def close(self) -> None:
        if self._cat is not None:
            self._cat.stdin.close()
            self._cat.stdout.close()
            self._cat.wait()
            self._cat = None


def manifest_path(root: Path) -> Path:
    return root / MANIFEST_REL


def load_manifest(root: Path) -> dict:
    return json.loads(manifest_path(root).read_text())


def save_manifest(root: Path, m: dict) -> None:
    manifest_path(root).write_text(json.dumps(m, indent=1, sort_keys=True) + "\n")


def sync_point(m: dict) -> str:
    return m.get("synced_through") or m["generated_from"]


# --- text ------------------------------------------------------------------------------------

def resolved(path: str, data: bytes | None) -> str | None:
    """What the fork makes of a src/ file: its PLATFORM_PC side (None stays None)."""
    if data is None:
        return None
    if Path(path).suffix in TEXT_SUFFIXES:
        return fork_engine.resolve(data.decode("utf-8"))
    return data.decode("utf-8", errors="surrogateescape")


def lines(text: str | None) -> list[str]:
    return [] if text is None else text.splitlines(keepends=True)


def code_lines(src: list[str]) -> list[str]:
    """Each line's code: comments dropped, spacing collapsed ('' for none, and for an
    INCLUDE_ASM or INCLUDE_RODATA line, which the PC build expands to nothing)."""
    out = []
    in_comment = False
    for line in src:
        kept = []
        i, n, quote = 0, len(line), None
        while i < n:
            c = line[i]
            if in_comment:
                if line.startswith("*/", i):
                    in_comment = False
                    kept.append(" ")
                    i += 2
                    continue
            elif quote:
                kept.append(c)
                if c == "\\" and i + 1 < n:
                    kept.append(line[i + 1])
                    i += 2
                    continue
                if c == quote:
                    quote = None
            elif line.startswith("/*", i):
                in_comment = True
                i += 2
                continue
            elif line.startswith("//", i):
                break
            else:
                if c in "\"'":
                    quote = c
                kept.append(c)
            i += 1
        code = " ".join("".join(kept).split())
        out.append("" if NO_CODE.match(code) else code)
    return out


def significant(code: str) -> bool:
    return any(c.isalnum() for c in code) and not TRIVIAL.fullmatch(code)


@dataclass
class Hunk:
    a: int             # first line in R(sync), 0-based
    old: list[str]     # its lines there
    new: list[str]     # what R(now) has instead
    b: int             # first line in R(now), 0-based
    old_code: list[str] = field(default_factory=list)
    new_code: list[str] = field(default_factory=list)
    status: str = ""   # cosmetic, present, present*, missing, conflict
    allowed: str = ""  # the allow-list reason, when one covers it
    shown: str = ""    # the change engine/ would receive, when a merge can say

    def fingerprint(self) -> str:
        h = hashlib.sha1()
        for prefix, block in (("-", self.old_code), ("+", self.new_code)):
            for c in block:
                if c:
                    h.update((prefix + c + "\n").encode())
        return h.hexdigest()[:10]

    def cosmetic(self) -> bool:
        return "".join(self.old_code).replace(" ", "") == "".join(self.new_code).replace(" ", "")

    def net(self) -> Counter:
        """Code lines the hunk adds (positive) and drops (negative)."""
        d = Counter(c for c in self.new_code if significant(c))
        d.subtract(Counter(c for c in self.old_code if significant(c)))
        return Counter({c: n for c, n in d.items() if n})


def hunks(old: list[str], new: list[str], old_code: list[str], new_code: list[str]) -> list[Hunk]:
    """The changes from old to new, close ones (up to two lines apart) taken together."""
    ops = [op for op in difflib.SequenceMatcher(None, old, new, autojunk=False).get_opcodes() if op[0] != "equal"]
    out: list[Hunk] = []
    for _, i1, i2, j1, j2 in ops:
        if out and i1 - (out[-1].a + len(out[-1].old)) <= 2:
            h = out[-1]
            h.old, h.new = old[h.a:i2], new[h.b:j2]
        else:
            out.append(Hunk(i1, old[i1:i2], new[j1:j2], j1))
    for h in out:
        h.old_code = old_code[h.a:h.a + len(h.old)]
        h.new_code = new_code[h.b:h.b + len(h.new)]
    return out


class Code:
    """A file's code as the rules see it: its lines counted, and its text without spacing."""

    def __init__(self, src: list[str]):
        code = code_lines(src)
        self.lines = Counter(code)
        self.stream = "".join(code).replace(" ", "")


def line_rule(h: Hunk, now: Code, eng: Code) -> bool | None:
    """Each added line as often as src/ has it, none of the lines src/ dropped for good."""
    d = h.net()
    added = [c for c, n in d.items() if n > 0]
    gone = [c for c, n in d.items() if n < 0 and now.lines[c] == 0]
    if not added and not gone:
        return None
    return all(eng.lines[c] >= now.lines[c] for c in added) and not any(eng.lines[c] for c in gone)


def stream_rule(h: Hunk, now: Code, eng: Code) -> bool | None:
    """The hunk's new code, spacing aside, as often as src/ has it (lines broken elsewhere)."""
    new = "".join(h.new_code).replace(" ", "")
    if len(new) < STREAM_MIN:
        return None
    gone = [c for c, n in h.net().items() if n < 0 and now.lines[c] == 0]
    return eng.stream.count(new) >= now.stream.count(new) and not any(eng.lines[c] for c in gone)


def found_in(h: Hunk, now: Code, eng: Code) -> bool | None:
    """Both rules: found when either finds it, None when neither can judge."""
    verdicts = [line_rule(h, now, eng), stream_rule(h, now, eng)]
    if True in verdicts:
        return True
    return False if False in verdicts else None


def applied(base: list[str], h: Hunk, reverse: bool = False) -> str:
    """base with the hunk applied (reverse: base is R(now)'s side, the hunk taken back out)."""
    if reverse:
        return "".join(base[:h.b] + h.old + base[h.b + len(h.new):])
    return "".join(base[:h.a] + h.new + base[h.a + len(h.old):])


class Merger:
    """git merge-file on temporary copies (the engine/ file itself is never written)."""

    def __init__(self):
        self.dir = tempfile.TemporaryDirectory(prefix="fork_drift.")
        d = Path(self.dir.name)
        self.ours, self.base, self.theirs = d / "engine", d / "base", d / "src"

    def merge(self, ours: str, base: str, theirs: str) -> tuple[int, str]:
        """(conflicts, merged text)."""
        for p, t in ((self.ours, ours), (self.base, base), (self.theirs, theirs)):
            p.write_bytes(t.encode("utf-8", errors="surrogateescape"))
        p = subprocess.run(["git", "merge-file", "-p", "-q", "-L", "engine", "-L", "sync", "-L", "src",
                            str(self.ours), str(self.base), str(self.theirs)], capture_output=True)
        if p.returncode > 127:
            raise RuntimeError(f"git merge-file: {p.stderr.decode().strip()}")
        return p.returncode, p.stdout.decode("utf-8", errors="surrogateescape")

    def close(self) -> None:
        self.dir.cleanup()


def unified(a: list[str], b: list[str], name: str, regrew: bool) -> str:
    name = f"engine/{name}" + (" (its PLATFORM_PC conditionals resolved)" if regrew else "")
    return "".join(difflib.unified_diff(a, b, name, f"{name} (with src/)", n=2))


def hunk_text(h: Hunk) -> str:
    def block(prefix: str, ls: list[str]) -> str:
        return "".join(prefix + x if x.endswith("\n") else prefix + x + "\n" for x in ls)
    return f"@@ R(sync) line {h.a + 1}, R(now) line {h.b + 1} @@\n" + block("-", h.old) + block("+", h.new)


# --- one file --------------------------------------------------------------------------------

@dataclass
class FileResult:
    path: str
    status: str                 # ps1-only, synced, missing, conflict, allowed
    hunks: list[Hunk] = field(default_factory=list)
    note: str = ""


@dataclass
class Calibration:
    """The rules against what a clean merge knows. Per hunk a clean merge finds present, and per
    rule (line, stream, both): (path, hunk, rule, verdict on engine/, verdict with the hunk taken out)."""
    rows: list[tuple[str, Hunk, str, bool | None, bool | None]] = field(default_factory=list)


def check_file(path: str, repo: Repo, base: str, rev: str | None, merger: Merger,
               calib: Calibration | None = None) -> FileResult:
    r_sync = resolved(path, repo.read(base, path))
    r_now = resolved(path, repo.read(rev, path))
    if r_sync == r_now:
        return FileResult(path, "ps1-only")
    # engine/ as it compiles: a PLATFORM_PC conditional that came back into it resolved again.
    eng_data = repo.read(rev, "engine/" + path)
    eng = resolved(path, eng_data)
    regrew = eng is not None and eng.encode("utf-8", errors="surrogateescape") != eng_data
    note = ""

    if r_now is None:
        if eng is None:
            return FileResult(path, "synced", note="deleted in src/ and engine/")
        if eng == r_sync:
            return FileResult(path, "missing", note="deleted in src/, still in engine/")
        return FileResult(path, "conflict", note="deleted in src/, edited in engine/")
    if eng is None:
        if r_sync is None:
            return FileResult(path, "missing", note="new in src/, not in engine/")
        return FileResult(path, "conflict", note="changed in src/, deleted in engine/")
    if r_sync is None:  # new in src/, and engine/ has it: copied when src/ added it
        added = repo.added_at(base, rev, path)
        r_sync = (resolved(path, repo.read(added, path)) if added else None) or ""
        note = f"new in src/ at {added[:12]}" if added else "new in src/"
        if r_sync == r_now:
            return FileResult(path, "synced", note=note + ", unchanged since")
    if eng == r_now:
        return FileResult(path, "synced", note=note or "identical")

    sync_l, now_l, eng_l = lines(r_sync), lines(r_now), lines(eng)
    now_code = code_lines(now_l)
    found = hunks(sync_l, now_l, code_lines(sync_l), now_code)
    now_c, eng_c = Code(now_l), Code(eng_l)
    conflicts, whole = merger.merge(eng, r_sync, r_now)
    fast = conflicts == 0 and whole == eng and calib is None
    for h in found:
        if h.cosmetic():
            h.status = "cosmetic"
            continue
        if fast:
            h.status = "present"
            continue
        conflicts, merged = merger.merge(eng, r_sync, applied(sync_l, h))
        if conflicts == 0 and merged == eng:
            h.status = "present"
            if calib is not None:
                # The same engine/ file without this hunk: taken back out by the reverse merge.
                back_conflicts, back = merger.merge(eng, r_now, applied(now_l, h, reverse=True))
                back_c = Code(lines(back)) if back_conflicts == 0 and back != eng else None
                for name, rule in (("line", line_rule), ("stream", stream_rule), ("both", found_in)):
                    calib.rows.append((path, h, name, rule(h, now_c, eng_c),
                                       None if back_c is None else rule(h, now_c, back_c)))
        elif found_in(h, now_c, eng_c):
            h.status = "present*"
        elif conflicts == 0:
            h.status = "missing"
            h.shown = unified(eng_l, lines(merged), path, regrew)
        else:
            h.status = "conflict"
    bad = {h.status for h in found} & set(FAILING)
    status = "conflict" if "conflict" in bad else "missing" if bad else "synced"
    return FileResult(path, status, found, note)


def apply_allow(results: list[FileResult], allow: list[dict]) -> set[int]:
    """Mark what the allow-list covers; the indexes of the entries that matched something."""
    used: set[int] = set()
    for r in results:
        if r.status not in FAILING:
            continue
        for i, e in enumerate(allow):
            if e.get("path") != r.path:
                continue
            if "hunk" not in e:
                used.add(i)
                r.note = "; ".join(x for x in (r.note, "allowed: " + e.get("reason", "")) if x)
            for h in r.hunks:
                if h.status in FAILING and ("hunk" not in e or h.fingerprint() == e["hunk"]):
                    used.add(i)
                    h.allowed = e.get("reason", "")
        whole = any(e.get("path") == r.path and "hunk" not in e for e in allow)
        if whole or (r.hunks and all(h.allowed for h in r.hunks if h.status in FAILING)):
            r.status = "allowed"
    return used


def run(repo: Repo, base: str, rev: str | None, calib: Calibration | None = None) -> list[FileResult]:
    merger = Merger()
    try:
        return [check_file(p, repo, base, rev, merger, calib) for p in repo.changed(base, rev)]
    finally:
        merger.close()


# --- reports ---------------------------------------------------------------------------------

def tally(items) -> dict[str, int]:
    c: dict[str, int] = {}
    for k in items:
        c[k] = c.get(k, 0) + 1
    return c


def report(results: list[FileResult], verbose: bool) -> None:
    """One line per file; under it each hunk missing or in conflict (verbose: and the rules' finds)."""
    for r in results:
        detail = ", ".join(f"{n} {s}" for s, n in sorted(tally(h.status for h in r.hunks).items()))
        extra = "; ".join(x for x in (detail, r.note) if x)
        print(f"{r.status:9} {r.path}" + (f"  ({extra})" if extra else ""))
        for h in r.hunks:
            if h.status not in FAILING and not (verbose and h.status == "present*"):
                continue
            print(f"  [{h.status} hunk {h.fingerprint()}" + (f", allowed: {h.allowed}" if h.allowed else "") + "]")
            if h.allowed and not verbose:
                continue
            body = h.shown or hunk_text(h)
            print("".join("    " + ln + ("" if ln.endswith("\n") else "\n")
                          for ln in body.splitlines(keepends=True)), end="")


def summary(results: list[FileResult], base: str, rev: str | None, seconds: float) -> str:
    c = tally(r.status for r in results)
    hc = tally(h.status + (" (allowed)" if h.allowed else "") for r in results for h in r.hunks)
    files = ", ".join(f"{c[k]} {k}" for k in ("synced", "ps1-only", "allowed", "missing", "conflict") if c.get(k))
    hunk = ", ".join(f"{n} {k}" for k, n in sorted(hc.items()))
    where = rev[:12] if rev else "the working tree"
    return (f"fork-drift: {len(results)} files of src/ and include/ changed since {base[:12]} ({where}): {files or 'none'}"
            f"; hunks: {hunk or 'none'} ({seconds:.1f} s)")


def calibrate(calib: Calibration) -> None:
    def word(v: bool | None) -> str:
        return "none" if v is None else "found" if v else "absent"
    hunks_on = sum(1 for r in calib.rows if r[2] == "both")
    print(f"calibration: {hunks_on} hunks a clean merge finds present; each rule on the engine/ file, "
          f"then on that file with the hunk taken back out")
    for name in ("line", "stream", "both"):
        rows = [r for r in calib.rows if r[2] == name]
        on = tally(word(r[3]) for r in rows)
        off = tally(word(r[4]) for r in rows if r[4] is not None)
        print(f"  {name:6}  on engine/: {on}  false absent {on.get('absent', 0)} of {len(rows)};  "
              f"hunk taken out: {off}  false present {off.get('found', 0)} of {sum(off.values())}")
    for path, h, name, on, off in calib.rows:
        if name == "both" and (on is False or off is True):
            print(f"  {'false absent ' if on is False else 'false present'} {path} hunk {h.fingerprint()} "
                  f"(R(now) line {h.b + 1})")


def regrown(repo: Repo, rev: str | None) -> int:
    """What the resolver would still take out of engine/: PLATFORM_PC conditionals that came back
    (their directives, and the dead PS1 branches under them), and INCLUDE_ASM lines src/ has dropped."""
    names = (repo.git("ls-files", "--", "engine/src", "engine/include") if rev is None else
             repo.git("ls-tree", "-r", "--name-only", rev, "--", "engine/src", "engine/include")).split("\n")
    files = sites = branches = dead = stale = 0
    for name in sorted(n for n in names if n and Path(n).suffix in TEXT_SUFFIXES):
        data = repo.read(rev, name)
        if data is None:
            continue
        text = data.decode("utf-8")
        old_l = text.split("\n")
        src_l = (repo.read(rev, name[len("engine/"):]) or b"").decode("utf-8").split("\n")
        asm = {norm for norm in (" ".join(x.split()) for x in src_l) if NO_CODE.match(norm)}
        old_asm = [i for i, x in enumerate(old_l) if NO_CODE.match(" ".join(x.split()))
                   and " ".join(x.split()) not in asm]
        new = fork_engine.resolve(text)
        n_sites = n_branches = n_dead = 0
        if new != text:
            new_l = new.split("\n")
            n_sites = sum(1 for ln in old_l if fork_engine.DIRECTIVE.match(ln) and fork_engine.mentions_known(ln))
            for op, i1, i2, _, _ in difflib.SequenceMatcher(None, old_l, new_l, autojunk=False).get_opcodes():
                if op in ("delete", "replace"):
                    code = [x for x in old_l[i1:i2] if not fork_engine.DIRECTIVE.match(x) and x.strip()]
                    n_dead += len(code)
                    n_branches += 1 if code else 0
        if not n_sites and not old_asm:
            continue
        files += 1
        sites, branches, dead, stale = sites + n_sites, branches + n_branches, dead + n_dead, stale + len(old_asm)
        parts = [f"{n_sites} PLATFORM_PC directives"] if n_sites else []
        if n_dead:
            parts.append(f"{n_branches} dead PS1 branches ({n_dead} lines)")
        parts += [f"stale INCLUDE_ASM at line {i + 1}" for i in old_asm]
        print(f"{name}: " + ", ".join(parts))
    print(f"fork-drift regrown: {files} engine/ files, {sites} PLATFORM_PC directives, {branches} dead PS1 "
          f"branches ({dead} lines), {stale} INCLUDE_ASM lines src/ no longer has")
    return 0


# --- main ------------------------------------------------------------------------------------

def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--gate", action="store_true", help="exit 1 on a hunk missing or in conflict")
    ap.add_argument("--update", action="store_true", help="advance synced_through to HEAD when nothing is missing")
    ap.add_argument("--from", dest="base", help="the sync point to check from (default: the manifest's)")
    ap.add_argument("--rev", help="read src/ and engine/ at this commit (default: the working tree)")
    ap.add_argument("--calibrate", action="store_true", help="measure the rules on hunks whose answer is known")
    ap.add_argument("--regrown", action="store_true", help="list PLATFORM_PC conditionals back in engine/")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the hunks the rules found, and allowed ones")
    ap.add_argument("--root", type=Path, default=ROOT, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)

    repo = Repo(a.root.resolve())
    try:
        if a.regrown:
            return regrown(repo, a.rev)
        m = load_manifest(repo.root)
        base = repo.commit(a.base or sync_point(m))
        rev = repo.commit(a.rev) if a.rev else None
        if a.update and (a.base or a.rev):
            print("fork-drift: --update takes neither --from nor --rev", file=sys.stderr)
            return 2
        start = time.monotonic()
        calib = Calibration() if a.calibrate else None
        results = run(repo, base, rev, calib)
        allow = m.get("drift_allow", [])
        used = apply_allow(results, allow)
        seconds = time.monotonic() - start
        if calib is not None:
            calibrate(calib)
        else:
            report(results, a.verbose)
        print(summary(results, base, rev, seconds))
        bad = [r for r in results if r.status in FAILING]
        if a.update:
            if bad:
                print(f"fork-drift: not updated: {len(bad)} files missing or in conflict (mirror them into "
                      f"engine/, or allow them in {MANIFEST_REL} with a reason)", file=sys.stderr)
                return 1
            head = repo.commit("HEAD")
            kept = apply_allow(run(repo, head, None), allow)
            m["synced_through"] = head
            m["drift_allow"] = [e for i, e in enumerate(allow) if i in kept]
            save_manifest(repo.root, m)
            print(f"fork-drift: engine/ synced through {head[:12]} (was {base[:12]})")
            for i, e in enumerate(allow):
                if i not in kept:
                    print(f"  allow-list entry absorbed: {e.get('path')} {e.get('hunk', '')}: {e.get('reason', '')}")
            return 0
        for i, e in enumerate(allow):
            if i not in used:
                print(f"fork-drift: allow-list entry matches nothing: {e.get('path')} {e.get('hunk', '')}")
        return 1 if a.gate and bad else 0
    finally:
        repo.close()


if __name__ == "__main__":
    sys.exit(main())
