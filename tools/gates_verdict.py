#!/usr/bin/env python3
"""Say whether a finished run of tools/gates.sh holds a release, and which other failures to file.

    tools/gates.sh > gates.log; python tools/gates_verdict.py gates.log
    python tools/gates_verdict.py --json - < gates.log

It reads the summary gates.sh ends with (the heading, a line per gate, the count of failures) and
nothing else: it runs no gate. Each gate is in one of two classes, in TABLE below:

    hold   a build of the game, a game test, or a save-state check on the game: a failure holds the
           release
    file   everything else (lints, catalogs, packaging, the tools' own tests...): a failure is to be
           filed as an issue, and the release may go

A failed gate that TABLE does not name holds the release and reads "unclassified", so a new gate
cannot slip through: add it to TABLE. A name of --only or --require that no gate ran under fails in
gates.sh; it holds the release when it stands for a gate of the hold class, or for none TABLE names.

A skipped gate proves nothing but holds nothing (gates.sh --require makes a skip fail). The skipped
gates of the hold class are listed apart from the others, and so are those with no line at all
(--only, --no-ninja and --no-tests leave gates out, and so does a build that failed before them).

--json prints one object: "verdict" ("go", "held" or "none"), "outputs" (the folder of the gates'
full outputs), "hold" and "file" (the failed gates), "skipped_hold" and "skipped_file", each a list
of {"gate", "kind", "detail"}, and "not_run_hold", a list of names. Without a verdict it holds only
"verdict" and "error".

Exit status: 0 the release may go, 1 it is held, 2 no verdict: bad usage, input that cannot be read,
or a run that cannot be trusted (no summary, one cut short, counts that do not match its lines, a line
that is not a gate's, more than one summary, or text after it).
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from fnmatch import fnmatchcase
from typing import NamedTuple

HOLD, FILE = "hold", "file"
UNCLASSIFIED = "unclassified"

# Every gate tools/gates.sh can record, each once: its class, the kind of check it is, and the names.
TABLE = (
    # The PS1 images, the executables the gates link, and the configure steps before them (gates.sh records
    # a configure step only when it failed).
    (HOLD, "build", """
        ninja port-jp updater enhanced enhanced-jp both-engines-config-jp android-compile windows-syntax four-part
        configure configure-jp configure-updater configure-enhanced configure-enhanced-jp configure-both
        configure-four-part configure-pie configure-pie-enhanced configure-pie-jp configure-pie-jp-enhanced"""),
    # Each builds its executable first, and fails when that does not link.
    (HOLD, "game test", "port-tests port-tests-jp jp-fights attack-viewer both-engines four-part-start"),
    (HOLD, "save state", """
        state-compat state-compat-four-part state-sweep state-untyped state-schema stateschema-c statevars statevars-updater"""),

    (FILE, "source check", """
        check_bss busywait uninit scratchpad envcheck tailcheck stubcheck fork-drift fork-verify
        hostcheck-us hostcheck-game-us hostcheck-enhanced-us hostcheck-jp hostcheck-game-jp hostcheck-enhanced-jp
        declcheck-us declcheck-game-us declcheck-enhanced-us declcheck-jp declcheck-game-jp declcheck-enhanced-jp
        heapsizes-us heapsizes-jp argorder-us argorder-jp cuttables-us cuttables-jp xmodcheck-us xmodcheck-jp"""),
    # Retail data in an executable or a table: the build itself is whole, and packaging a release checks the
    # executables it stages again.
    (FILE, "retail data", """
        payload payload-jp payload-updater payload-enhanced payload-enhanced-jp payload-four-part payload-android
        link-tables-us link-tables-jp"""),
    # The macOS link is of a check program, not of the game; mali-shaders compiles a build's finished shaders
    # for GPUs this machine does not have.
    (FILE, "other platforms", "darwin-plans darwin-link mali-shaders"),
    (FILE, "packaging", """
        deb-package-us deb-assets-us deb-build-us deb-ubuntu-us deb-container-us deb-container-run-us
        deps-tests dav1d-helper android-start-tests update-manifest-tests apt-repo-tests freebsd-release-tests"""),
    (FILE, "catalog", "l10n menu-paths modsig publish-classes tool-manifest"),
    # Tests of the tools on fixtures, the save-state tools' too: the checks on the game itself are above.
    (FILE, "tools' own tests", """
        tool-tests beetle-capture retail-heap interpolation-coverage payload-tests port-runner state-runner
        state-schema-tests engine-part-tests statecanon-tests state-compat-tests art-tags chapter-row doll-queue"""),
)
CLASSES = {gate: (cls, kind) for cls, kind, gates in TABLE for gate in gates.split()}
# Gates of the hold class whose missing line says nothing: recorded only on a failure, or only when asked for.
OFTEN_ABSENT = re.compile(r"configure.*|android-compile|four-part|four-part-start|state-compat-four-part")

HEADING = re.compile(r"gates \(full outputs in (.*)/\):")
ROW = re.compile(r"  (ok  |FAIL|skip)  (\S+)(.*)", re.S)
LAST = re.compile(r"(?:all gates pass|([1-9][0-9]*) gate\(s\) failed)"
                  r"(?: \(([1-9][0-9]*) skipped: they prove nothing here\))?")
# What gates.sh says of a word of --only or --require that no gate ran under: the word may be a pattern, or
# a name without its -us/-jp.
NEVER_RAN = ("--only names it, but no gate of that name ran",
             "required, but it did not run (--only, --no-ninja or --no-tests left it out)")


class NoVerdict(Exception):
    """The input is no finished run's output: nothing can be said about the release."""


