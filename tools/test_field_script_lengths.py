#!/usr/bin/env python3
"""The gallery's reader of the field scripts against the game's own instruction handlers.

    python tools/test_field_script_lengths.py            # the test
    python tools/test_field_script_lengths.py 52 FE77    # what these handlers do, in every build of the C

port/src/extras/gallery_refs.c steps through a field's script with a table of instruction lengths. The game has
no such table: the handler of each instruction (src/field/) moves the script's place, mCC_scriptPC, itself. This
test reads the C of all 256 + 227 handlers, follows every way through each, the functions it calls to move the
place included, and notes where the script goes on: some bytes further, at an address the instruction holds, or
nowhere, each with the values of the first argument byte it is for. The reader, built here, has to say the same:
xgFieldOpLength, xgFieldJumpOffset and xgFieldEndsFlow. A handler this test cannot follow fails it.

It reads the handlers of both engines (src/ and engine/), for both regions, as the PlayStation and as the port
build them. A handler that moves another actor's place is taken not to mean its own.

With disc images in bin/ it also has the reader go through every field script on them: no routine, jump or call
may lead into the middle of an instruction. Needs a C compiler (CC, or cc).
"""

from __future__ import annotations

import ctypes
import itertools
import operator
import os
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from xenofs import Disc, lzss_decompress  # noqa: E402
from xgrun import disc_image  # noqa: E402

CC = os.environ.get("CC", "cc")
READER = ROOT / "port/src/extras/gallery_refs.c"
# The two dispatch tables as C (the gate darwin-plans keeps them true).
TABLES = ROOT / "port/src/system/test/macos_modules/us-original/field.c"
FLAGS = ["-E", "-P", "-std=gnu89", "-nostdinc", "-fno-builtin", "-funsigned-char", "-D_LANGUAGE_C", "-w"]
BUILDS = [(tree, version, port) for tree, port in (("src", False), ("src", True), ("engine/src", True))
          for version in ("US", "JP")]

# The handlers with a second way on, by the bytes it takes from the instruction's start. The reader takes the
# other one: the way that runs the instruction that follows.
SECOND_WAY = {
    (0xD4,): 6,       # the dialogue of a party member who is not there: past the 0x9C that waits for it
    (0xFC,): 6,       # the same
    (0xFE, 0x18): 5,  # a character who is in the party, or for whom it has no place: past the 0xFE 0x1A that
    (0xFE, 0xC6): 6,  # waits for the loading
    (0x9A,): 6,       # a camera move of no steps: past a 0x26 that waits for it
    (0x12,): 4,       # a change of field while another is under way: into its own arguments, without 0x98's step
}
US_ONLY = (0xFE, 0xE2)
# (field, place): field 489's 0xFE 0xA0 is in an older, shorter form; the handler's arguments would end past the script.
CUT_SHORT = {(489, 0x0D)}


class Unreadable(Exception):
    pass


# ---- C, as far as the handlers need it -----------------------------------------------------------------------

TOKEN = re.compile(r"""0[xX][0-9a-fA-F]+[uUlL]*|\d+\.?\d*(?:[eE][-+]?\d+)?[uUlLfF]*|[A-Za-z_]\w*
                       |"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'
                       |<<=|>>=|\.\.\.|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||[-+*/%&|^]=|\S""", re.X)
KEYWORDS = set("void char short int long float double signed unsigned struct union enum const volatile static extern "
               "register inline __inline __inline__".split())
ASM = {"asm", "__asm__", "__asm"}
ASSIGN = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="}
LEVEL = {"*": 10, "/": 10, "%": 10, "+": 9, "-": 9, "<<": 8, ">>": 8, "<": 7, ">": 7, "<=": 7, ">=": 7, "==": 6,
         "!=": 6, "&": 5, "^": 4, "|": 3, "&&": 2, "||": 1}


def is_name(token: str) -> bool:
    return token[0].isalpha() or token[0] == "_"


class Unit:
    """A preprocessed file: its tokens, its type names, and where each function's parameters start."""

    def __init__(self, text: str):
        t = self.tokens = TOKEN.findall(re.sub(r"^#.*$", "", text, flags=re.M))
        self.pair, opened = {}, []
        for i, x in enumerate(t):
            if x in "([{":
                opened.append(i)
            elif x in ")]}":
                self.pair[opened.pop()] = i
        self.types, self.functions = set(), {}
        i = start = 0
        while i < len(t):
            if t[i] == "(" and t[start] != "typedef" and i > start and is_name(t[i - 1]) \
                    and t[self.pair[i] + 1:self.pair[i] + 2] == ["{"]:
                self.functions[t[i - 1]] = i + 1
                i = start = self.pair[self.pair[i] + 1] + 1
                continue
            if t[i] == ";":
                if t[start] == "typedef":
                    self.types.add(self.type_name(start, i))
                start = i + 1
            i = self.pair.get(i, i) + 1

    def type_name(self, i: int, end: int) -> str:
        name = ""
        while i < end:
            t = self.tokens[i]
            if t == "(" and self.tokens[i + 1] == "*":
                return self.tokens[i + 2]
            if t in "([" and name != "__attribute__":
                return name
            name = t if is_name(t) else name
            i = self.pair.get(i, i) + 1
        return name


