"""Exercise arm64 Mach-O parsing and source anchoring with synthetic object bytes."""
import struct
import unittest

from pc_macho import Object


SECTION_OFFSET = 32 + 72 + 80
SECTION_DATA = b"data"


def object_bytes(*, sizeofcmds=152, cmdsize=152, section_size=len(SECTION_DATA),
                 section_offset=None, flags=0, payload=SECTION_DATA,
                 relocation_count=0, relocations=b"", extra_commands=(),
                 section_name=b"__data", segment_name=b"__DATA", address=0):
    commands = b"".join(extra_commands)
    payload_offset = SECTION_OFFSET + len(commands)
    if section_offset is None:
        section_offset = payload_offset
    header = struct.pack("<8I", 0xfeedfacf, 0x100000c, 0, 1, 1 + len(extra_commands),
                         sizeofcmds + len(commands), 0, 0)
    segment = struct.pack("<II16s4Q4I", 0x19, cmdsize, b"", address, section_size,
                          payload_offset, len(payload), 0, 0, 1, 0)
    relocation_offset = payload_offset + len(payload) if relocation_count else 0
    section = struct.pack("<16s16sQQ8I", section_name, segment_name, address, section_size,
                          section_offset, 0, relocation_offset, relocation_count, flags, 0, 0, 0)
    return header + segment + section + commands + payload + relocations


def executable_bytes(*, strx=1, strsize=8):
    commands_size = 72 + 80 + 24
    section_offset = 32 + commands_size
    symoff = section_offset + len(SECTION_DATA)
    stroff = symoff + 16
    header = struct.pack("<8I", 0xfeedfacf, 0x100000c, 0, 2, 2, commands_size, 0, 0)
    segment = struct.pack("<II16s4Q4I", 0x19, 72 + 80, b"__DATA", 0x1000, len(SECTION_DATA),
                          section_offset, len(SECTION_DATA), 3, 3, 1, 0)
    section = struct.pack("<16s16sQQ8I", b"__data", b"__DATA", 0x1000, len(SECTION_DATA),
                          section_offset, 0, 0, 0, 0, 0, 0, 0)
    symtab = struct.pack("<6I", 2, 24, symoff, 1, stroff, strsize)
    symbol = struct.pack("<IBBHQ", strx, 0x0f, 1, 0, 0x1000)
    return header + segment + section + symtab + SECTION_DATA + symbol + b"\0_alias\0"


class MachOBoundsTests(unittest.TestCase):
    def test_valid_object(self):
        section, = Object(object_bytes()).sections
        self.assertEqual((section.segment, section.name, section.size, section.offset),
                         ("__DATA", "__data", len(SECTION_DATA), SECTION_OFFSET))

    def test_truncated_header(self):
        with self.assertRaisesRegex(ValueError, "truncated Mach-O header"):
            Object(object_bytes()[:31])

    def test_command_region_extends_beyond_file(self):
        with self.assertRaisesRegex(ValueError, "load commands extend beyond the file"):
            Object(object_bytes(sizeofcmds=157))

    def test_command_header_extends_beyond_sizeofcmds(self):
        with self.assertRaisesRegex(ValueError, "invalid Mach-O load command header"):
            Object(object_bytes(sizeofcmds=7))

    def test_command_body_extends_beyond_sizeofcmds(self):
        with self.assertRaisesRegex(ValueError, "invalid Mach-O load command$"):
            Object(object_bytes(sizeofcmds=151))

    def test_segment_header_extends_beyond_cmdsize(self):
        with self.assertRaisesRegex(ValueError, "invalid Mach-O LC_SEGMENT_64 size"):
            Object(object_bytes(cmdsize=71))

    def test_section_extends_beyond_cmdsize(self):
        with self.assertRaisesRegex(ValueError, "sections extend beyond LC_SEGMENT_64"):
            Object(object_bytes(cmdsize=151))

    def test_truncated_data_section(self):
        obj = Object(object_bytes(section_size=8))
        with self.assertRaisesRegex(ValueError, "__DATA,__data"):
            obj.data_sections()

    def test_complete_data_section(self):
        obj = Object(object_bytes())
        self.assertEqual(obj.data_sections(), [("__DATA,__data", len(SECTION_DATA), SECTION_OFFSET)])

    def test_zero_fill_section_has_no_payload(self):
        obj = Object(object_bytes(section_size=256, section_offset=0, flags=1, payload=b""))
        self.assertEqual(obj.data_sections(), [])


class MachORelocationTests(unittest.TestCase):
    def test_truncated_relocation_table(self):
        record = struct.pack("<iI", 2, 1 << 25)
        obj = Object(object_bytes(relocation_count=2, relocations=record))
        with self.assertRaisesRegex(ValueError, "relocation table for __DATA,__data extends beyond the file"):
            obj.relocated("__DATA,__data")

    def test_complete_two_byte_relocation(self):
        record = struct.pack("<iI", 2, 1 << 25)
        obj = Object(object_bytes(relocation_count=1, relocations=record))
        self.assertEqual(obj.relocated("__DATA,__data"), {2, 3})


