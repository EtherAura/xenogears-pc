#!/usr/bin/env python3
"""tools/fork_drift.py on small src/ and engine/ pairs in a temporary git repository.

Each test starts from a fork: src/a.c with a PC side and a PS1 side, engine/src/a.c as the fork's
resolver makes it, and a manifest synced through that commit. Then src/ (and engine/) change:
a PC change mirrored (synced), not mirrored (missing, the hunk shown), mirrored elsewhere in the
file (found by the rules), or where engine/ rewrote the lines (conflict); a change on the PS1 side
only, or in comments, counts for nothing; an allow-list entry, for a hunk or a whole file, lets a
difference through and is dropped once --update absorbs it; --update refuses while anything is
missing; --rev reads a commit, not the working tree; a new file; a PLATFORM_PC conditional that
came back into engine/ is read resolved."""
from contextlib import redirect_stderr, redirect_stdout
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import fork_drift as D
import fork_engine

SRC = """\
#include "common.h"

void setup(void) {
    a = 1;
#ifdef PLATFORM_PC
    pcHook(1);
#else
    ps1Only(1);
#endif
    b = 2;
}

void second(void) {
    c = 3;
    d = 4;
    e = 5;
}

void third(void) {
    f = 6;
    g = 7;
    h = 8;
}
"""