class Function:
    """A function's body as nested tuples, the kind of each statement and expression first."""

    def __init__(self, unit: Unit, name: str):
        self.name, self.t, self.pair, self.types = name, unit.tokens, unit.pair, unit.types
        first = unit.functions[name]
        end = self.pair[first - 1]
        self.params, depth, last = [], 0, "void"
        for x in [*self.t[first:end], ","]:
            depth += (x in "([") - (x in ")]")
            if x == "," and depth == 0 and last != "void":
                self.params.append(last)
            last = x if is_name(x) else last
        self.locals = set(self.params)
        self.i = end + 1
        self.body = self.statement()

    def at(self, *tokens: str) -> bool:
        return self.t[self.i] in tokens

    def at_type(self) -> bool:
        return self.t[self.i] in KEYWORDS or self.t[self.i] in self.types

    def bad(self) -> Unreadable:
        return Unreadable(f"{self.name}: cannot read {' '.join(self.t[max(self.i - 8, 0):self.i + 5])}")

    def take(self, want: str | None = None) -> str:
        if want is not None and not self.at(want):
            raise self.bad()
        self.i += 1
        return self.t[self.i - 1]

    def skip(self) -> None:
        """Past the brackets that open here and what they hold."""
        self.i = self.pair[self.i] + 1

    # -- statements

    def statement(self):
        t = self.take()
        if t == "{":
            out = []
            while not self.at("}"):
                out.append(self.statement())
            self.i += 1
            return ("block", *out)
        if t == ";":
            return ("block",)
        if t in ASM:
            while not self.at("("):
                self.i += 1
            self.skip()
            self.take(";")
            return ("asm",)
        if t == "if":
            c, a, b = self.group(), self.statement(), ("block",)
            if self.at("else"):
                self.i += 1
                b = self.statement()
            return ("if", c, a, b)
        if t == "while":
            return ("for", None, self.group(), None, self.statement())
        if t == "do":
            body = self.statement()
            self.take("while")
            c = self.group()
            self.take(";")
            return ("do", body, c)
        if t == "for":
            self.take("(")
            head = []
            for end in ";;)":
                head.append(None if self.at(end) else self.expression())
                self.take(end)
            return ("for", *head, self.statement())
        if t == "switch":
            return ("switch", self.group(), self.statement())
        if t in ("case", "default"):
            value = self.conditional() if t == "case" else None
            self.take(":")
            return ("case", value)
        if t in ("break", "continue", "goto", "return"):
            value = None if self.at(";") else self.take() if t == "goto" else self.expression()
            self.take(";")
            return (t, value)
        if is_name(t) and self.at(":"):
            self.i += 1
            return ("label", t)
        self.i -= 1
        if self.at_type():
            return self.declaration()
        e = self.expression()
        self.take(";")
        return ("expression", e)

    def declaration(self):
        external = named = False
        while self.at_type() and not (named and self.t[self.i] in self.types):
            t = self.take()
            external |= t == "extern"
            named |= t in self.types or t in ("struct", "union", "enum")
            if t in ("struct", "union", "enum"):
                if is_name(self.t[self.i]):
                    self.i += 1
                if self.at("{"):
                    self.skip()
        out = []
        while not self.at(";"):
            while self.at("*", "const", "volatile", ","):
                self.i += 1
            name = next(x for x in self.t[self.i:] if is_name(x))
            function = False
            if not self.at("("):  # else a pointer to a function
                self.i += 1
                function = self.at("(")
            while self.at("(", "[", *ASM):
                if self.t[self.i] in ASM:
                    self.i += 1
                self.skip()
            value = None
            if self.at("="):
                self.i += 1
                if self.at("{"):
                    self.skip()
                else:
                    value = self.assignment()
            if not external and not function:
                self.locals.add(name)
                out.append(("set", name, value))
            if not self.at(",", ";"):
                raise self.bad()
        self.i += 1
        return ("block", *out)

    # -- expressions

    def group(self):
        self.take("(")
        e = self.expression()
        self.take(")")
        return e

    def expression(self):
        e = self.assignment()
        while self.at(","):
            self.i += 1
            e = ("then", e, self.assignment())
        return e

    def assignment(self):
        left = self.conditional()
        if self.t[self.i] not in ASSIGN:
            return left
        op = self.take()
        right = self.assignment()
        return ("assign", left, right if op == "=" else ("op", op[:-1], left, right))

    def conditional(self):
        c = self.binary(1)
        if not self.at("?"):
            return c
        self.i += 1
        a = self.expression()
        self.take(":")
        return ("either", c, a, self.conditional())

    def binary(self, level: int):
        left = self.unary()
        while LEVEL.get(self.t[self.i], 0) >= level:
            op = self.take()
            left = ("op", op, left, self.binary(LEVEL[op] + 1))
        return left

    def unary(self):
        t = self.take()
        if t == "__extension__":
            return self.unary()
        if t in ("++", "--"):
            e = self.unary()
            return ("assign", e, ("op", t[0], e, ("number", 1)))
        if t in ("&", "*", "-", "~", "!", "+"):
            return ("unary", t, self.unary())
        if t == "sizeof":
            if self.at("("):
                self.skip()
            else:
                self.unary()
            return ("other",)
        if t == "(" and self.at_type():
            end = self.pair[self.i - 1]
            self.i = end + 1
            if self.at("{"):
                self.skip()
                return ("other",)
            return ("cast", self.t[end - 1], self.unary())
        if t == "(" and self.at("{"):  # a statement as an expression
            if PLACE in self.t[self.i:self.pair[self.i]]:
                raise self.bad()
            self.skip()
            self.take(")")
            e = ("other",)
        elif t == "(":
            e = self.expression()
            self.take(")")
        elif is_name(t):
            e = ("name", t)
        elif re.fullmatch(r"(0[xX][0-9a-fA-F]+|\d+)[uUlL]*", t):
            digits = t.rstrip("uUlL")
            e = ("number", int(digits, 8 if digits[0] == "0" and digits.isdigit() else 0))
        elif t[0] in "'\"" or t[0].isdigit():
            while self.t[self.i][0] == '"':
                self.i += 1
            e = ("other",)
        else:
            self.i -= 1
            raise self.bad()
        while self.at("[", "(", ".", "->", "++", "--"):
            t = self.take()
            if t == "[":
                e = ("index", e, self.expression())
                self.take("]")
            elif t == "(":
                args = []
                while not self.at(")"):
                    args.append(self.assignment())
                    if not self.at(")"):
                        self.take(",")
                self.i += 1
                e = ("call", e, *args)
            elif t in ("++", "--"):
                e = ("after", e, ("op", t[0], e, ("number", 1)))
            else:
                e = ("field", e, self.take())
        return e

    # -- the body as a list of steps; a place in it to go to is a list that holds its number

    def steps(self) -> list:
        code: list = []
        labels: dict[str, list] = {}

        def add(s, out, again, cases) -> None:
            k = s[0]
            if k == "block":
                for x in s[1:]:
                    add(x, out, again, cases)
            elif k in ("set", "expression", "return", "asm"):
                code.append(s)
            elif k in ("goto", "break", "continue"):
                code.append(("go", labels.setdefault(s[1], []) if k == "goto" else out if k == "break" else again))
            elif k == "label":
                labels.setdefault(s[1], []).append(len(code))
            elif k == "case":
                cases.append((s[1], [len(code)]))
            elif k == "if":
                yes, no, end = [], [], []
                code.append(("if", s[1], yes, no))
                yes.append(len(code))
                add(s[2], out, again, cases)
                code.append(("go", end))
                no.append(len(code))
                add(s[3], out, again, cases)
                end.append(len(code))
            elif k == "switch":
                end, found = [], []
                code.append(("switch", s[1], found, end))
                add(s[2], end, again, found)
                code.append(("go", end))
                end.append(len(code))
            else:
                test, body, step, end = [], [], [], []
                first, c, after, inner = s[1:] if k == "for" else (None, s[2], None, s[1])
                if first:
                    code.append(("expression", first))
                code.append(("go", test if k == "for" else body))
                test.append(len(code))
                code.append(("if", c, body, end) if c else ("go", body))
                body.append(len(code))
                add(inner, end, step, cases)
                step.append(len(code))
                if after:
                    code.append(("expression", after))
                code.append(("go", test))
                end.append(len(code))

        add(self.body, None, None, None)
        code.append(("return", None))
        return code


