#!/usr/bin/env python3
"""The compiled shaders of a program that keeps them once (port/CMakeLists.txt XG_SHARED_DATA), packed: about a
twentieth of their size. The program carries the pack and unpacks it at its start (port/src/gpu/spv_pack.c), but
for one that keeps them as they are (XG_PACK_SHADERS off), which needs the first command alone.

    tools/spv_pack.py words LIST_H OUT_H    every shader's words as one struct, for the code that uses them
    tools/spv_pack.py pack LIST_H OUT_INC   the same words packed, as C words (port/src/shared/spv_shared.c)
    tools/spv_pack.py list FILE...          the shaders in a finished program or library: name, bytes, SHA-256

LIST_H is the build's xg_spv_list.h (port/src/gpu/gpu.cmake): the shaders' names, in the order they are kept in.
Beside it lies each one's <name>.spv.inc, the SPIR-V as glslc wrote it. An output is written only when it changes.

How they are packed. The shaders are mostly variants of a few sources: the same instructions, but every id after
the first difference is another number, so a packer finds little that repeats. So each instruction's ids are
written first as their distance from the result before them (relative), which is the same in every variant, and
then all shaders together are packed with LZMA. The pack, in 32-bit words, little endian:

    2    "XGSPVPK1"
    1    how many shaders
    1    their words together
    4    the check sums of those words (sums, below), two 64-bit numbers, low half first
    1    the bytes of the names
    1    the bytes of the LZMA data
    2    LZMA's five property bytes, then zeros
    128  the shape of each instruction (SHAPES, below), two bytes for each of the opcodes 0 to 255
    n    each shader's words
    ...  the names, each ended by a zero byte, padded to a word
    ...  the LZMA data, padded to a word: the shaders one after the other, relative
"""

import array
import hashlib
from itertools import accumulate
from pathlib import Path
import re
import struct
import sys

try:
    import lzma
except ImportError:  # a Python that was built without liblzma
    lzma = None

MAGIC = b"XGSPVPK1"
HEADER_WORDS = 5  # a SPIR-V module's own header: magic, version, generator, bound, schema
SPIRV_MAGIC = 0x07230203
OP_FUNCTION = 54
ALL = 255  # as many ids as the instruction has words left
MASK = 0xFFFFFFFF
SIGN = 0x80000000


def shapes() -> dict[int, tuple[int, int, int, int]]:
    """What an instruction's words are, by its opcode (the SPIR-V specification, "Instructions"): whether it has
    a result type, whether it has a result, how many words stay as they are after them, and how many ids follow.
    Words after those, and every word of an instruction that is not here, stay as they are. A wrong entry costs
    size, never a word: the unpacking undoes exactly what the packing did."""
    table = {}

    def say(opcodes, kind, result, plain, ids):
        for opcode in opcodes:
            table[opcode] = (kind, result, plain, ids)

    say([12], 1, 1, 2, ALL)                                         # OpExtInst: set, number, operands
    say([21, 22, 23, 24, 25, 28, 29, 32], 0, 1, 0, 0)               # types with numbers or a few ids
    say([19, 20, 26, 27, 30, 33], 0, 1, 0, 0)                       # void, bool, sampler, struct, function
    say([41, 42, 43, 48, 49, 50, 54, 55, 59], 1, 1, 0, 0)           # constants, function, parameter, variable
    say([44, 51], 1, 1, 0, ALL)                                     # OpConstantComposite, OpSpecConstantComposite
    say([57, 65, 66, 80, 245], 1, 1, 0, ALL)                        # call, access chains, construct, phi
    say([61, 68, 81, 83, 84, 100, 104, 106, 107], 1, 1, 0, 1)       # load, length, extract, copy, transpose, image
    say([77, 79, 82, 86, 87, 88, 95, 98, 103, 105], 1, 1, 0, 2)     # vectors of two, samples, fetch, read
    say([60, 78, 89, 90, 96, 97], 1, 1, 0, 3)                       # texel pointer, insert, compare, gather
    say([62, 246], 0, 0, 0, 2)                                      # OpStore, OpLoopMerge
    say([99, 224, 250], 0, 0, 0, 3)                                 # OpImageWrite, OpControlBarrier, OpBranchConditional
    say([225], 0, 0, 0, 2)                                          # OpMemoryBarrier
    say([247, 249, 254], 0, 0, 0, 1)                                # OpSelectionMerge, OpBranch, OpReturnValue
    say([251], 0, 0, 0, 2)                                          # OpSwitch: what is chosen by, the default
    say([248], 0, 1, 0, 0)                                          # OpLabel
    say(range(109, 125), 1, 1, 0, ALL)                              # conversions
    say(range(126, 153), 1, 1, 0, ALL)                              # arithmetic
    say(range(154, 192), 1, 1, 0, ALL)                              # relations and logic
    say(range(194, 206), 1, 1, 0, ALL)                              # bits
    say(range(207, 216), 1, 1, 0, ALL)                              # derivatives
    say([227, *range(229, 243)], 1, 1, 0, ALL)                      # atomics with a result
    say([228], 0, 0, 0, ALL)                                        # OpAtomicStore
    return table