class Row(NamedTuple):
    mark: str
    gate: str
    detail: str


def read_row(line: str, number: int) -> Row:
    """A gate's line, exactly as record() in tools/gates.sh pads it."""
    m = ROW.fullmatch(line)
    pad = " " * max(1, 15 - len(m[2])) if m else ""
    if not m or not m[3].startswith(pad):
        raise NoVerdict(f"line {number} is not a gate's line: {line!r}")
    return Row(m[1].strip(), m[2], m[3][len(pad):])


def read_summary(text: str) -> tuple[str, list[Row]]:
    """The folder of the full outputs and the gates' lines; NoVerdict unless the summary is whole."""
    lines = text.split("\n")  # (not splitlines: a detail may hold a carriage return or a form feed)
    heads = [i for i, line in enumerate(lines) if HEADING.fullmatch(line)]
    if not heads:
        raise NoVerdict("no summary of tools/gates.sh in the input: the run did not finish, or this is not its output")
    if len(heads) > 1:
        raise NoVerdict(f"{len(heads)} summaries in the input: give it the output of one run")
    at = heads[0] + 1
    rows = []
    while at < len(lines) and lines[at].startswith("  "):
        rows.append(read_row(lines[at], at + 1))
        at += 1
    if not any(lines[at:]):
        raise NoVerdict("the summary is cut short: its last line, the count of failures, is missing")
    last = LAST.fullmatch(lines[at])
    if not last:
        raise NoVerdict(f"line {at + 1} is neither a gate's line nor the summary's last line: {lines[at]!r}")
    if any(lines[at + 1:]):
        raise NoVerdict(f"text after the summary's last line (line {at + 1}): the run's output ends with it")
    if not rows:
        raise NoVerdict("the summary has no gate in it")
    for mark, what, said in (("FAIL", "failed", last[1]), ("skip", "skipped", last[2])):
        shown = sum(row.mark == mark for row in rows)
        if shown != int(said or 0):
            raise NoVerdict(f"the summary's last line counts {said or 0} {what} gate(s), its lines show {shown}")
    return HEADING.fullmatch(lines[heads[0]])[1], rows


def classify(row: Row) -> tuple[str, str]:
    """The class and kind of a gate's line; an unknown gate is of the hold class, unclassified."""
    if row.gate in CLASSES:
        return CLASSES[row.gate]
    if row.detail in NEVER_RAN:
        pattern = row.gate.replace("[^", "[!")  # (the shell takes both, fnmatch only the second)
        found = [CLASSES[gate] for gate in CLASSES
                 if any(fnmatchcase(gate, pattern + end) for end in ("", "-us", "-jp"))]
        if found:
            return next((c for c in found if c[0] == HOLD), found[0])
    return HOLD, UNCLASSIFIED


def judge(text: str) -> dict:
    """The verdict on a run's output, as --json prints it; NoVerdict when the run cannot be trusted."""
    outputs, rows = read_summary(text)
    lists: dict[tuple[str, str], list[dict]] = {(mark, cls): [] for mark in ("FAIL", "skip") for cls in (HOLD, FILE)}
    for row in rows:
        if row.mark != "ok":
            cls, kind = classify(row)
            lists[row.mark, cls].append({"gate": row.gate, "kind": kind, "detail": row.detail})
    seen = {row.gate for row in rows}
    return {
        "verdict": "held" if lists["FAIL", HOLD] else "go",
        "outputs": outputs,
        "hold": lists["FAIL", HOLD],
        "file": lists["FAIL", FILE],
        "skipped_hold": lists["skip", HOLD],
        "skipped_file": lists["skip", FILE],
        "not_run_hold": [gate for gate, (cls, _) in CLASSES.items()
                         if cls == HOLD and gate not in seen and not OFTEN_ABSENT.fullmatch(gate)],
    }


def show(report: dict) -> None:
    for key, title in (("hold", "failed, and hold the release:"),
                       ("file", "failed, to be filed:"),
                       ("skipped_hold", "skipped, though a failure would hold the release (a skip proves nothing):"),
                       ("skipped_file", "skipped, others:")):
        if report[key]:
            print(title)
            for g in report[key]:
                print(f"  {g['gate']:<24} [{g['kind']}] {g['detail']}")
    if report["not_run_hold"]:
        print("not in this run, though a failure would hold the release:")
        print(f"  {' '.join(report['not_run_hold'])}")
    print(f"gates_verdict: {'the release is held' if report['verdict'] == 'held' else 'the release may go'}: "
          f"{len(report['hold'])} failed gate(s) hold it, {len(report['file'])} to file; "
          f"{len(report['skipped_hold'])} skipped and {len(report['not_run_hold'])} not run that could have held it "
          f"(full outputs in {report['outputs']}/)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("output", help="a file with the output of tools/gates.sh, or - for standard input")
    ap.add_argument("--json", action="store_true", help="print the verdict as JSON")
    args = ap.parse_args()
    try:
        try:
            with open(0 if args.output == "-" else args.output, "rb") as f:
                data = f.read()
        except OSError as e:
            raise NoVerdict(f"cannot read {args.output}: {e.strerror}") from e
        report = judge(data.decode(errors="backslashreplace"))  # (gates.sh cuts long details by the byte)
    except NoVerdict as e:
        if args.json:
            print(json.dumps({"verdict": "none", "error": str(e)}, indent=2))
        print(f"gates_verdict: no verdict: {e}", file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        show(report)
    return 1 if report["verdict"] == "held" else 0


if __name__ == "__main__":
    sys.exit(main())