# ---- the ways through a handler ------------------------------------------------------------------------------

ACTOR, FILE, PLACE, STACK = "pCurrentFieldScriptActor", "pCurrentFieldScriptFile", "mCC_scriptPC", "m78_stack"
DISPATCH = {"fieldScriptOpcodes", "fieldScriptOpcodes_EX"}

# What an expression gives: None when it is not known here, or
#   ("is", n)           a number
#   ("first", numbers)  a number for each of the 256 values of the instruction's first argument byte
#   ("byte", n)  ("high", n)  ("word", n)    the script's byte n from the instruction's start, the same << 8,
#                                            the two there
#   ("at", n, step)     the script's place: n from the instruction's start (and any multiple of step)
#   ("times", n, step)  n and any multiple of step
#   ("pointer", n)      to the script, n from the instruction's start
#   ("me",)  ("file",)  ("stack",)  ("back",)   the actor the script is of, the script, the actor's return places,
#                                               one of those
BYTE = ("first", tuple(range(256)))
ALL = (1 << 256) - 1
SIZES = {"u8": (0xFF, 0), "s8": (0xFF, 0x80), "char": (0xFF, 0), "u16": (0xFFFF, 0), "s16": (0xFFFF, 0x8000)}
NUMBERS = {"+": operator.add, "-": operator.sub, "*": operator.mul, "&": operator.and_, "|": operator.or_,
           "^": operator.xor, "<<": lambda a, b: a << (b & 31), ">>": lambda a, b: a >> (b & 31),
           "/": lambda a, b: int(a / b) if b else 0, "%": lambda a, b: a - b * int(a / b) if b else 0,
           "==": operator.eq, "!=": operator.ne, "<": operator.lt, ">": operator.gt, "<=": operator.le,
           ">=": operator.ge}