SHAPES = shapes()


def relative(words: array.array) -> array.array:
    """A shader's words with the ids that SHAPES names written relative: a result as its distance from the one
    after the result before it, an operand made in a function as twice its distance back from the last result,
    any other (types, constants, variables: the same in many places) as twice itself and one."""
    if len(words) < HEADER_WORDS or words[0] != SPIRV_MAGIC:
        raise ValueError("not SPIR-V")
    out = array.array("I", words)
    everywhere = bytearray(words[3] + 1)  # the results made outside functions
    outside = True
    last = 0
    at, end = HEADER_WORDS, len(words)
    while at < end:
        opcode, size = words[at] & 0xFFFF, words[at] >> 16
        if size == 0 or at + size > end:
            raise ValueError(f"instruction {opcode} at word {at} has {size} words")
        if opcode == OP_FUNCTION:
            outside = False
        shape = SHAPES.get(opcode)
        if shape is not None:
            kind, result, plain, ids = shape
            i, stop = at + 1 + kind, at + size
            if i + result + plain > stop:
                raise ValueError(f"instruction {opcode} at word {at} is short")
            if result:
                made = words[i]
                out[i] = (made - last - 1) & MASK
                last = made
                if outside and made < len(everywhere):
                    everywhere[made] = 1
                i += 1
            i += plain
            if ids != ALL:
                stop = min(stop, i + ids)
            while i < stop:
                named = words[i]
                if named < len(everywhere) and everywhere[named]:
                    out[i] = (2 * named + 1) & MASK
                else:
                    out[i] = (2 * (last - named)) & MASK
                i += 1
        at += size
    return out


def restore(words: array.array) -> array.array:
    """What relative made of a shader, back: the same steps as port/src/gpu/spv_pack.c."""
    out = array.array("I", words)
    last = 0
    at, end = HEADER_WORDS, len(words)
    while at < end:
        opcode, size = words[at] & 0xFFFF, words[at] >> 16
        if size == 0 or at + size > end:
            raise ValueError("a damaged pack")
        shape = SHAPES.get(opcode)
        if shape is not None:
            kind, result, plain, ids = shape
            i, stop = at + 1 + kind, at + size
            if i + result + plain > stop:
                raise ValueError("a damaged pack")
            if result:
                last = out[i] = (words[i] + last + 1) & MASK
                i += 1
            i += plain
            if ids != ALL:
                stop = min(stop, i + ids)
            while i < stop:
                word = words[i]
                out[i] = word >> 1 if word & 1 else (last - (word >> 1 | word & SIGN)) & MASK
                i += 1
        at += size
    return out


def sums(words: array.array) -> tuple[int, int]:
    """The check sums: the words' sum, and the sum of that sum after each word, both modulo 2 to the 64th."""
    top = (1 << 64) - 1
    return sum(words) & top, sum(accumulate(words)) & top


