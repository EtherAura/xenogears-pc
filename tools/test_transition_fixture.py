"""Exercise the transition fixture generator with synthetic C source."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().with_name("transition_fixture.py")
KEPT = (
    "void initTransitionFadeGrid(void) { /* { */ }",
    "void renderTransitionFadeGrid(void) { if (1) { return; } }",
    "extern int transitionState;",
    'void setupScreenTransitionPoly(void) { const char *s = "}"; }',
    "void fadeTransitionGridCorner(void) { transitionState++; }",
    "void renderScreenTransitionPoly(void) { transitionState--; }",
    "void freeTransitionFadeGrid(void) { transitionState = 0; }",
)
SENTINEL = b"existing fixture\n"


class TransitionFixtureTests(unittest.TestCase):
    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=".")))
        self.source = root / "source.c"
        self.target = root / "fixture.c"

    def generate(self, items):
        self.source.write_text("\n".join(items))
        return subprocess.run(
            [sys.executable, "-B", str(SCRIPT), str(self.source), str(self.target)],
            capture_output=True, text=True, timeout=10,
        )

    def test_selects_verbatim_bodies_and_declaration_in_source_order(self):
        result = self.generate((*KEPT[:2], "void unrelated(void) { return; }", *KEPT[2:]))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            self.target.read_text(),
            "/* Generated from the actual game source; do not edit. */\n" + "\n\n".join(KEPT) + "\n",
        )

    def assert_rejected(self, items, diagnostic):
        self.target.write_bytes(SENTINEL)
        result = self.generate(items)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(diagnostic, result.stderr)
        self.assertIn("freeTransitionFadeGrid", result.stderr)
        self.assertEqual(self.target.read_bytes(), SENTINEL)

    def test_prototype_does_not_supply_a_body(self):
        self.assert_rejected((*KEPT[:-1], "void freeTransitionFadeGrid(void);"), "missing fixture functions")

    def test_duplicate_body(self):
        self.assert_rejected((*KEPT, KEPT[-1]), "duplicate fixture function")

    def test_truncated_body(self):
        self.assert_rejected((*KEPT[:-1], "void freeTransitionFadeGrid(void) { return;"),
                             "truncated fixture function")

    def test_only_nested_block_closes_at_eof(self):
        # The brace in the comment must not close the outer body.
        body = "void freeTransitionFadeGrid(void) { /* } */ if (1) { return; }"
        self.assert_rejected((*KEPT[:-1], body), "truncated fixture function")


if __name__ == "__main__":
    unittest.main()