def signed(n: int) -> int:
    return ((n & 0xFFFFFFFF) ^ 0x80000000) - 0x80000000


class Way:
    """Where a way through a handler has come to: the script's place, whether the current actor is still the
    script's, the return places it kept, the first argument's values it is for (a bit each), the variables."""

    __slots__ = ("place", "me", "kept", "first", "vars")

    def __init__(self, place, me=True, kept=frozenset(), first=ALL, vars=None):
        self.place, self.me, self.kept, self.first, self.vars = place, me, kept, first, vars or {}

    def but(self, **changes) -> "Way":
        w = Way(self.place, self.me, self.kept, self.first, dict(self.vars))
        for k, v in changes.items():
            setattr(w, k, v)
        return w

    def key(self):
        return self.place, self.me, self.kept, self.first, frozenset(self.vars.items())


class Handlers:
    """The field module's C, as one build of it has it."""

    def __init__(self, tree: str, version: str, port: bool):
        base = ROOT / tree
        flags = [*FLAGS, f"-I{base.parent / 'include'}", f"-DVERSION_{version}", *(["-DPLATFORM_PC"] if port else [])]

        def read(path: Path) -> Unit:
            p = subprocess.run([CC, *flags, str(path)], cwd=ROOT, capture_output=True, text=True)
            if p.returncode:
                raise SystemExit(f"{path}: {p.stderr.strip()[-400:]}")
            return Unit(p.stdout)

        with ThreadPoolExecutor(int(os.environ.get("XG_YIELD_JOBS") or os.cpu_count() or 1)) as pool:
            self.units = {name: unit for unit in pool.map(read, sorted((base / "field").glob("*.c")))
                          for name in unit.functions}
        self.functions: dict[str, tuple[Function, list]] = {}
        # The functions a call is followed into: those that name the script's place, and those that call one.
        used = {}
        for name, unit in self.units.items():
            body = unit.pair[unit.functions[name] - 1] + 1
            used[name] = set(unit.tokens[body:unit.pair[body]])
        self.runners = {name for name, names in used.items() if names & DISPATCH}  # but these: see call()
        self.followed = {name for name, names in used.items() if PLACE in names}
        while True:
            more = {name for name, names in used.items() if name not in self.followed and names & self.followed}
            if not more:
                break
            self.followed |= more

    def ways(self, op: tuple, handler: str) -> dict:
        """{where the script goes on, a call's return place too: the first argument's values it is for}"""
        self.here = len(op)  # the first argument, from the instruction's start
        self.memo, self.running, self.count = {}, [], 0
        out: dict = {}
        for _, w in self.run(handler, [], Way(("at", len(op) - 1, 0))):
            for place in {w.place, *w.kept}:
                out[place] = out.get(place, 0) | w.first
        return out

    def function(self, name: str) -> tuple[Function, list]:
        if name not in self.functions:
            f = Function(self.units[name], name)
            self.functions[name] = f, f.steps()
        return self.functions[name]

    def run(self, name: str, args: list, way: Way) -> list:
        """[(what it returns, the way after it)] of a function called on a way."""
        if name in self.running:
            raise Unreadable(f"{name} calls itself")
        f, code = self.function(name)
        start = way.but(vars={p: v for p, v in zip(f.params, args) if v})
        if (name, start.key()) not in self.memo:
            self.running.append(name)
            caller, self.locals = getattr(self, "locals", None), f.locals
            out, seen, visits, todo = {}, set(), {}, [(0, start)]
            while todo:
                i, w = todo.pop()
                visits[i] = visits.get(i, 0) + 1
                if visits[i] > 64:  # a loop's count: any number from here on
                    w = w.but(vars={k: v for k, v in w.vars.items() if v[0] != "is"})
                if (i, w.key()) in seen:
                    continue
                seen.add((i, w.key()))
                self.count += 1
                if self.count > 200000:
                    raise Unreadable(f"{name}: too many ways")
                step = code[i]
                if step[0] == "return":
                    for v, x in self.value(step[1], w):
                        x = x.but(vars={})
                        out[v, x.key()] = v, x
                elif step[0] == "go":
                    todo.append((step[1][0], w))
                elif step[0] == "if":
                    todo += [(step[2 if t else 3][0], x) for t, x in self.test(step[1], w)]
                elif step[0] == "switch":
                    todo += self.switch(step, w)
                elif step[0] == "asm":  # what it writes is not known
                    todo.append((i + 1, w.but(vars={k: v for k, v in w.vars.items() if v[0] != "is"})))
                elif step[0] == "set":
                    todo += [(i + 1, self.put(("name", step[1]), v, x)) for v, x in self.value(step[2], w)]
                else:
                    todo += [(i + 1, x) for _, x in self.value(step[1], w)]
            self.running.pop()
            self.locals = caller
            self.memo[name, start.key()] = list(out.values())
        return [(v, x.but(vars=dict(way.vars))) for v, x in self.memo[name, start.key()]]

    def put(self, to, v, w: Way) -> Way:
        """The way after a store of v."""
        w = w.but()
        if to[0] == "name" and to[1] in self.locals:
            w.vars.pop(to[1], None)
            if v:
                w.vars[to[1]] = v
        elif to == ("name", ACTOR):
            w.me = v == ("me",)
        elif to[0] == "field" and to[2] == PLACE:
            if self.value(to[1], w)[0][0] == ("me",):
                w.place = v
        elif to[0] == "index" and self.value(to[1], w)[0][0] == ("stack",):
            w.kept |= {v}
        return w

    def value(self, e, w: Way) -> list:
        """[(value, the way after it)] of an expression."""
        k = e[0] if e else "other"
        if k == "number":
            return [(("is", e[1]), w)]
        if k == "name":
            return [(w.vars.get(e[1]) if e[1] in self.locals else (("me",) if w.me else None) if e[1] == ACTOR
                     else ("file",) if e[1] == FILE else None, w)]
        if k == "field":
            return [((x.place if e[2] == PLACE else ("stack",) if e[2] == STACK else None) if v == ("me",) else None, x)
                    for v, x in self.value(e[1], w)]
        if k == "index":
            return [(("back",) if a == ("stack",) else self.script(self.combine("+", a, i)), y)
                    for a, x in self.value(e[1], w) for i, y in self.value(e[2], x)]
        if k == "unary" and e[1] == "!" or k == "op" and e[1] in ("&&", "||"):
            return [(("is", int(t)), x) for t, x in self.test(e, w)]
        if k == "unary" and e[1] == "&":
            if e[2][0] == "field" and e[2][2] == PLACE:
                raise Unreadable(f"{self.running[-1]} takes the address of {PLACE}")
            if e[2][0] == "index":
                return [(self.combine("+", a, i), y) for a, x in self.value(e[2][1], w) for i, y in self.value(e[2][2], x)]
            return [(None, x) for _, x in self.value(e[2], w)]
        if k == "unary":
            zero = ("is", 0 if e[1] in "-+" else -1)
            return [(self.script(v) if e[1] == "*" else self.combine("^" if e[1] == "~" else e[1], zero, v), x)
                    for v, x in self.value(e[2], w)]
        if k == "op":
            return [(self.combine(e[1], a, b), y) for a, x in self.value(e[2], w) for b, y in self.value(e[3], x)]
        if k == "assign":
            return [(v, self.put(e[1], v, x)) for v, x in self.value(e[2], w)]
        if k == "after":
            return [(self.value(e[1], w)[0][0], self.put(e[1], v, x)) for v, x in self.value(e[2], w)]
        if k == "either":
            return [y for t, x in self.test(e[1], w) for y in self.value(e[2 if t else 3], x)]
        if k == "then":
            return [y for _, x in self.value(e[1], w) for y in self.value(e[2], x)]
        if k == "cast":
            return [(self.cast(e[1], v), x) for v, x in self.value(e[2], w)]
        if k == "call":
            return self.call(e, w)
        return [(None, w)]

    def call(self, e, w: Way) -> list:
        f = e[1]
        while f[0] in ("cast", "unary"):
            f = f[2]
        ways = [([], w)] if f[0] == "name" else [([], x) for _, x in self.value(f, w)]
        for a in e[2:]:
            ways = [([*args, v], y) for args, x in ways for v, y in self.value(a, x)]
        runs = f[1] in self.runners if f[0] == "name" else f[0] == "index" and f[1][1] in DISPATCH
        if f[0] == "name" and f[1] in self.followed and not runs:
            return [y for args, x in ways for y in self.run(f[1], args, x)]
        out = []
        for _, x in ways:
            x = x.but()
            if runs and x.me:  # another instruction's handler moves the current actor's place
                x.place = None
            for a in e[2:]:  # what is handed over by address can be anything after it
                if a[0] == "unary" and a[1] == "&":
                    while a[0] in ("unary", "field", "index"):
                        a = a[2] if a[0] == "unary" else a[1]
                    x.vars.pop(a[1] if a[0] == "name" else None, None)
            out.append((None, x))
        return out

    def script(self, at):
        """The script's byte a pointer is to."""
        if not at or at[0] != "pointer":
            return None
        return BYTE if at[1] == self.here else ("byte", at[1])

    def combine(self, op: str, a, b):
        """The value of a op b."""
        if not a or not b:
            known = a or b
            return ("times", 0, abs(known[1])) if op == "*" and known and known[0] == "is" else None
        kinds = {a[0], b[0]}
        if kinds == {"is"}:
            return ("is", signed(int(NUMBERS[op](a[1], b[1]))))
        if kinds <= {"is", "first"}:
            pairs = zip(*(v[1] if v[0] == "first" else [v[1]] * 256 for v in (a, b)))
            return ("first", tuple(signed(int(NUMBERS[op](x, y))) for x, y in pairs))
        if op in ("+", "|") and "high" in kinds:
            low, high = (b, a) if a[0] == "high" else (a, b)
            at = self.here if low == BYTE else low[1] if low[0] == "byte" else None
            return ("word", at) if at is not None and high[1] == at + 1 else None
        if op == "+" and (a[0] == "is" or b[0] in ("file", "at")):
            a, b = b, a
        if op == "+" and a[0] == "file":
            return ("pointer", b[1]) if b[0] == "at" and not b[2] else None
        if op == "+" and a[0] == "at" and b[0] == "file":
            return ("pointer", a[1]) if not a[2] else None
        if op == "+" and a[0] == "at" and b[0] == "times":
            return ("at", a[1] + b[1], b[2]) if not a[2] else None
        if op in ("+", "-") and b[0] == "is" and a[0] in ("at", "pointer", "times"):
            return (a[0], a[1] + (b[1] if op == "+" else -b[1]), *a[2:])
        return ("high", a[1]) if op == "<<" and a[0] == "byte" and b == ("is", 8) else None

    @staticmethod
    def cast(kind: str, v):
        if not v or kind not in SIZES:
            return v
        mask, sign = SIZES[kind]
        if v[0] in ("is", "first"):
            fit = [((n & mask) ^ sign) - sign for n in ([v[1]] if v[0] == "is" else v[1])]
            return ("is", fit[0]) if v[0] == "is" else ("first", tuple(fit))
        return v if mask == 0xFFFF or v[0] == "byte" else None

    def test(self, e, w: Way) -> list:
        """[(true or false, the way on which it is)] of a condition."""
        if e[0] == "unary" and e[1] == "!":
            return [(not t, x) for t, x in self.test(e[2], w)]
        if e[0] == "op" and e[1] in ("&&", "||"):
            ways, done = self.test(e[2], w), e[1] == "||"
            return [(t, x) for t, x in ways if t == done] + [y for t, x in ways if t != done for y in self.test(e[3], x)]
        return [y for v, x in self.value(e, w) for y in self.split(v, x)]

    @staticmethod
    def split(v, w: Way) -> list:
        if v and v[0] == "is":
            return [(bool(v[1]), w)]
        if v and v[0] == "first":
            yes = sum(1 << i for i, n in enumerate(v[1]) if n)
            return [(t, w.but(first=w.first & mask)) for t, mask in ((True, yes), (False, ALL & ~yes)) if w.first & mask]
        return [(True, w), (False, w)]

    def switch(self, step, w: Way) -> list:
        _, e, cases, end = step
        out = []
        for v, x in self.value(e, w):
            rest = [x]
            for c, to in cases:
                if c is not None:
                    ways = [y for z in rest for y in self.split(self.combine("==", v, self.value(c, z)[0][0]), z)]
                    out += [(to[0], y) for t, y in ways if t]
                    rest = [y for t, y in ways if not t]
            out += [(next((to for c, to in cases if c is None), end)[0], y) for y in rest]
        return out