def filters(props: bytes | None = None) -> list[dict]:
    if props is None:
        return [{"id": lzma.FILTER_LZMA1, "preset": 9 | lzma.PRESET_EXTREME, "dict_size": 1 << 25,
                 "lc": 1, "lp": 2, "pb": 2}]
    mode, size = struct.unpack("<BI", props)
    return [{"id": lzma.FILTER_LZMA1, "dict_size": size, "lc": mode % 9, "lp": mode // 9 % 5, "pb": mode // 45}]


def pad(data: bytes) -> bytes:
    return data + bytes(-len(data) % 4)


def words_of(data: bytes) -> array.array:
    words = array.array("I")
    words.frombytes(data)
    if sys.byteorder == "big":
        words.byteswap()
    return words


def bytes_of(words: array.array) -> bytes:
    if sys.byteorder == "big":
        words = array.array("I", words)
        words.byteswap()
    return words.tobytes()


def pack(shaders: list[tuple[str, array.array]]) -> bytes:
    together = array.array("I")
    changed = array.array("I")
    for name, words in shaders:
        together.extend(words)
        try:
            made = relative(words)
        except ValueError as error:
            raise ValueError(f"{name}: {error}") from error
        changed.extend(made)
    chosen = filters()
    data = lzma.compress(bytes_of(changed), format=lzma.FORMAT_RAW, filters=chosen)
    mode = chosen[0]
    props = struct.pack("<BI", (mode["pb"] * 5 + mode["lp"]) * 9 + mode["lc"], mode["dict_size"])
    table = bytearray(512)
    for opcode, (kind, result, plain, ids) in SHAPES.items():
        table[2 * opcode] = kind | result << 1 | plain << 2
        table[2 * opcode + 1] = ids
    names = b"".join(name.encode("ascii") + b"\0" for name, _ in shaders)
    return b"".join((MAGIC, struct.pack("<II", len(shaders), len(together)), struct.pack("<QQ", *sums(together)),
                     struct.pack("<II", len(names), len(data)), pad(props), bytes(table),
                     struct.pack(f"<{len(shaders)}I", *(len(words) for _, words in shaders)), pad(names), pad(data)))


def unpack(data: bytes) -> list[tuple[str, array.array]]:
    """The shaders of a pack at the start of data, checked as the program checks them."""
    at = len(MAGIC) + 32
    if len(data) < at + 520:
        raise ValueError("cut short")
    count, total, low, high, name_bytes, packed = struct.unpack_from("<IIQQII", data, len(MAGIC))
    if at + 520 + 4 * count + ((name_bytes + 3) & ~3) + ((packed + 3) & ~3) > len(data):
        raise ValueError("cut short")
    props, table = data[at:at + 5], data[at + 8:at + 520]
    at += 520
    sizes = struct.unpack_from(f"<{count}I", data, at)
    at += 4 * count
    names = data[at:at + name_bytes].decode("ascii").split("\0")[:-1]
    at += name_bytes + -name_bytes % 4
    wanted = bytearray(512)
    for opcode, (kind, result, plain, ids) in SHAPES.items():
        wanted[2 * opcode:2 * opcode + 2] = bytes((kind | result << 1 | plain << 2, ids))
    if table != wanted:
        raise ValueError("a pack of another version of this tool")
    if len(names) != count or sum(sizes) != total:
        raise ValueError("a damaged pack")
    words = words_of(lzma.decompress(data[at:at + packed], format=lzma.FORMAT_RAW, filters=filters(props)))
    shaders, first = [], 0
    for name, size in zip(names, sizes):
        shaders.append((name, restore(words[first:first + size])))
        first += size
    together = array.array("I")
    for _, one in shaders:
        together.extend(one)
    if len(words) != total or sums(together) != (low, high):
        raise ValueError("a damaged pack")
    return shaders


def read(listing: Path) -> list[tuple[str, str, array.array]]:
    """The build's shaders: each one's name in C, its own name, its words."""
    text = listing.read_text(encoding="ascii")
    found = re.findall(r'X\((\w+), "([^"]+)"\)', text)
    if not found:
        raise ValueError(f"{listing} names no shader")
    shaders = []
    for ident, name in found:
        inc = (listing.parent / f"{name}.spv.inc").read_text(encoding="ascii")
        digits = re.sub(r"0x|[\s,{}]", "", inc)
        if len(digits) != 8 * inc.count("0x"):
            raise ValueError(f"{name}.spv.inc is not a list of 32-bit words")
        words = array.array("I")
        words.frombytes(bytes.fromhex(digits))
        if sys.byteorder == "little":
            words.byteswap()
        shaders.append((ident, name, words))
    return shaders


def header(shaders: list[tuple[str, str, array.array]]) -> str:
    together = array.array("I")
    for _, _, words in shaders:
        together.extend(words)
    low, high = sums(together)
    members = "".join(f"    uint32_t {ident}[{len(words)}];\n" for ident, _, words in shaders)
    return ("/* Every shader's words, as the program unpacks them (tools/spv_pack.py words; generated). */\n"
            "#ifndef XG_SPV_WORDS_H\n#define XG_SPV_WORDS_H\n#include <stdint.h>\n\n"
            f"typedef struct {{\n{members}}} XgSpvWords;\n\n"
            "/* (their check sums: a pack of other shaders is refused) */\n"
            f"#define XG_SPV_SUMS {{UINT64_C(0x{low:016x}), UINT64_C(0x{high:016x})}}\n\n"
            "#ifdef XG_PACK_SHADERS\n"
            "extern XgSpvWords xgSpvWords;\nextern const uint32_t xgSpvPack[], xgSpvPackWords;\n"
            "#else /* as they are, under another name: code built the one way does not link with shaders kept the other */\n"
            "#define xgSpvWords xgSpvWordsPlain\nextern const XgSpvWords xgSpvWords;\n#endif\n#endif\n")


def write(out: Path, text: str) -> None:
    if not out.exists() or out.read_text(encoding="ascii") != text:
        out.write_text(text, encoding="ascii")


def main() -> int:
    errors = (OSError, ValueError) if lzma is None else (OSError, ValueError, lzma.LZMAError)
    try:
        return run(*sys.argv[1:])
    except errors as error:
        print(f"spv_pack: {error}", file=sys.stderr)
        return 1


def run(command: str = "", *args: str) -> int:
    if command == "words" and len(args) == 2:
        write(Path(args[1]), header(read(Path(args[0]))))
        return 0
    if command in ("pack", "list") and lzma is None:
        raise ValueError("this Python has no lzma module (it was built without liblzma): use one that has it")
    if command == "pack" and len(args) == 2:
        shaders = [(name, words) for _, name, words in read(Path(args[0]))]
        data = pack(shaders)
        try:
            same = unpack(data) == shaders
        except ValueError:
            same = False
        if not same:
            raise ValueError("the pack does not unpack to the shaders it was made from")
        words = words_of(data)
        lines = ("".join(f"0x{word:08x}," for word in words[at:at + 8]) for at in range(0, len(words), 8))
        write(Path(args[1]), "\n".join(lines) + "\n")
        bytes_before = 4 * sum(len(words) for _, words in shaders)
        print(f"spv_pack: {len(shaders)} shaders, {bytes_before} bytes, packed in {len(data)}")
        return 0
    if command == "list" and args:
        for name in args:
            data = Path(name).read_bytes()
            at = data.find(MAGIC)
            if at < 0:
                print(f"spv_pack: no packed shaders in {name}", file=sys.stderr)
                return 1
            while at >= 0:
                for shader, words in unpack(data[at:]):
                    blob = bytes_of(words)
                    print(f"{shader}\t{len(blob)}\t{hashlib.sha256(blob).hexdigest()}")
                at = data.find(MAGIC, at + len(MAGIC))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