class MachOSymbolTests(unittest.TestCase):
    def test_valid_executable_symbol(self):
        obj = Object(executable_bytes(), executable=True)
        self.assertEqual(obj.symbols(), {"_alias": (1, 0x1000)})

    def test_symbol_string_index_outside_table(self):
        obj = Object(executable_bytes(strx=1, strsize=1), executable=True)
        with self.assertRaisesRegex(ValueError, "symbol 0 string index 1 is outside the string table"):
            obj.symbols()

    def test_symbol_name_terminator_outside_table(self):
        obj = Object(executable_bytes(strsize=7), executable=True)
        with self.assertRaisesRegex(ValueError, "symbol 0 name has no NUL terminator in the string table"):
            obj.symbols()

    def test_string_table_extends_beyond_file(self):
        obj = Object(executable_bytes(strsize=9), executable=True)
        with self.assertRaisesRegex(ValueError, "string table extends beyond the file"):
            obj.symbols()


class MachOMarkSourcesTests(unittest.TestCase):
    anchors = {"__DATA_CONST,__const": "source_anchor"}
    address = 0x40
    addend = struct.pack("<Q", 0x1234)
    relocation_flags = (1 << 27) | (3 << 25)  # External, eight-byte ARM64_RELOC_UNSIGNED.

    def source_object(self, *, undefined_index=2):
        relocation = struct.pack("<iI", 0, self.relocation_flags | 2)
        indirect = struct.pack("<I", 2)
        names = b"\0_local\0_defined\0_missing\0"
        symbols = b"".join(
            struct.pack("<IBBHQ", names.index(name), kind, section, 0, value)
            for name, kind, section, value in (
                (b"_local", 0x0e, 1, self.address),
                (b"_defined", 0x0f, 1, self.address + 4),
                (b"_missing", 0x01, 0, 0),
            )
        )
        indirect_offset = SECTION_OFFSET + 24 + 80 + len(self.addend) + len(relocation)
        symoff = indirect_offset + len(indirect)
        symtab = struct.pack("<6I", 2, 24, symoff, 3, symoff + len(symbols), len(names))
        dysymtab = struct.pack("<20I", 11, 80, 0, 1, 1, 1, undefined_index, 1,
                               0, 0, 0, 0, 0, 0, indirect_offset, 1, 0, 0, 0, 0)
        return Object(object_bytes(
            section_size=len(self.addend), payload=self.addend,
            section_name=b"__const", segment_name=b"__DATA_CONST", address=self.address,
            flags=0x0b,  # S_COALESCED
            relocation_count=1, relocations=relocation, extra_commands=(symtab, dysymtab),
        ) + indirect + symbols + names)

    def test_anchor_shifts_undefined_symbol_and_its_references(self):
        obj = self.source_object()
        original, = obj.sections
        obj.mark_sources(self.anchors)
        result = Object(bytes(obj.data))

        self.assertEqual(result.symbols(), {
            "_local": (1, self.address),
            "_defined": (1, self.address + 4),
            "_source_anchor": (1, self.address),
            "_missing": None,
        })
        symoff, count, stroff, _ = struct.unpack_from("<4I", result.data, result.symtab)
        self.assertEqual(count, 4)
        self.assertEqual(struct.unpack_from("<6I", result.data, result.dysymtab),
                         (0, 1, 1, 2, 3, 1))
        for index, name, kind, section, value in (
            (2, b"_source_anchor\0", 0x0f, 1, self.address),
            (3, b"_missing\0", 0x01, 0, 0),
        ):
            strx, *fields = struct.unpack_from("<IBBHQ", result.data, symoff + index * 16)
            self.assertEqual(tuple(fields), (kind, section, 0, value))
            self.assertEqual(result.data[stroff + strx:stroff + strx + len(name)], name)

        anchored, = result.sections
        self.assertEqual((anchored.key, anchored.flags), ("__DATA,__data", 0))
        self.assertEqual((anchored.offset, anchored.size), (original.offset, original.size))
        self.assertEqual(result.data[anchored.offset:anchored.offset + anchored.size], self.addend)
        self.assertEqual(anchored.count, 1)
        self.assertEqual(struct.unpack_from("<iI", result.data, anchored.relocations),
                         (0, self.relocation_flags | 3))
        indirect, count = struct.unpack_from("<2I", result.data, result.dysymtab + 48)
        self.assertEqual(count, 1)
        self.assertEqual(struct.unpack_from("<I", result.data, indirect), (3,))

    def test_rejects_unsupported_symbol_ordering(self):
        obj = self.source_object(undefined_index=1)
        with self.assertRaisesRegex(ValueError, "unsupported Mach-O symbol ordering"):
            obj.mark_sources(self.anchors)


if __name__ == "__main__":
    unittest.main()