# ---- the reader against them ---------------------------------------------------------------------------------

class Script(ctypes.Structure):
    """gallery.h XgFieldScript"""
    _fields_ = [("code", ctypes.c_char_p), ("codeSize", ctypes.c_int), ("actors", ctypes.c_int),
                ("routines", ctypes.c_char_p)]


def build_reader(folder: Path):
    out = folder / "reader.so"
    subprocess.run([CC, "-O1", "-w", "-shared", "-fPIC", *(f"-I{ROOT / 'port' / d}" for d in ("src/extras", "src")),
                    "-o", str(out), str(READER)], check=True)
    lib = ctypes.CDLL(str(out))
    lib.xgFieldOpLength.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
    lib.xgFieldScriptWalk.argtypes = [ctypes.POINTER(Script)]
    lib.xgFieldScriptWalk.restype = ctypes.c_void_p
    return lib


def dispatch() -> dict[tuple, str]:
    """{(0x52,): its handler}, the extended ones as (0xFE, 0x77)."""
    text = TABLES.read_text()
    out = {}
    for table, prefix in (("fieldScriptOpcodes", ()), ("fieldScriptOpcodes_EX", (0xFE,))):
        size, entries = re.search(rf"\b{table}\[(\d+)\] = \{{(.*?)\}};", text, re.S).groups()
        handlers = re.findall(r"\(void\*\)(\w+),", entries)
        if len(handlers) != int(size):
            raise SystemExit(f"{TABLES}: {len(handlers)} of {table}'s {size} handlers")
        out |= {(*prefix, i): handler for i, handler in enumerate(handlers)}
    return out