ENV = {**os.environ, "GIT_AUTHOR_NAME": "test", "GIT_AUTHOR_EMAIL": "test@example.invalid",
       "GIT_COMMITTER_NAME": "test", "GIT_COMMITTER_EMAIL": "test@example.invalid",
       "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}


class Fork(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="fork-drift-")
        self.root = Path(self.tmp.name)
        self.git("init", "-q", "-b", "main")
        self.write("src/a.c", SRC)
        self.write("engine/src/a.c", fork_engine.resolve(SRC))
        self.fork = self.commit("fork")
        self.write_manifest({"generated_from": self.fork, "synced_through": self.fork, "drift_allow": []})
        self.commit("manifest")

    def tearDown(self):
        self.tmp.cleanup()

    def git(self, *args):
        return subprocess.run(["git", *args], cwd=self.root, env=ENV, check=True, capture_output=True,
                              text=True).stdout.strip()

    def write(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def read(self, rel):
        return (self.root / rel).read_text()

    def edit(self, rel, old, new):
        text = self.read(rel)
        self.assertIn(old, text)
        self.write(rel, text.replace(old, new, 1))

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", message)
        return self.git("rev-parse", "HEAD")

    def manifest(self):
        return json.loads(self.read("engine/FORK_MANIFEST.json"))

    def write_manifest(self, m):
        self.write("engine/FORK_MANIFEST.json", json.dumps(m, indent=1, sort_keys=True) + "\n")

    def allow(self, *entries):
        m = self.manifest()
        m["drift_allow"] = list(entries)
        self.write_manifest(m)

    def drift(self, *args):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = D.main(["--root", str(self.root), *args])
        return code, out.getvalue() + err.getvalue()

    def status(self, text, path="src/a.c"):
        for line in text.splitlines():
            parts = line.split()
            if len(parts) > 1 and parts[1] == path:
                return parts[0]
        return None

    def results(self, rev=None):
        repo = D.Repo(self.root)
        try:
            return D.run(repo, repo.commit(D.sync_point(self.manifest())), rev and repo.commit(rev))
        finally:
            repo.close()

    def fingerprint(self, status):
        return next(h.fingerprint() for r in self.results() for h in r.hunks if h.status == status)


class TestDrift(Fork):
    def test_nothing_changed_passes(self):
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertIn("0 files of src/ and include/ changed", out)

    def test_pc_change_mirrored_is_synced(self):
        self.edit("src/a.c", "    pcHook(1);\n", "    pcHook(1);\n    pcFix(2);\n")
        self.edit("engine/src/a.c", "    pcHook(1);\n", "    pcHook(1);\n    pcFix(2);\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.status(out), "synced")

    def test_pc_change_not_mirrored_is_missing_and_shown(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = 4;\n#ifdef PLATFORM_PC\n    pcGuard(d);\n#endif\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.status(out), "missing")
        self.assertIn("+    pcGuard(d);", out)  # resolved: no #ifdef in what engine/ should receive
        self.assertNotIn("+#ifdef", out)
        code, _ = self.drift()  # a report without --gate does not fail
        self.assertEqual(code, 0)

    def test_ps1_only_change_counts_for_nothing(self):
        self.edit("src/a.c", "    ps1Only(1);\n", "    ps1Only(1);\n    ps1Also(2);\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.status(out), "ps1-only")

    def test_comment_only_change_is_cosmetic(self):
        self.edit("src/a.c", "    e = 5;\n", "    e = 5; /* the fifth */\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertIn("1 cosmetic", out)

    def test_change_where_engine_rewrote_the_lines_is_a_conflict(self):
        self.edit("engine/src/a.c", "    e = 5;\n", "    e = enhancedFive();\n")
        self.edit("src/a.c", "    e = 5;\n", "    e = pcFive();\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.status(out), "conflict")
        self.assertIn("+    e = pcFive();", out)

    def test_change_mirrored_elsewhere_is_found_by_the_rules(self):
        # engine/ put the same call (too short for the stream rule) in another function, and
        # rewrote the lines around src/'s place.
        self.edit("engine/src/a.c", "    c = 3;\n", "    c = enhancedThree();\n")
        self.edit("engine/src/a.c", "    g = 7;\n", "    g = 7;\n    pcHk(c);\n")
        self.edit("src/a.c", "    c = 3;\n", "    c = 3;\n    pcHk(c);\n")
        code, out = self.drift("--gate", "-v")
        self.assertEqual(code, 0, out)
        self.assertIn("present*", out)

    def test_change_mirrored_with_other_line_breaks_is_found_by_the_stream_rule(self):
        self.edit("src/a.c", "    f = 6;\n", "    if (!pcSkipSixth()) /* the PC may skip it */\n    {\n        f = 6;\n    }\n")
        self.edit("engine/src/a.c", "    f = 6;\n", "    if (!pcSkipSixth()) {\n        f = 6;\n    }\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)

    def test_one_of_two_identical_hunks_missing_is_missing(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = 4;\n    pcTwice();\n")
        self.edit("src/a.c", "    g = 7;\n", "    g = 7;\n    pcTwice();\n")
        self.edit("engine/src/a.c", "    d = 4;\n", "    d = 4;\n    pcTwice();\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)
        self.assertIn("1 missing", out)

    def test_allow_list_entry_for_a_hunk_lets_it_through(self):
        self.edit("src/a.c", "    h = 8;\n", "    h = pcTimeModel(8);\n")
        fp = self.fingerprint("missing")
        self.allow({"path": "src/a.c", "hunk": fp, "reason": "Original only"})
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.status(out), "allowed")
        self.assertIn("allowed: Original only", out)
        # Another miss in the same file still fails.
        self.edit("src/a.c", "    c = 3;\n", "    c = pcThree();\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)

    def test_allow_list_entry_for_a_file_covers_every_hunk(self):
        self.edit("src/a.c", "    h = 8;\n", "    h = pcTimeModel(8);\n")
        self.edit("src/a.c", "    c = 3;\n", "    c = pcThree();\n")
        self.allow({"path": "src/a.c", "reason": "Original only"})
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)

    def test_stale_allow_list_entry_is_reported(self):
        self.allow({"path": "src/a.c", "hunk": "0123456789", "reason": "gone"})
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertIn("allow-list entry matches nothing", out)

    def test_update_refuses_while_missing_then_advances(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        head = self.commit("a PC change")
        code, out = self.drift("--update")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.manifest()["synced_through"], self.fork)
        self.edit("engine/src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        code, out = self.drift("--update")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.manifest()["synced_through"], head)
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        self.assertIn("0 files of src/ and include/ changed", out)

    def test_update_absorbs_allowed_differences(self):
        self.edit("src/a.c", "    h = 8;\n", "    h = pcTimeModel(8);\n")
        head = self.commit("Original only")
        self.allow({"path": "src/a.c", "hunk": self.fingerprint("missing"), "reason": "Original only"})
        code, out = self.drift("--update")
        self.assertEqual(code, 0, out)
        self.assertIn("allow-list entry absorbed", out)
        self.assertEqual(self.manifest()["synced_through"], head)
        self.assertEqual(self.manifest()["drift_allow"], [])
        # The difference stays, and a later src/ change next to it still merges.
        self.edit("src/a.c", "    f = 6;\n", "    f = pcSix();\n")
        self.edit("engine/src/a.c", "    f = 6;\n", "    f = pcSix();\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)

    def test_rev_reads_the_commit_not_the_working_tree(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        self.commit("a PC change")
        self.edit("engine/src/a.c", "    d = 4;\n", "    d = pcFour();\n")  # mirrored, not committed
        self.assertEqual(self.drift("--gate")[0], 0)
        code, out = self.drift("--gate", "--rev", "HEAD")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.status(out), "missing")

    def test_from_checks_another_sync_point(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        later = self.commit("a PC change")
        self.assertEqual(self.drift("--gate")[0], 1)
        self.assertEqual(self.drift("--gate", "--from", later)[0], 0)

    def test_new_file_missing_then_copied(self):
        self.write("include/pc_new.h", "void pcNew(void);\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.status(out, "include/pc_new.h"), "missing")
        self.commit("a new header")
        self.write("engine/include/pc_new.h", "void pcNew(void);\n/* Enhanced: its own note */\nvoid pcMore(void);\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        # A change to it after src/ added it is checked against engine/'s copy.
        self.edit("include/pc_new.h", "void pcNew(void);\n", "void pcNew(void);\nint pcLater(void);\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 1, out)
        self.assertIn("+int pcLater(void);", out)

    def test_regrown_conditional_in_engine_is_read_resolved(self):
        # engine/ wrote the hook with its PS1 side again; as compiled, it has the change.
        self.edit("engine/src/a.c", "    d = 4;\n", "#ifdef PLATFORM_PC\n    d = pcFour();\n#else\n    d = 4;\n#endif\n")
        self.edit("src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        code, out = self.drift("--gate")
        self.assertEqual(code, 0, out)
        code, out = self.drift("--regrown")
        self.assertIn("engine/src/a.c: 1 PLATFORM_PC directives, 1 dead PS1 branches (1 lines)", out)

    def test_calibration_runs(self):
        self.edit("src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        self.edit("engine/src/a.c", "    d = 4;\n", "    d = pcFour();\n")
        self.edit("engine/src/a.c", "    g = 7;\n", "    g = enhancedSeven();\n")
        code, out = self.drift("--calibrate")
        self.assertEqual(code, 0, out)
        self.assertIn("1 hunks a clean merge finds present", out)
        self.assertIn("false present 0 of 1", out)


if __name__ == "__main__":
    unittest.main()