def listed(mask: int) -> str:
    """The first argument's values a way is for: "" for all, else " (first argument 02-0F, 7F)"."""
    if mask == ALL:
        return ""
    runs: list[list[int]] = []
    for v in (v for v in range(256) if mask >> v & 1):
        if runs and runs[-1][-1] == v - 1:
            runs[-1].append(v)
        else:
            runs.append([v])
    return f" (first argument {', '.join(f'{r[0]:02X}' + (f'-{r[-1]:02X}' if len(r) > 1 else '') for r in runs)})"


def show(place) -> str:
    if place is None:
        return "to a place not known"
    if place[0] == "at":
        return f"{place[1]:+d}" + (f" and a multiple of {place[2]}" if place[2] else "")
    return f"to the address at +{place[1]}" if place[0] == "word" else "to the place a call kept"


def compare(lib, op: tuple, ways: dict, empty: bool) -> list[str]:
    """What the reader says otherwise than an instruction's handler."""
    start, wrong = len(op) - 1, {}  # an extended handler starts at the byte after 0xFE
    jump = lib.xgFieldJumpOffset(op[-1], start)
    ends = not start and lib.xgFieldEndsFlow(op[0]) != 0
    chosen = any(mask != ALL for mask in ways.values())
    second = False
    for v in range(256):
        places = [p for p, mask in ways.items() if mask >> v & 1]
        length = lib.xgFieldOpLength(bytes([*op, v]) + bytes(61), 64, 0)
        on = {p[1] for p in places if p and p[0] == "at" and p[1] > start}
        to = {p[1] for p in places if p and p[0] == "word"}
        if len(on) > 1 and SECOND_WAY.get(op) in on:
            on.discard(SECOND_WAY[op])
            second = True
        # An instruction the script stays at ends with the address it holds, if any. One whose handler does
        # nothing, with this argument or at all, is none.
        size = on or ({max(to) + 2} if to else {0} if empty or chosen else {start + 1})
        said = []
        # 0xA6 goes into the table of jumps after it, 3 bytes each.
        if any(p is None or p[0] == "at" and (p[1] < 0 or p[2] and (op, p[2]) != ((0xA6,), 3)) for p in places):
            said.append("the handler goes " + ", ".join(map(show, places)))
        if size != {length}:
            said.append(f"the handler's lengths: {', '.join(map(str, sorted(size)))}; the reader's: {length}")
        if not start and ends != (not on and length > 0):
            said.append(f"the script {'goes' if on else 'does not go'} on after it; the reader {'stops' if ends else 'goes on'}")
        if (to or {0}) != {jump}:
            said.append(f"the handler jumps to the addresses at {sorted(to)}; the reader to the one at {jump}")
        for text in said:
            wrong[text] = wrong.get(text, 0) | 1 << v
    if op in SECOND_WAY and not second:
        wrong[f"no way of {SECOND_WAY[op]} bytes any more (SECOND_WAY)"] = ALL
    return [text + listed(mask) for text, mask in wrong.items()]


def scripts(image: Path):
    """(field, code, actors, routine table) of every field on a disc: section 5 of its archive."""
    with Disc(image) as disc:
        for field in itertools.count():
            try:
                lba, size = disc.entry(4, 0xB8 + 2 * field)
            except ValueError:
                return
            if size <= 0:
                return
            if size < 0x190:  # a placeholder
                continue
            data = disc.read(lba, size)
            whole, = struct.unpack_from("<I", data, 0x10C + 4 * 5)
            offsets = struct.unpack_from("<9I", data, 0x130)
            end = min([o for o in offsets if o > offsets[5]] + [size])
            script = lzss_decompress(data[offsets[5]:end + 16])
            actors, = struct.unpack_from("<I", script, 0x80)
            code = 0x84 + 64 * actors
            yield field, script[code:whole], actors, script[0x84:code]


def read_disc(lib, image: Path) -> tuple[str, list[str]]:
    """What a disc's scripts hold, and where the reader does not go from one instruction to the next."""
    jumps = [[lib.xgFieldJumpOffset(op, ext) for op in range(256)] for ext in (0, 1)]
    ends = [lib.xgFieldEndsFlow(op) != 0 for op in range(256)]
    free = ctypes.CDLL(None).free
    free.argtypes = [ctypes.c_void_p]
    count, wrong = [0] * 4, []
    for field, code, actors, routines in scripts(image):
        found = lib.xgFieldScriptWalk(ctypes.byref(Script(code, len(code), actors, routines)))
        marks = ctypes.string_at(found, len(code)) + bytes(1)
        free(found)
        starts = set(struct.unpack(f"<{32 * actors}H", routines))
        if code[0] == 0xFF:  # the arrival table, which the routines an actor does not have point at
            starts.discard(0)

        def missing(pc: int) -> bool:
            return not marks[min(pc, len(code))] and (field, pc) not in CUT_SHORT

        bad = [f"no instruction where a routine starts, {pc:04X}" for pc in starts if missing(pc)]
        places = [pc for pc, length in enumerate(marks) if length]
        for pc, following in zip(places, [*places[1:], len(code)]):
            extended, end = code[pc] == 0xFE, pc + marks[pc]
            if end > following:
                bad.append(f"{following:04X} is inside the instruction at {pc:04X}")
            if (extended or not ends[code[pc]]) and missing(end):
                bad.append(f"no instruction after the one at {pc:04X}")
            at = jumps[extended][code[pc + extended]]
            if at:
                count[3] += 1
                to = code[pc + at] | code[pc + at + 1] << 8
                if missing(to):
                    bad.append(f"no instruction where the one at {pc:04X} jumps to, {to:04X}")
        count = [count[0] + 1, count[1] + len(places), count[2] + len(starts), count[3]]
        wrong += [f"field {field}: {text}" for text in bad]
    return "{} scripts, {} instructions, {} routines, {} jumps and calls".format(*count), wrong


def main() -> int:
    wanted = [a.upper() for a in sys.argv[1:]]
    ops = {op: handler for op, handler in dispatch().items() if op != (0xFE,)}
    if wanted:
        ops = {op: handler for op, handler in ops.items() if bytes(op).hex().upper() in wanted}
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        lib = build_reader(Path(folder))
        for tree, version, port in BUILDS:
            handlers = Handlers(tree, version, port)
            build = f"{tree}, {version}, {'the port' if port else 'the original'}"
            here = {op: handler for op, handler in ops.items() if (op, version) != (US_ONLY, "JP")}
            wrong = 0
            for op, handler in here.items():
                name = f"{bytes(op).hex(' ').upper()} {handler}"
                try:
                    if handler not in handlers.units:
                        raise Unreadable("it is not in this C")
                    ways = handlers.ways(op, handler)
                    said = compare(lib, op, ways, handlers.function(handler)[0].body == ("block",))
                    if wanted:
                        print(f"{build}: {name}: " + "; ".join(show(p) + listed(mask) for p, mask in ways.items()))
                except Unreadable as e:
                    said = [f"cannot be followed: {e}"]
                wrong += bool(said)
                for text in said:
                    print(f"FAIL: {build}: {name}: {text}")
            print(f"{build}: {len(here)} handlers, {wrong} the reader disagrees with")
            failures += wrong
        images = [disc_image(region, n, ".bin") for region in ("us", "jp") for n in (1, 2)]
        for image in [] if wanted else images:
            if not image.exists():
                print(f"{image.stem}: not in bin/, its scripts are not read")
                continue
            text, bad = read_disc(lib, image)
            for x in bad:
                print(f"FAIL: {image.stem}: {x}")
            print(f"{image.stem}: {text}, {len(bad)} wrong")
            failures += len(bad)
    print("field script lengths: " + (f"{failures} wrong" if failures else "the reader goes as the handlers do"))
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
