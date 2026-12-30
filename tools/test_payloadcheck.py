#!/usr/bin/env python3
"""Payload gate regressions on synthetic COFF/ELF files, not retail assets."""
from contextlib import redirect_stderr, redirect_stdout
import hashlib
import io
import json
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import payloadcheck as P
import payload_elf as ELF
import payload_pe as PE

PAYLOAD = bytes((i * 73 + 19) % 251 + 1 for i in range(80))
ROOT = Path(__file__).resolve().parents[1]
MINGW = shutil.which("x86_64-w64-mingw32-gcc")


def section_lines(data):
    """(where its line is, name, size, address) of each section the PE header counts."""
    pe, = struct.unpack_from('<I', data, 0x3c)
    count, optional = struct.unpack_from('<H12xH', data, pe + 6)
    lines = []
    for at in range(pe + 24 + optional, pe + 24 + optional + 40 * count, 40):
        name, size, address = struct.unpack_from('<8sII', data, at)
        lines.append((at, name.rstrip(b'\0').decode(), size, address))
    return lines


class MapTests(unittest.TestCase):
    def recorded_map(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        tmp = tempfile.TemporaryDirectory(dir=scratch)
        self.addCleanup(tmp.cleanup)
        exe = Path(tmp.name) / 'fixture.exe'
        exe.write_bytes(b'fixture')
        mapping = exe.with_suffix('.exe.map')
        mapping.write_bytes(b' .data 0x4000 0x20 first.o\r\n')
        PE.record(exe)
        return exe, mapping

    def test_verified_map_returns_sealed_bytes_as_text(self):
        exe, mapping = self.recorded_map()
        read_bytes = Path.read_bytes

        def replace_after_read(path):
            data = read_bytes(path)
            if path == mapping:
                mapping.write_bytes(b' .data 0x4000 0x20 second.o\r\n')
            return data

        with patch.object(Path, 'read_bytes', replace_after_read):
            self.assertEqual(PE.verified_map(exe), ' .data 0x4000 0x20 first.o\n')
        self.assertIn('second.o', mapping.read_text())

    def test_verified_map_rejects_stale_first_read(self):
        exe, mapping = self.recorded_map()
        mapping.write_bytes(b' .data 0x4000 0x20 second.o\r\n')
        with self.assertRaisesRegex(ValueError, 'no verified PE linker map .*stale executable/map hashes'):
            PE.verified_map(exe)

    @unittest.skipUnless(MINGW, "no x86_64-w64-mingw32-gcc")
    def test_an_executable_windows_would_not_start_is_refused(self):
        """More sections than the headers' own 4 KB has lines for: ld puts the first one over them all the same."""
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            source, exe = Path(tmp) / 'many.c', Path(tmp) / 'many.exe'
            for count, options, refused in ((80, (), False), (120, (), True),
                                            (120, ('-Wl,--section-alignment,0x2000',), False)):
                with self.subTest(count=count, options=options):
                    source.write_text(''.join(f'int v{i} __attribute__((used, section("sect{i}"))) = {i};\n'
                                              for i in range(count)) + 'int entry(void) { return 0; }\n')
                    subprocess.run([MINGW, '-nostdlib', '-Wl,-e,entry', f'-Wl,-Map,{exe}.map', *options, str(source),
                                    '-o', str(exe)], check=True, capture_output=True)
                    names = [name for _, name, _, _ in section_lines(exe.read_bytes())]
                    self.assertEqual([n for n in names if n.startswith('sect')], [f'sect{i}' for i in range(count)])
                    seal = Path(f'{exe}.payload.json')
                    seal.write_text("an earlier link's\n")
                    ran = subprocess.run([sys.executable, str(ROOT / 'tools/payloadcheck.py'), '--record-map', str(exe)],
                                         capture_output=True, text=True)
                    self.assertEqual(ran.returncode, int(refused), ran)
                    self.assertEqual('section .text starts at 0x1000, not 0x2000: ' in ran.stderr, refused, ran)
                    if refused:
                        self.assertRegex(ran.stderr, r'\Apayload: [^\n]*\n\Z')
                        self.assertIn(str(exe), ran.stderr)
                        self.assertIn(f"{len(names)} sections' headers end at ", ran.stderr)
                        self.assertFalse(seal.exists(), 'the seal of an earlier link is left')
                    else:
                        self.assertEqual(json.loads(seal.read_text()), PE.seal(exe))

    def test_wrapped_input_name_and_archive(self):
        text = """ .rdata$long_name
                0x00004000 0x20 CMakeFiles/ui.dir/src/ui/name with spaces.cpp.obj
 .rdata 0x00004020 0x20 /prefix with spaces/libfixture.a(tables.obj)
 .data 0x00000000 0x20 discarded.obj
"""
        spans = PE.map_spans(text)
        self.assertEqual([(s.address, s.size) for s in spans], [(0x4000,32),(0x4020,32)])
        self.assertIn("name with spaces", spans[0].obj)

    def test_overlapping_inputs_refused(self):
        with self.assertRaisesRegex(ValueError,"overlapping"):
            PE.Origins(Path('.'), ' .data 0x4000 0x20 one.obj\n .data 0x4010 0x20 two.obj\n', [])

    def test_empty_map_refused(self):
        with self.assertRaisesRegex(ValueError,"no input"):
            PE.Origins(Path('.'), '', [])

    def test_archive_long_names_and_duplicates(self):
        def member(name, data):
            header = name.ljust(16) + b' ' * 32 + str(len(data)).encode().ljust(10) + b'`\n'
            return header + data + (b'\n' if len(data) % 2 else b'')

        first, second = b'first long name.obj', b'second long name.obj'
        for terminator in (b'\0', b'/\n'):
            with self.subTest(terminator=terminator):
                table = first + terminator + second + terminator
                offset = len(first) + len(terminator)
                archive = (b'!<arch>\n' + member(b'//', table) + member(b'/0', b'A')
                           + member(b'/%d' % offset, b'BB') + member(b'/0', b'CCC'))
                self.assertEqual(PE.archive_members(archive), {
                    first.decode(): [b'A', b'CCC'], second.decode(): [b'BB'],
                })

    def test_damaged_archive_refused(self):
        for data in (b'', b'!<arch>\ncut', b'!<arch>\n' + b' ' * 60):
            with self.assertRaises(ValueError): PE.archive_members(data)

    def test_damaged_coff_refused(self):
        for data in (b'', bytes(20), b'MZ' + bytes(100)):
            with self.assertRaises(ValueError): PE.Coff(data)


@unittest.skipUnless(MINGW, "no x86_64-w64-mingw32-gcc")
class SectionTableTests(unittest.TestCase):
    """--record-map on a small program whose headers are changed after the link, and on a DLL."""

    def setUp(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        tmp = tempfile.TemporaryDirectory(prefix='table-', dir=scratch)
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.exe = self.link('few.exe', '-Wl,-e,entry')
        self.data = self.exe.read_bytes()
        self.pe, = struct.unpack_from('<I', self.data, 0x3c)
        self.lines = section_lines(self.data)
        self.assertGreaterEqual(len(self.lines), 4)

    def link(self, name, *options):
        source, out = self.folder / 'few.c', self.folder / name
        source.write_text(''.join(f'int v{i} __attribute__((used, section("sect{i}"))) = {i};\n' for i in range(4)) +
                          '__declspec(dllexport) int entry(void) { return 0; }\n')
        subprocess.run([MINGW, '-nostdlib', f'-Wl,-Map,{out}.map', *options, str(source), '-o', str(out)],
                       check=True, capture_output=True)
        return out

    def record_map(self, path):
        """--record-map with the seal of an earlier link in place: what it returned, and whether it left a seal."""
        seal = Path(f'{path}.payload.json')
        seal.write_text("an earlier link's\n")
        ran = subprocess.run([sys.executable, str(ROOT / 'tools/payloadcheck.py'), '--record-map', str(path)],
                             capture_output=True, text=True)
        return ran, seal.exists()

    def changed(self, *fields):
        data = bytearray(self.data)
        for at, value in fields:
            struct.pack_into('<I', data, at, value)
        return bytes(data)

    def test_program_and_dll_in_order_are_recorded(self):
        for path in (self.exe, self.link('few.dll', '-shared', '-Wl,-e,0')):
            with self.subTest(path=path.name):
                self.assertEqual(PE.is_x64_dll(path.read_bytes()), path.suffix == '.dll')
                ran, sealed = self.record_map(path)
                self.assertEqual((ran.returncode, ran.stdout, ran.stderr, sealed), (0, '', '', True))
                self.assertEqual(json.loads(Path(f'{path}.payload.json').read_text()), PE.seal(path))

    def test_sections_out_of_order_are_refused(self):
        at, name, size, address = self.lines[2]
        before, _, _, start = self.lines[1]
        count, optional = len(self.lines), self.pe + 24
        table_end = self.lines[-1][0] + 40
        image, = struct.unpack_from('<I', self.data, optional + 56)
        cases = {
            'gap': (((at + 12, address + 0x1000),),
                    f'section {name} starts at {address + 0x1000:#x}, not {address:#x}: '),
            'overlap': (((at + 12, start),), f'section {name} starts at {start:#x}, not {address:#x}: '),
            'a longer section before': (((before + 8, address - start + 1),),
                                        f'section {name} starts at {address:#x}, not {address + 0x1000:#x}: '),
            'a table past the headers': (((optional + 60, table_end - 1),),
                                         f'ends at {table_end:#x}, past the headers\' end at {table_end - 1:#x}'),
            'image size': (((optional + 56, image + 0x1000),), f"the image's size is {image + 0x1000:#x}, "),
        }
        for case, (fields, why) in cases.items():
            with self.subTest(case=case):
                self.exe.write_bytes(self.changed(*fields))
                ran, sealed = self.record_map(self.exe)
                self.assertEqual((ran.returncode, ran.stdout, sealed), (1, '', False), ran)
                self.assertRegex(ran.stderr, r'\Apayload: [^\n]*\n\Z')
                for part in (str(self.exe), f'{count} sections', why):
                    self.assertIn(part, ran.stderr)

    def test_cut_or_damaged_headers_are_a_clear_error(self):
        optional = self.pe + 24
        headers, = struct.unpack_from('<I', self.data, optional + 60)
        table_end = self.lines[-1][0] + 40
        for size in (0, 1, 63, 64, self.pe + 3, self.pe + 23, optional, optional + 63, table_end - 1, headers - 1):
            with self.subTest(size=size), self.assertRaisesRegex(ValueError, 'cut or damaged PE image: '):
                PE.refused_by_windows(self.data[:size])
        for at, value in ((0, 0), (0x3c, 0xffffffff), (self.pe, 0), (self.pe + 20, 0), (optional, 0),
                          (optional + 32, 0), (optional + 32, 0x1001), (optional + 60, 0xffffffff)):
            with self.subTest(at=at, value=value), self.assertRaisesRegex(ValueError, 'cut or damaged PE image: '):
                PE.refused_by_windows(self.changed((at, value)))
        self.exe.write_bytes(self.data[:table_end - 1])
        ran, sealed = self.record_map(self.exe)
        self.assertEqual((ran.returncode, ran.stderr, sealed), (2, '', False), ran)
        self.assertRegex(ran.stdout, r'\Apayload: [^\n]*: cut or damaged PE image: [^\n]*\n\Z')
        self.assertIn(str(self.exe), ran.stdout)


class AuditTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True,exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(prefix='case-',dir=scratch)
        self.build = Path(self.tmp.name)
        self.allow = self.build/'allow.txt'
        self.allow.write_text('')

    def tearDown(self): self.tmp.cleanup()

    def compile(self, relative, text, cc=MINGW):
        if not cc or not shutil.which(cc):
            self.skipTest("the fixture's compiler is not installed")
        obj = self.build/relative
        obj.parent.mkdir(parents=True,exist_ok=True)
        source = obj.with_suffix('.c')
        source.write_text(text)
        subprocess.run([cc,'-c','-O0',str(source),'-o',str(obj)],check=True,capture_output=True)
        return obj

    def fixture(self, extra=None, native=False, second=False, elf_map=False, table_name=None):
        if elf_map and (platform.system(), platform.machine()) != ('Linux', 'x86_64'):
            self.skipTest("ELF map fixtures require a native x86-64 Linux toolchain")
        cc = 'cc' if native else MINGW
        extension = 'o' if native else 'obj'
        entry = self.compile(f'CMakeFiles/platform.dir/src/entry.c.{extension}',
            'extern const unsigned char knownTable[]; void entry(void) { volatile unsigned char v=knownTable[0]; (void)v; }',cc)
        body = ','.join(map(str,PAYLOAD))
        table = self.compile(table_name or f'tables.{extension}',f'const unsigned char knownTable[]={{ {body} }};' +
            (f'const unsigned char otherTable[]={{ {body} }};' if second else ''),cc)
        archive = self.build/'libfixture.a'
        subprocess.run(['ar' if native else 'x86_64-w64-mingw32-ar','rcs',str(archive),str(table)],check=True,capture_output=True)
        args = [cc,'-nostdlib','-Wl,-e,entry',str(entry)]
        if extra:
            where = 'modules/main.o' if extra=='module' else \
                f'CMakeFiles/game_generated.dir/gen/module.c.{extension}' if extra=='generated' else \
                f'unknown.{extension}' if extra=='unknown' else \
                f'CMakeFiles/platform.dir/src/injected.c.{extension}'
            args.append(str(self.compile(where,f'const unsigned char injected[]={{ {body} }};',cc)))
        exe = self.build/('xenogears' if elf_map else 'fixture' if native else 'fixture.exe')
        args += [str(archive),'-o',str(exe)]
        if native: args += ['-no-pie']
        else: args += ['-Wl,--image-base,0x400000','-Wl,--disable-dynamicbase','-Wl,-Map,'+str(exe)+'.map']
        if elf_map: args += [f'-Wl,-Map,{exe}.map']
        subprocess.run(args,check=True,capture_output=True)
        if elf_map:
            (self.build / 'CMakeCache.txt').write_text('XG_ELF_PAYLOAD_MAP:INTERNAL=ON\n')
            ELF.record(exe, 'strip')
        elif not native:
            PE.record(exe)
        return exe,archive,table

    def run_audit(self, exe, *options, retail=PAYLOAD):
        log = io.StringIO()
        with patch.object(P,'ALLOW',self.allow), patch.object(P,'retail_images',return_value={'synthetic':retail}), \
             patch('sys.argv',['payloadcheck','--build',str(self.build),'--exe',str(exe),'--ver','us',*options]), redirect_stdout(log):
            code = P.main()
        return code, log.getvalue()

    def test_freebsd_stripped_constant_ties(self):
        # Only the short prefix is in the synthetic game image. The stripped
        # executable and the object's complete table have to agree independently.
        header = b'\x7fELF\x02\x01\x01\x09' + bytes(56)
        exe = self.build / 'freebsd'
        plain, library = self.build / 'plain.o', self.build / 'library.o'
        for fallback, owner, table, pos, size in P.FREEBSD_TABLES:
            match = table[pos:pos + size]
            plain.write_bytes(match)
            self.allow.write_text(f'{owner} {size} # only this table, once\n')
            changed = table[:-1] + b'!'
            objects = [('port', fallback, plain, 'platform'), ('port', owner, library, 'platform')]
            cases = (
                ('complete', table, table, header, '.rodata', 0),
                ('object lacks context', table, changed, header, '.rodata', 1),
                ('image lacks context', changed, table, header, '.rodata', 1),
                ('non-FreeBSD', table, table, header[:7] + bytes(57), '.rodata', 1),
                ('writable data', table, table, header, '.data', 1),
                ('over budget', table + bytes(16) + table, table, header, '.rodata', 1),
            )
            for name, contents, obj, prefix, section, expected in cases:
                with self.subTest(source=owner, case=name):
                    exe.write_bytes(prefix + contents)
                    library.write_bytes(obj)
                    secs = [(len(prefix), len(contents), 4096, section, True)]
                    with patch.object(P, 'symbols', return_value=[]), patch.object(P, 'objects', return_value=objects), \
                         patch.object(P, 'sections', return_value=secs):
                        code, log = self.run_audit(exe, '-v', retail=match)
                    self.assertEqual(code, expected, log)
                    if not expected:
                        self.assertIn(f'{size} bytes     1 runs  {owner}', log)
                    elif name == 'over budget':
                        self.assertIn(f'over budget: {owner}', log)
                    else:
                        self.assertIn(fallback, log)

    def test_min_below_four_refused_before_loading(self):
        for minimum in (-1, 0, 1, 2, 3):
            with self.subTest(minimum=minimum):
                err = io.StringIO()
                with patch('sys.argv', ['payloadcheck', '--min', str(minimum)]), \
                     patch.object(P, 'build_version', return_value=None) as version, \
                     patch.object(P, 'retail_images') as images, redirect_stderr(err), \
                     self.assertRaises(SystemExit) as caught:
                    P.main()
                self.assertEqual(caught.exception.code, 2)
                self.assertIn('usage:', err.getvalue())
                self.assertIn('--min must be at least 4', err.getvalue())
                version.assert_not_called()
                images.assert_not_called()

    LOADED_SECTION = ('  0 .rodata 00000014 00000000 00000000 00000000 2**0\n'
                      '            CONTENTS, ALLOC, LOAD, READONLY, DATA\n')

    def audit_sections(self, returncode, stdout, *options):
        data = b'ABCDEFGHIJKLMNOPQRST'
        exe = self.build / 'fixture'
        exe.write_bytes(data)
        cmd = ['objdump', '-h', str(exe)]
        result = subprocess.CompletedProcess(cmd, returncode, stdout, '')
        with patch.object(P, 'symbols', return_value=[]), patch.object(subprocess, 'run', return_value=result) as run:
            code, log = self.run_audit(exe, *options, retail=data)
        run.assert_called_once_with(cmd, capture_output=True, text=True)
        return code, log

    def test_objdump_failure_refused(self):
        for stdout in ('', self.LOADED_SECTION):
            with self.subTest(stdout=stdout):
                code, log = self.audit_sections(1, stdout)
                self.assertEqual(code, 2, log)
                self.assertIn('payload: attribution error:', log)

    def test_objdump_unreadable_sections_refused(self):
        for stdout in ('unparseable output\n', self.LOADED_SECTION.replace('ALLOC, LOAD, ', ''),
                       self.LOADED_SECTION.replace('00000014', '00000000'),
                       self.LOADED_SECTION.replace('00000014', '00000015')):
            with self.subTest(stdout=stdout):
                code, log = self.audit_sections(0, stdout)
                self.assertEqual(code, 2, log)
                self.assertIn('payload: attribution error:', log)

    def test_objdump_loaded_section_counts_unallowed_bytes(self):
        for minimum, options in ((4, ('--min', '4')), (16, ())):
            with self.subTest(minimum=minimum):
                code, log = self.audit_sections(0, self.LOADED_SECTION, *options)
                self.assertEqual(code, 1, log)
                self.assertIn(f'runs of >= {minimum} bytes', log)
                self.assertIn('other 1/20', log)
                self.assertIn('symbol names 0/0', log)

    def audit_launcher(self, returncode=0, stdout='', error=None):
        data = b'ABCDEFGHIJKLMNOPQRST'
        launcher = self.build / 'xenogears'
        launcher.write_bytes(bytes(len(data)))
        (self.build / 'libxenogears.so').write_bytes(data)
        cmd = ['objdump', '-p', str(launcher)]
        result = subprocess.CompletedProcess(cmd, returncode, stdout, '')
        log = io.StringIO()
        with patch.object(P, 'ALLOW', self.allow), patch.object(P, 'retail_images', return_value={'synthetic': data}), \
             patch.object(P, 'sections', return_value=[(0, len(data), 0, '.rodata', True)]), \
             patch.object(P, 'symbols', return_value=[]), \
             patch.object(subprocess, 'run', return_value=result, side_effect=error) as run, \
             patch('sys.argv', ['payloadcheck', '--build', str(self.build), '--ver', 'us']), redirect_stdout(log):
            code = P.audit()
        run.assert_called_once_with(cmd, capture_output=True, text=True)
        return code, log.getvalue()

    def test_launcher_probe_failure_refused(self):
        for stdout in ('', '  NEEDED  libxenogears.so\n'):
            with self.subTest(stdout=stdout):
                code, log = self.audit_launcher(1, stdout)
                self.assertEqual(code, 2, log)
                self.assertIn('payload: objdump -p failed', log)
                self.assertIn(str(self.build / 'xenogears'), log)
                self.assertIn('exit 1', log)

    def test_launcher_probe_missing_objdump_refused(self):
        code, log = self.audit_launcher(error=FileNotFoundError('objdump missing'))
        self.assertEqual(code, 2, log)
        self.assertIn('payload: objdump -p failed', log)
        self.assertIn(str(self.build / 'xenogears'), log)
        self.assertIn('objdump missing', log)

    def test_launcher_needs_library(self):
        code, log = self.audit_launcher(stdout='  NEEDED  libxenogears.so\n')
        self.assertEqual(code, 1, log)
        self.assertIn(str(self.build / 'libxenogears.so'), log)
        self.assertIn('other 1/20', log)
        self.assertIn(b'ABCDEFGHIJKLMNOPQRST'.hex(), log)

    def test_launcher_without_library_dependency(self):
        code, log = self.audit_launcher(stdout='  NEEDED  libc.so.6\n')
        self.assertEqual(code, 0, log)
        self.assertIn(str(self.build / 'xenogears'), log)
        self.assertIn('payload ok', log)

    def audit_section_run(self, sections, match_size=20):
        data = b'ABCDEFGHIJKLMNOPQRST'
        exe = self.build / 'fixture'
        exe.write_bytes(data)
        with patch.object(P, 'sections', return_value=sections), patch.object(P, 'symbols', return_value=[]):
            return self.run_audit(exe, retail=data[:match_size])

    def test_unmapped_prefix_does_not_exempt_loaded_bytes(self):
        code, log = self.audit_section_run([(4, 16, 0x401000, '.rodata', True)])
        self.assertEqual(code, 1, log)
        self.assertIn('other 1/16', log)
        self.assertIn('symbol names 1/4', log)

    def test_unloaded_prefix_does_not_exempt_loaded_bytes(self):
        code, log = self.audit_section_run([(0, 4, 0, '.debug_str', False), (4, 16, 0x401000, '.rodata', True)])
        self.assertEqual(code, 1, log)
        self.assertIn('other 1/16', log)
        self.assertIn('symbol names 1/4', log)

    def test_run_wholly_in_unloaded_section_counts_as_names(self):
        sections = [(0, 16, 0, '.debug_str', False), (16, 4, 0x401000, '.rodata', True)]
        code, log = self.audit_section_run(sections, match_size=16)
        self.assertEqual(code, 0, log)
        self.assertIn('other 0/0', log)
        self.assertIn('symbol names 1/16', log)

    def test_battling_label_requires_exact_bytes_and_source(self):
        label = b'PLAYER1 VS PLAYER2'
        self.allow.write_text('port/src/ui/* 96 # existing UI budget\n')
        (self.build / 'CMakeCache.txt').write_text('XG_DIST:BOOL=ON\n')
        cases = (
            ('l10n.cpp', label, 0, 'allowed 24/432'),
            ('other.cpp', label, 1, 'over budget: port/src/ui/other.cpp: 432 bytes'),
            (None, label, 1, 'unknown mapped input:'),
            ('l10n.cpp', PAYLOAD, 1, 'over budget: port/src/ui/l10n.cpp: 1920 bytes'),
            ('l10n.cpp', b'ab' + label + b'xyz', 1, 'over budget: port/src/ui/l10n.cpp: 120 bytes'),
        )
        for source, match, expected, message in cases:
            with self.subTest(source=source, match=match):
                repeated = (match + bytes(32)) * 24
                body = ','.join(map(str, repeated))
                path = 'unknown.obj' if source is None else f'CMakeFiles/ui.dir/src/ui/{source}.obj'
                obj = self.compile(path, f'const unsigned char catalog[] = {{ {body} }}; void entry(void) {{}}')
                exe = self.build / 'catalog.exe'
                subprocess.run([MINGW, '-nostdlib', '-Wl,-e,entry', f'-Wl,-Map,{exe}.map',
                                str(obj), '-o', str(exe)], check=True, capture_output=True)
                PE.record(exe)
                code, log = self.run_audit(exe, '--dist', retail=match)
                self.assertEqual(code, expected, log)
                self.assertIn(message, log)
                if source is None:
                    self.assertIn('other 24/432', log)

    def rule(self, budget=80):
        self.allow.write_text(f'pe library/libfixture.a/tables.obj:knownTable {budget} # synthetic library constant\n')

    def test_unallowed_library_fails(self):
        exe,_,_ = self.fixture()
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('library/libfixture.a/tables.obj (knownTable)',log)

    def test_intermediate_code_alone_is_refused(self):
        exe,_,_ = self.fixture(); self.rule()
        if 'Free Software Foundation' not in subprocess.run(['gcc','--version'],capture_output=True,text=True).stdout:
            self.skipTest('no GCC')
        source = self.build/'slim.c'; source.write_text('int slim(void) { return 1; }')
        obj = self.build/'CMakeFiles/platform.dir/src/slim.c.o'
        subprocess.run(['gcc','-c','-flto','-fno-fat-lto-objects',str(source),'-o',str(obj)],check=True)
        code,log = self.run_audit(exe)
        self.assertEqual(code,2,log); self.assertIn('slim.c.o holds GCC',log); self.assertIn('-DXG_FAT_LTO=ON',log)

    def test_precise_library_allowance(self):
        exe,_,_ = self.fixture(); self.rule()
        code,log = self.run_audit(exe)
        self.assertEqual(code,0,log)

    def test_pe_allowances_require_exact_source_and_symbol(self):
        exe, _, _ = self.fixture()
        source = 'library/libfixture.a/tables.obj'
        wildcard = 'library/libfixture.a/*:*'
        for rule in (f'pe {source}', f'pe {wildcard}'):
            with self.subTest(rule=rule):
                self.allow.write_text(f'{rule} 80 # broad PE rule\n')
                code, log = self.run_audit(exe)
                self.assertEqual(code, 1, log)
                self.assertIn('library 1/80', log)
                self.assertIn('allowed 0/0', log)
        for rule in (f'pe {source}:knownTable', source, wildcard):
            with self.subTest(rule=rule):
                self.allow.write_text(f'{rule} 80 # exact PE or unprefixed rule\n')
                code, log = self.run_audit(exe)
                self.assertEqual(code, 0, log)
                self.assertIn('library 0/0', log)
                self.assertIn('allowed 1/80', log)

    def test_sdl3_dll_requires_verified_map_and_precise_allowance(self):
        body = ','.join(map(str, PAYLOAD))
        table = self.compile('CMakeFiles/SDL3-shared.dir/src/table.c.obj',
                             f'__declspec(dllexport) const unsigned char knownTable[] = {{ {body} }};')
        dll = self.build / 'SDL3.dll'
        subprocess.run([MINGW, '-shared', '-nostdlib', '-Wl,-e,0', f'-Wl,-Map,{dll}.map', str(table),
                        '-o', str(dll)], check=True, capture_output=True)
        (self.build / 'CMakeCache.txt').write_text('CMAKE_PROJECT_NAME:STATIC=SDL3\n'
                                                  'CMAKE_BUILD_TYPE:STRING=Release\nSDL_SHARED:BOOL=ON\n')
        PE.record(dll)
        for rule in ('library/SDL3/*', 'pe library/SDL3/*'):
            self.allow.write_text(f'{rule} 80 # fixture broad rule\n')
            code, log = self.run_audit(dll, '--dist', '--sdl3')
            self.assertEqual(code, 1, log)
            self.assertIn('library/SDL3/src/table.c.obj (knownTable)', log)
        self.allow.write_text('pe library/SDL3/src/table.c.obj:knownTable 80 # fixture precise rule\n')
        code, log = self.run_audit(dll, '--dist', '--sdl3')
        self.assertEqual(code, 0, log)
        sections = P.sections(dll)
        original = dll.read_bytes()
        changed = bytearray(original)
        first, end = PE.export_ordinals(changed, sections)
        self.assertEqual(changed[first:end], b'\x00\x00')
        changed[first] = 1
        self.assertIsNone(PE.export_ordinals(changed, sections))
        dll.write_bytes(changed)
        code, log = self.run_audit(dll, '--dist', '--sdl3')
        self.assertEqual(code, 2)
        self.assertIn('stale executable/map hashes', log)
        dll.write_bytes(original + bytes(16) + PAYLOAD)
        PE.record(dll)
        code, log = self.run_audit(dll, '--dist', '--sdl3')
        self.assertEqual(code, 1, log)
        self.assertIn('no object holds these bytes', log)

    def test_budget_cannot_borrow_from_other_symbol(self):
        exe,_,_ = self.fixture(second=True); self.rule(79)
        with self.allow.open('a') as f: f.write('pe library/libfixture.a/tables.obj:otherTable 800 # separate symbol\n')
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('over budget:',log)

    def test_wrong_symbol_not_allowed(self):
        exe,_,_ = self.fixture()
        self.allow.write_text('pe library/libfixture.a/tables.obj:absent 800 # not this symbol\n')
        self.assertEqual(self.run_audit(exe)[0],1)

    def test_generated_module_cannot_borrow_library_allowance(self):
        exe,_,_ = self.fixture(extra='module'); self.rule()
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('generated',log); self.assertIn('modules/main.o',log)

    def test_port_payload_cannot_borrow_library_allowance(self):
        exe,_,_ = self.fixture(extra='port'); self.rule()
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('port/src/injected.c',log)

    def test_current_generated_target_cannot_borrow_library_allowance(self):
        exe,_,_ = self.fixture(extra='generated'); self.rule()
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertRegex(log,r'generated\s+80 bytes')

    def test_unknown_input_cannot_borrow_unlinked_object(self):
        exe,_,_ = self.fixture(extra='unknown'); self.rule()
        # An old object can remain in a CMake directory after its source is
        # removed. Its identical bytes do not establish a linked origin.
        self.compile('CMakeFiles/platform.dir/src/decoy.c.obj',
                     'const unsigned char decoy[]={'+','.join(map(str,PAYLOAD))+'};')
        with self.allow.open('a') as f: f.write('port/src/decoy.c 80 # unlinked decoy\n')
        code,log = self.run_audit(exe)
        self.assertEqual(code,1,log)

    def test_missing_map_refused(self):
        exe,_,_ = self.fixture(); Path(str(exe)+'.map').unlink()
        code,log = self.run_audit(exe)
        self.assertEqual(code,2); self.assertIn('no verified PE linker map',log)

    def test_stale_map_refused(self):
        exe,_,_ = self.fixture()
        with Path(str(exe)+'.map').open('a') as f: f.write('\n')
        self.assertEqual(self.run_audit(exe)[0],2)

    def test_stale_executable_refused(self):
        exe,_,_ = self.fixture()
        with exe.open('ab') as f: f.write(b'changed')
        self.assertEqual(self.run_audit(exe)[0],2)

    def elf_rule(self, table, limit=len(PAYLOAD)):
        raw, _ = ELF.read_only_sections(table.read_bytes())['.rodata'][0]
        fingerprint = hashlib.sha256(raw).hexdigest()
        self.allow.write_text(f'elf library/libfixture.a/tables.o:.rodata@{fingerprint} {limit}'
                              ' # synthetic library constant\n')

    def test_elf_stripped_archive_allowance(self):
        linked, _, table = self.fixture(native=True, elf_map=True)
        self.elf_rule(table)
        installed = self.build / 'installed'
        subprocess.run(['strip', '-o', str(installed), str(linked)], check=True, capture_output=True)
        code, log = self.run_audit(installed)
        self.assertEqual(code, 0, log)
        with installed.open('ab') as out:
            out.write(b'modified package')
        code, log = self.run_audit(installed)
        self.assertEqual(code, 2, log)
        self.assertIn('candidate differs from both', log)

    def test_elf_rule_fails_on_archive_changes(self):
        exe, archive, table = self.fixture(native=True, elf_map=True)
        self.elf_rule(table)
        blob = archive.read_bytes()
        archive.write_bytes(blob.replace(PAYLOAD, bytes([PAYLOAD[0] ^ 1]) + PAYLOAD[1:]))
        code, log = self.run_audit(exe)
        self.assertEqual(code, 1, log)
        self.assertIn('mapped ELF input bytes disagree', log)

    def test_elf_rule_is_limited_to_verified_archive_and_budget(self):
        exe, _, table = self.fixture(extra='port', native=True, elf_map=True)
        self.elf_rule(table, len(PAYLOAD) - 1)
        code, log = self.run_audit(exe)
        self.assertEqual(code, 1, log)
        self.assertIn('over budget: library/libfixture.a/tables.o', log)
        self.assertIn('port/src/injected.c', log)

    def test_elf_archive_member_names(self):
        fingerprint = hashlib.sha256(PAYLOAD).hexdigest()
        for name in ('table one.o', 'table (one).o', 'long table (part.a(one)).o'):
            with self.subTest(member=name):
                # ar would otherwise keep the previous member defining knownTable.
                (self.build / 'libfixture.a').unlink(missing_ok=True)
                exe, _, _ = self.fixture(native=True, elf_map=True, table_name=name)
                origins = ELF.Origins(self.build, ELF.verified_map(exe, exe), [])
                offset, size, address, section, _ = next(s for s in P.sections(exe) if s[3] == '.rodata')
                data = exe.read_bytes()[offset:offset + size]
                self.assertEqual(data, PAYLOAD)
                expected = ('library', f'library/libfixture.a/{name}', f'.rodata@{fingerprint}')
                self.assertEqual(list(origins.pieces(address, data, section, address, memoryview(data))),
                                 [(0, len(data), expected)])
                changed = bytes([data[0] ^ 1]) + data[1:]
                piece = next(origins.pieces(address, changed, section, address, memoryview(changed)))
                self.assertEqual(piece[2][0], 'other')

    def test_elf_archive_input_requires_archive_and_member(self):
        for name in ('table (one).o', 'lib.o(table.o)', 'lib.a()', 'lib.a(table.o', 'lib.a(table).o'):
            self.assertIsNone(ELF.ARCHIVE_INPUT.fullmatch(name), name)

    def test_elf_jump_table_requires_every_relocation_to_match(self):
        if (platform.system(), platform.machine()) != ('Linux', 'x86_64'):
            self.skipTest('ELF map fixtures require a native x86-64 Linux toolchain')
        source = self.build / 'table.S'
        source.write_text('''
.section .text.entry,"ax",@progbits
.globl entry
entry:
    nop
.Lcase:
    ret
.section .rodata.entry,"a",@progbits
table:
    .long .Lcase - table
    .long .Lcase - table
''')
        member = self.build / 'table.o'
        archive = self.build / 'libfixture.a'
        exe = self.build / 'xenogears'
        subprocess.run(['cc', '-c', str(source), '-o', str(member)], check=True)
        subprocess.run(['ar', 'rcs', str(archive), str(member)], check=True)
        subprocess.run(['cc', '-nostdlib', '-no-pie', '-Wl,-e,entry,-u,entry',
                        f'-Wl,-Map,{exe}.map', str(archive), '-o', str(exe)], check=True)
        ELF.record(exe, 'strip')
        origins = ELF.Origins(self.build, ELF.verified_map(exe, exe), [])
        offset, size, address, section, _ = next(s for s in P.sections(exe) if s[3] == '.rodata')
        region = bytearray(exe.read_bytes()[offset:offset + size])
        fingerprint = hashlib.sha256(member.read_bytes()).hexdigest()
        # Exercise a partial match across the final two bytes of the first entry.
        sample = bytes(region[2:4])
        piece = next(origins.pieces(address + 2, sample, section, address, memoryview(region)))
        self.assertEqual(piece[2], ('library', 'library/libfixture.a/table.o', f'.rodata.entry@pc32-{fingerprint}'))
        region[-1] ^= 1
        piece = next(origins.pieces(address + 2, sample, section, address, memoryview(region)))
        self.assertEqual(piece[2][0], 'other')

    def test_elf_part_maps_place_a_port_objects_read_only_data(self):
        """An executable with both engines: the image's map names only an engine's part, whose own map places its
        inputs. A port object's read-only data goes to that object by the maps, where the window vote could not
        choose between two objects that count 1, 2, 3 alike and a stripped package names no symbol (xg-myq2r)."""
        if (platform.system(), platform.machine()) != ('Linux', 'x86_64'):
            self.skipTest('ELF map fixtures require a native x86-64 Linux toolchain')
        objects = []
        for where, name, values in (('src/gpu/a_lanes.c', 'lanes', range(16)),
                                    ('third_party/z_table.c', 'table', [*range(1, 9), 100, 300, 500, 900])):
            body = ', '.join(map(str, values))
            text = ('void entry(void) {}\n' if name == 'lanes' else '') + f'const unsigned int {name}[] = {{ {body} }};\n'
            objects.append(('port', f'port/{where}', self.compile(f'CMakeFiles/platform.dir/{where}.o', text, 'cc'),
                            'platform'))
        part = self.build / 'engine-original.o'
        subprocess.run(['cc', '-r', '-nostdlib', f'-Wl,-Map,{part}.map', *(str(o) for _, _, o, _ in objects),
                        '-o', str(part)], check=True, capture_output=True)
        exe = self.build / 'xenogears'
        subprocess.run(['cc', '-nostdlib', '-no-pie', '-Wl,-e,entry', f'-Wl,-Map,{exe}.map', str(part), '-o', str(exe)],
                       check=True, capture_output=True)
        ELF.record(exe, 'strip')
        offset, size, address, section, _ = next(s for s in P.sections(exe) if s[3] == '.rodata')
        region = memoryview(exe.read_bytes()[offset:offset + size])
        counting = b''.join(v.to_bytes(4, 'little') for v in range(1, 9))
        lanes_at, table_at = bytes(region).find(counting), bytes(region).rfind(counting)
        self.assertNotEqual(lanes_at, table_at, 'both objects lay down the count')

        def origin(origins, at):
            run = bytes(region[at:at + len(counting)])
            return next(origins.pieces(address + at, run, section, address, region))[2]

        image_only = ELF.Origins(self.build, ELF.verified_map(exe, exe), objects)
        self.assertIsNone(origin(image_only, table_at))  # the image's map names the part: left to the vote
        parts = {part.name: (Path(f'{part}.map').read_text(), self.build)}
        mapped = ELF.Origins(self.build, ELF.verified_map(exe, exe), objects, parts)
        self.assertEqual(origin(mapped, table_at), ('port', 'port/third_party/z_table.c', '-'))
        self.assertEqual(origin(mapped, lanes_at), ('port', 'port/src/gpu/a_lanes.c', '-'))
        # bytes the mapped object does not hold there are no evidence for it
        changed = bytearray(region)
        changed[table_at] ^= 1
        run = bytes(changed[table_at:table_at + len(counting)])
        self.assertIsNone(next(mapped.pieces(address + table_at, run, section, address, memoryview(changed)))[2])

    def test_stale_member_bytes_cannot_borrow_another_object(self):
        exe,archive,_ = self.fixture(); self.rule()
        blob = archive.read_bytes(); self.assertIn(PAYLOAD,blob)
        archive.write_bytes(blob.replace(PAYLOAD,bytes([PAYLOAD[0]^1])+PAYLOAD[1:]))
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('mapped input bytes disagree',log)

    def test_resealed_image_mutation_still_fails_object_check(self):
        exe,_,_ = self.fixture(); self.rule()
        blob=exe.read_bytes(); self.assertIn(PAYLOAD,blob)
        # Shift the same retail bytes to a different input offset. A fresh
        # image/map hash alone must not grant the original object's rule.
        exe.write_bytes(blob.replace(PAYLOAD,PAYLOAD[1:]+PAYLOAD[:1])); PE.record(exe)
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('mapped input bytes disagree',log)

    def test_duplicate_archive_members_preserved(self):
        first = self.compile('one/tables.obj','const unsigned char one[]={1,2,3,4};')
        second = self.compile('two/tables.obj','const unsigned char two[]={5,6,7,8};')
        archive = self.build/'duplicate.a'
        subprocess.run(['x86_64-w64-mingw32-ar','q',str(archive),str(first),str(second)],check=True,capture_output=True)
        members = PE.archive_members(archive.read_bytes())['tables.obj']
        self.assertEqual(len(members),2)
        for blob, expected in zip(members, ('one','two')):
            self.assertTrue(any(expected==name for labels in PE.Coff(blob).labels.values() for _,name in labels))

    MEMBER_DATA = b'ABCDEFGHIJKLMNOPQRST'

    def audit_duplicate_members(self, first, second):
        members = [self.compile('one/same.obj', first), self.compile('two/same.obj', second)]
        archive = self.build / 'duplicate.a'
        archive.unlink(missing_ok=True)
        subprocess.run(['x86_64-w64-mingw32-ar', 'q', archive, *members], check=True, capture_output=True)
        entry = self.compile('entry.obj', 'void entry(void) {}')
        exe = self.build / 'fixture.exe'
        # Pull in approved in either archive order. The map names only duplicate.a(same.obj).
        subprocess.run([MINGW, '-nostdlib', '-Wl,-e,entry,-u,approved', f'-Wl,-Map,{exe}.map',
                        entry, archive, '-o', exe], check=True, capture_output=True)
        PE.record(exe)
        self.allow.write_text('pe library/duplicate.a/same.obj:approved 20 # synthetic library constant\n')
        return self.run_audit(exe, '-v', retail=self.MEMBER_DATA)

    def test_conflicting_archive_member_labels_refused(self):
        for first, second in (('approved', 'rejected'), ('rejected', 'approved')):
            with self.subTest(first=first):
                code, log = self.audit_duplicate_members(c_array(first, self.MEMBER_DATA),
                                                         c_array(second, self.MEMBER_DATA))
                self.assertEqual(code, 1, log)
                self.assertIn('ambiguous archive members disagree: library/duplicate.a/same.obj', log)
                self.assertIn('other 1/20', log)
                self.assertIn('allowed 0/0', log)

    def test_conflicting_archive_member_spans_refused(self):
        def split(at):
            return (c_array('approved', self.MEMBER_DATA[:at]) +
                    '__attribute__((aligned(1))) ' + c_array('tail', self.MEMBER_DATA[at:]))

        code, log = self.audit_duplicate_members(split(8), split(12))
        self.assertEqual(code, 1, log)
        self.assertIn('ambiguous archive members disagree: library/duplicate.a/same.obj', log)
        self.assertIn('other 1/20', log)
        self.assertIn('allowed 0/0', log)

    def test_unique_matching_archive_member(self):
        code, log = self.audit_duplicate_members(c_array('rejected', self.MEMBER_DATA[::-1]),
                                                 c_array('approved', self.MEMBER_DATA))
        self.assertEqual(code, 0, log)
        self.assertIn('library/duplicate.a/same.obj (approved)', log)
        self.assertIn('allowed 1/20', log)

    def test_agreeing_archive_members(self):
        approved = c_array('approved', self.MEMBER_DATA)
        code, log = self.audit_duplicate_members(approved, approved)
        self.assertEqual(code, 0, log)
        self.assertIn('library/duplicate.a/same.obj (approved)', log)
        self.assertIn('allowed 1/20', log)

    def test_pe_allowance_does_not_apply_to_elf(self):
        exe,_,_ = self.fixture(extra='port',native=True)
        self.allow.write_text('pe port/src/injected.c 800 # Windows only\n')
        code,log = self.run_audit(exe)
        self.assertEqual(code,1); self.assertIn('port/src/injected.c',log)


class DistTests(unittest.TestCase):
    """A build to hand out (-DXG_DIST=ON) names no folder of the machine that built it (xg-4oq.9)."""

    def setUp(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(prefix='dist-', dir=scratch)
        self.build = Path(self.tmp.name)
        self.allow = self.build / 'allow.txt'
        self.allow.write_text('')

    def tearDown(self): self.tmp.cleanup()

    def cache(self, dist, source='/srv/builder/checkout/port'):
        (self.build / 'CMakeCache.txt').write_text(
            f'XG_VERSION:STRING=US\nXG_DIST:BOOL={dist}\nCMAKE_HOME_DIRECTORY:INTERNAL={source}\n')

    def link(self, text=''):
        """A small ELF program; text, when given, is a string constant inside it."""
        source = self.build / 'entry.c'
        source.write_text(f'const char where[] = "{text}"; void entry(void) {{ volatile char c = where[0]; (void)c; }}')
        obj, exe = self.build / 'entry.o', self.build / 'program'
        subprocess.run(['cc', '-c', '-O0', source.name, '-o', obj.name], check=True, capture_output=True, cwd=self.build)
        subprocess.run(['cc', '-nostdlib', '-no-pie', '-Wl,-e,entry', '-Wl,--build-id=none', obj.name, '-o', exe.name],
                       check=True, capture_output=True, cwd=self.build)
        return exe

    def run_audit(self, exe, *more):
        log = io.StringIO()
        with patch.object(P, 'ALLOW', self.allow), patch.object(P, 'retail_images', return_value={'synthetic': PAYLOAD}), \
             patch('sys.argv', ['payloadcheck', '--build', str(self.build), '--exe', str(exe), '--ver', 'us', *more]), \
             redirect_stdout(log):
            code = P.main()
        return code, log.getvalue()

    def test_dist_is_read_from_the_cache(self):
        self.assertFalse(P.dist_build(self.build))
        self.cache('OFF'); self.assertFalse(P.dist_build(self.build))
        self.cache('ON'); self.assertTrue(P.dist_build(self.build))

    def test_machine_paths(self):
        self.cache('ON')
        paths = P.machine_paths(self.build, home=Path('/home/builder'))
        for folder in (str(self.build), '/srv/builder/checkout', '/home/builder', str(ROOT)):
            self.assertIn(folder, paths)
        self.assertNotIn('/srv/builder/checkout/port', paths)
        for short in ('/root', '/'):
            self.assertNotIn(short, P.machine_paths(self.build, home=Path(short)))

    def test_leaks_found_as_bytes_and_utf16(self):
        paths = ['/home/builder', '/home/builder/checkout']
        clean = b'\x7fELF' + b'port/src/gpu/vk.c\0' + b'/home/build\0' + bytes(64)
        self.assertEqual(P.path_leaks(clean, paths), [])
        one = b'/home/builder/checkout/port/src/gpu/vk.c'
        wide = '/home/builder/Documents/disc.cue'.encode('utf-16-le')
        leaks = P.path_leaks(clean + one + b'\0' + bytes(8) + wide + b'\0\0' + one + b'\0', paths)
        self.assertEqual(sorted(leaks), [('/home/builder/Documents/disc.cue', 1, '/home/builder'),
                                         ('/home/builder/checkout/port/src/gpu/vk.c', 2, '/home/builder')])

    def test_clean_dist_build_passes_and_says_nothing_more(self):
        self.cache('ON')
        code, log = self.run_audit(self.link('port/src/gpu/vk.c'), '--dist')
        self.assertEqual(code, 0, log)
        self.assertEqual(len(log.splitlines()), 2, log)   # the heading and the "payload ok" line, as before
        self.assertTrue(log.splitlines()[1].startswith('payload ok: generated 0 runs/0 bytes, port 0/0, other 0/0; '), log)

    def test_dist_build_with_a_build_machine_path_fails(self):
        for folder in (self.build, '/srv/builder/checkout'):
            with self.subTest(folder=str(folder)):
                self.cache('ON')
                code, log = self.run_audit(self.link(f'{folder}/port/src/gpu/vk.c'))   # without --dist too
                self.assertEqual(code, 1, log)
                self.assertIn('build path', log); self.assertIn(f'{folder}/port/src/gpu/vk.c', log)
                self.assertIn('payload FAIL', log); self.assertIn('1 paths of the build machine', log)

    def test_dist_refuses_a_development_build(self):
        self.cache('OFF')
        code, log = self.run_audit(self.link('port/src/gpu/vk.c'), '--dist')
        self.assertEqual(code, 1, log); self.assertIn('not a build to hand out', log)

    def test_development_build_keeps_its_paths(self):
        self.cache('OFF')
        code, log = self.run_audit(self.link(f'{self.build}/bin/disc.cue'))
        self.assertEqual(code, 0, log); self.assertNotIn('build path', log)

    def test_engine_src_classified_as_src(self):
        root = str(P.ROOT).lstrip('/')
        for rel, want in ((f'{root}/src/field/f.c.o', 'src'),
                          (f'{root}/engine/src/field/f.c.o', 'src'),
                          ('src/ui/skin.cpp.o', 'port')):
            obj = self.build / 'CMakeFiles' / 'game_field.dir' / rel
            obj.parent.mkdir(parents=True, exist_ok=True)
            obj.write_bytes(b'')
        got = {src: cat for cat, src, _, _ in P.objects(self.build)}
        self.assertEqual(got['src/field/f.c'], 'src')
        self.assertEqual(got['engine/src/field/f.c'], 'src')
        self.assertEqual(got['port/src/ui/skin.cpp'], 'port')


FIRST = bytes.fromhex('11223344556677889aabbccdeeff0102')
SECOND = bytes.fromhex('0a0b0c0d1a1b1c1d2a2b2c2d3a3b3c3d')


class PoolTests(unittest.TestCase):
    """Link-time optimisation's merged constant pool: two objects' 16-byte constants side by side, a
    retail run across both that no object holds a window of (xg-89ft.91)."""

    def setUp(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(prefix='pool-', dir=scratch)
        self.build = Path(self.tmp.name)
        self.allow = self.build / 'allow.txt'
        (self.build / 'CMakeCache.txt').write_text('XG_VERSION:STRING=US\n')

    def tearDown(self): self.tmp.cleanup()

    def link(self):
        objs = []
        for name, value in (('first', FIRST), ('second', SECOND)):
            source = self.build / f'{name}.s'
            words = ', '.join(f'0x{int.from_bytes(value[i:i + 4], "little"):08x}' for i in range(0, 16, 4))
            entry = '.globl entry\nentry: ret\n' if name == 'first' else ''
            source.write_text(f'.text\n{entry}.section .rodata.cst16,"aM",@progbits,16\n.p2align 4\n.long {words}\n')
            obj = self.build / f'CMakeFiles/platform.dir/src/extras/{name}.c.o'
            obj.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(['cc', '-c', str(source), '-o', str(obj)], check=True, capture_output=True)
            objs.append(str(obj))
        exe = self.build / 'xenogears'
        subprocess.run(['cc', '-nostdlib', '-no-pie', '-Wl,-e,entry', '-Wl,--build-id=none', *objs, '-o', str(exe)],
                       check=True, capture_output=True)
        return exe

    def audit(self, exe, retail, allow):
        self.allow.write_text(allow)
        log = io.StringIO()
        with patch.object(P, 'ALLOW', self.allow), patch.object(P, 'retail_images', return_value={'synthetic': retail}), \
             patch('sys.argv', ['payloadcheck', '--build', str(self.build), '--exe', str(exe), '--ver', 'us', '-v']), \
             redirect_stdout(log):
            code = P.main()
        return code, log.getvalue()

    def test_pool_constants_attributed_to_their_objects(self):
        exe = self.link()
        data = exe.read_bytes()
        at = data.find(FIRST + SECOND)
        self.assertGreaterEqual(at, 0, 'the linker did not merge the pools side by side')
        retail = bytes(8) + FIRST[8:] + SECOND[:12] + bytes(8)
        code, log = self.audit(exe, retail, '')
        self.assertEqual(code, 1, log)
        self.assertIn('port/src/extras/first.c', log); self.assertIn('port/src/extras/second.c', log)
        self.assertNotIn('no object holds these bytes', log)
        code, log = self.audit(exe, retail, 'port/src/extras/first.c 8 # a\nport/src/extras/second.c 12 # b\n')
        self.assertEqual(code, 0, log)
        code, log = self.audit(exe, retail, 'port/src/extras/first.c 7 # a\nport/src/extras/second.c 12 # b\n')
        self.assertEqual(code, 1, log); self.assertIn('over budget: port/src/extras/first.c: 8 bytes', log)

    def test_bytes_entry_keeps_precedence(self):
        exe = self.link()
        run = FIRST[8:] + SECOND[:12]
        code, log = self.audit(exe, bytes(8) + run + bytes(8), f'bytes:{run.hex()} 20 # merged pool\n')
        self.assertEqual(code, 0, log)
        self.assertNotIn('port/src/extras/first.c', log)

    def test_constant_pools_reads_only_mergeable_constants(self):
        exe = self.link()
        obj = self.build / 'CMakeFiles/platform.dir/src/extras/first.c.o'
        self.assertEqual(P.constant_pools(obj.read_bytes()), [(16, FIRST)])
        self.assertEqual(P.constant_pools(b'MZ' + bytes(100)), [])
        self.assertEqual(P.constant_pools(b'\x7fELF' + bytes(10)), [])


JP_PAYLOAD = bytes((i * 37 + 5) % 241 + 3 for i in range(80))
SHARED_PAYLOAD = bytes((i * 59 + 11) % 239 + 7 for i in range(80))
LAUNCHER_PAYLOAD = bytes((i * 29 + 3) % 233 + 9 for i in range(80))
ABSENT = bytes((i * 83 + 1) % 229 + 13 for i in range(80))  # retail bytes no fixture holds


def c_array(name: str, data: bytes) -> str:
    return f"const unsigned char {name}[] = {{ {', '.join(map(str, data))} }};\n"


@unittest.skipUnless((platform.system(), platform.machine()) == ('Linux', 'x86_64'),
                     'part fixtures require a native x86-64 Linux toolchain')
class FourPartTests(unittest.TestCase):
    """An executable with both engines of both releases (XG_ENGINE=both, XG_BOTH_RELEASES): four parts, the US
    release's (the build, enhanced/) and the Japanese release's (jp/, jp-enhanced/), and the parts' shared data
    linked once outside them, as in an executable with both engines of one release (two parts). Synthetic
    objects only: each part holds one table of its own."""

    US_PARTS = (('', 'original', 'us_o', PAYLOAD), ('enhanced', 'enhanced', 'us_e', bytes(range(1, 17))))
    JP_PARTS = (('jp', 'original', 'jp_o', JP_PAYLOAD), ('jp-enhanced', 'enhanced', 'jp_e', bytes(range(2, 18))))

    def setUp(self):
        scratch = ROOT / 'work/payload-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(prefix='four-', dir=scratch)
        self.build = Path(self.tmp.name)
        self.allow = self.build / 'allow.txt'
        self.allow.write_text('')

    def tearDown(self): self.tmp.cleanup()

    def compile(self, obj: Path, text: str, *flags: str, compiler='cc') -> Path:
        obj.parent.mkdir(parents=True, exist_ok=True)
        source = obj.with_suffix('.c')
        source.write_text(text)
        subprocess.run([compiler, '-c', '-O0', *flags, str(source), '-o', str(obj)], check=True, capture_output=True)
        return obj

    def link(self, four=True, missing=None, cache=None, shared=SHARED_PAYLOAD, source='spv_shared.c',
             catalog='', unique=False, linker=(), original=(), enhanced=(), first='', launcher='', shader=''):
        """The executable of parts and its link map; `missing`: a part's folder left out of the link; `shared`:
        what the parts' shared data holds, in port/src/shared/`source` (None: no shared data)."""
        inputs = []
        for sub, engine, name, content in self.US_PARTS + (self.JP_PARTS if four else ()):
            folder = self.build / sub if sub else self.build
            obj = self.compile(folder / f'CMakeFiles/platform.dir/src/{name}.c.o', c_array(f'{name}_table', content))
            part = folder / f'engine-{engine}.o'
            pieces = [str(obj)]
            if not sub:
                pieces.extend(map(str, original))
            if sub == 'enhanced':
                pieces.extend(map(str, enhanced))
            if catalog and not sub:
                pieces.append(str(self.compile(folder / 'CMakeFiles/platform.dir/src/first.c.o',
                                               'const char* first = "a string in the first part";' + first, '-O2')))
            if unique:
                # Two objects contain the digits. Their symbol in the second is renamed by the part link.
                digits = '0123456789ABCDEF'
                ui = self.compile(folder / 'CMakeFiles/ui.dir/src/ui/report.cpp.o',
                                  f'const char digits[] = "{digits}";\n__asm__(".type digits, @gnu_unique_object");',
                                  compiler='gcc')
                self.compile(folder / 'CMakeFiles/platform.dir/src/system/openurl.c.o',
                             f'const char other[] = "{digits}";')
                pieces.append(str(ui))
            subprocess.run(['cc', *linker, '-r', '-nostdlib', *pieces, '-o', str(part)], check=True, capture_output=True)
            if original and not sub:
                subprocess.run(['objcopy', '--redefine-sym', 'u_blob=u_blob.xgo', str(part)], check=True)
            if unique:
                tag = ('j' if sub.startswith('jp') else '') + engine[0]
                subprocess.run(['objcopy', '--redefine-sym', f'digits=digits.xg{tag}', str(part)], check=True)
            if sub != missing:
                inputs.append(str(part))
        inputs.append(str(self.compile(self.build / 'CMakeFiles/xenogears.dir/src/launcher/engines.c.o',
                                       'void entry(void) {}\n' + c_array('launcher_table', LAUNCHER_PAYLOAD) + launcher)))
        shutil.rmtree(self.build / 'CMakeFiles/xg_shared_data.dir', ignore_errors=True)
        if source is not None:
            inputs.append(str(self.compile(self.build / f'CMakeFiles/xg_shared_data.dir/src/shared/{source}.o',
                                           c_array('shared_table', shared) + catalog, '-O2' if catalog else '-O0')))
        if shader:
            inputs.append(str(self.compile(self.build / 'CMakeFiles/xg_shared_data.dir/src/shared/spv_shared.c.o', shader)))
        exe = self.build / 'xenogears'
        subprocess.run(['cc', *linker, '-nostdlib', '-no-pie', '-Wl,-e,entry', '-Wl,--build-id=none', f'-Wl,-Map,{exe}.map',
                        *inputs, '-o', str(exe)], check=True, capture_output=True)
        (self.build / 'CMakeCache.txt').write_text('XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\n' +
                                                   ('XG_BOTH_RELEASES:BOOL=ON\n' if cache is None and four else cache or ''))
        return exe

    def audit(self, exe, us, jp, *more):
        log = io.StringIO()
        asked = []

        def images(ver, complete=False):
            asked.append(ver)
            return {'main': {'us': us, 'jp': jp}[ver]}
        with patch.object(P, 'ALLOW', self.allow), patch.object(P, 'retail_images', side_effect=images), \
             patch('sys.argv', ['payloadcheck', '--build', str(self.build), '--exe', str(exe), *more]), \
             redirect_stdout(log):
            code = P.main()
        return code, log.getvalue(), asked

    def test_cmake_boolean_rules(self):
        for value in ('ON', 'on', '1', 'TRUE', 'Yes', 'Y', '2', 'enabled'):
            self.assertTrue(P.cmake_flag_enabled(value), value)
        for value in ('', 'OFF', 'off', '0', 'FALSE', 'No', 'N', 'IGNORE', 'NOTFOUND', 'XG-NOTFOUND'):
            self.assertFalse(P.cmake_flag_enabled(value), value)

    def test_four_scopes_resolved_from_the_map(self):
        import engine_part as EP
        exe = self.link()
        found = P.engine_parts(self.build)
        self.assertEqual([(part, release, folder) for part, release, folder, _ in found],
                         [('original', 'us', self.build), ('enhanced', 'us', self.build / 'enhanced'),
                          ('original-jp', 'jp', self.build / 'jp'), ('enhanced-jp', 'jp', self.build / 'jp-enhanced')])
        text = Path(f'{exe}.map').read_text()
        loaded = sorted((vma, vma + size) for _, size, vma, _, is_loaded in P.sections(exe) if is_loaded and vma)
        ranges = [EP.part_ranges(text, part, loaded) for part, _, _, _ in found]
        shared = EP.shared_data_ranges(text, loaded)
        for part, each in zip(found, ranges):
            self.assertTrue(each, part)
        self.assertTrue(shared)
        every = sorted(r for each in ranges + [shared] for r in each)
        self.assertTrue(all(a[1] <= b[0] for a, b in zip(every, every[1:])), every)   # no two scopes overlap
        for cache in ('', 'XG_BOTH_RELEASES:BOOL=OFF\n', 'XG_BOTH_RELEASES:BOOL=NOTFOUND\n'):
            (self.build / 'CMakeCache.txt').write_text('XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\n' + cache)
            self.assertEqual([p[0] for p in P.engine_parts(self.build)], ['original', 'enhanced'])

    def test_run_in_a_japanese_part_is_its_own(self):
        exe = self.link()
        code, log, asked = self.audit(exe, ABSENT, JP_PAYLOAD)
        self.assertEqual(code, 1, log)
        self.assertEqual(sorted(asked), ['jp', 'us'])
        self.assertIn('port/src/jp_o.c [original-jp, JP release] (jp_o_table)', log)
        self.assertIn('US and JP', log.splitlines()[0])
        self.allow.write_text('port/src/jp_o.c 80 # synthetic Japanese table\n')
        code, log, _ = self.audit(exe, ABSENT, JP_PAYLOAD)
        self.assertEqual(code, 0, log)
        # the US release's part, by the US images, named with its release
        self.allow.write_text('')
        code, log, _ = self.audit(exe, PAYLOAD, ABSENT)
        self.assertEqual(code, 1, log)
        self.assertIn('port/src/us_o.c [original, US release] (us_o_table)', log)

    def test_shared_data_is_counted_with_its_own_objects(self):
        for four, outside in ((True, 'outside every part'), (False, 'neither engine')):
            with self.subTest(four=four):
                self.allow.write_text('')
                exe = self.link(four=four)
                code, log, _ = self.audit(exe, SHARED_PAYLOAD, ABSENT)
                self.assertEqual(code, 1, log)
                self.assertIn('port/src/shared/spv_shared.c [shared data, outside the parts] (shared_table)', log)
                self.assertIn('port 1/80, other 0/0', log)
                # an allowance for a part's own object is none for the shared one
                self.allow.write_text('port/src/us_o.c 80 # a part\n')
                self.assertEqual(self.audit(exe, SHARED_PAYLOAD, ABSENT)[0], 1)
                self.allow.write_text('port/src/shared/spv_shared.c 80 # synthetic shared table\n')
                code, log, _ = self.audit(exe, SHARED_PAYLOAD, ABSENT)
                self.assertEqual(code, 0, log)
                self.assertIn('allowed 1/80', log)
                code, log, _ = self.audit(exe, LAUNCHER_PAYLOAD, ABSENT)
                self.assertEqual(code, 1, log)
                self.assertIn(f'no object holds these bytes [{outside}]', log)
                self.assertIn('other 1/80', log)

    def test_reviewed_label_in_the_shared_catalogs(self):
        label = P.BATTLING_LABEL
        for four in (True, False):
            with self.subTest(four=four):
                exe = self.link(four=four, shared=b'\0' + label + b'\0', source='l10n_shared.cpp')
                code, log, _ = self.audit(exe, label, ABSENT, '-v')
                self.assertEqual(code, 0, log)
                self.assertIn('port/src/shared/l10n_shared.cpp [shared data, outside the parts]', log)
                self.assertIn(f'allowed 1/{len(label)}', log)
                self.assertIn('reviewed Battling menu label', log)
                exe = self.link(four=four, shared=b'\0' + label + b'\0')    # the same bytes in the shaders
                self.assertEqual(self.audit(exe, label, ABSENT)[0], 1)

    @unittest.skipUnless(shutil.which("gcc") and shutil.which("objcopy"), "GNU unique fixture needs gcc and objcopy")
    def test_tagged_unique_symbol_precedes_a_window_tie(self):
        self.allow.write_text('port/src/ui/report.cpp 16 # digits\n')
        exe = self.link(unique=True)
        code, log, _ = self.audit(exe, b'0123456789ABCDEF', ABSENT, '-v')
        self.assertEqual(code, 0, log)
        for tag in ('o', 'e', 'jo', 'je'):
            self.assertIn(f'(digits.xg{tag})', log)
        self.assertNotIn('openurl.c', log)

    @unittest.skipUnless(shutil.which("g++") and shutil.which("objcopy"), "GNU unique fixture needs g++ and objcopy")
    def test_tagged_name_cannot_borrow_another_definition(self):
        self.allow.write_text('port/src/ui/report.cpp 32 # harmless definition\n')
        table = ABSENT[:32]
        for linker in ('bfd', 'lld'):
            if not shutil.which('ld.' + linker):
                continue
            for case in ('comdat', 'decoy', 'local', 'generated'):
                with self.subTest(linker=linker, case=case):
                    self.build = Path(self.tmp.name) / linker / case
                    cmake = self.build / 'CMakeFiles'
                    flags = ('-x', 'c++', '-std=c++17', '-fgnu-unique')
                    unique = 'inline __attribute__((used)) '
                    # Only the first definition of each unique name survives the part link. In the
                    # decoy case the allowed file holds the same bytes, but under the other name.
                    harmless = unique + c_array('u_blob', bytes(32))
                    first = unique + c_array('u_blob', table)
                    if case == 'decoy':
                        harmless += unique + c_array('decoy', table)
                        first += unique + c_array('decoy', bytes(32))
                    ui = self.compile(cmake / 'ui.dir/src/ui/report.cpp.o', harmless, *flags, compiler='g++')
                    if case in ('comdat', 'decoy'):
                        obj = self.compile(cmake / 'platform.dir/src/zz_evil.cpp.o', first, *flags, compiler='g++')
                    else:
                        path = 'gen_main.dir/gen/main.c.o' if case == 'generated' else 'platform.dir/src/zz_evil.c.o'
                        obj = self.compile(cmake / path, 'static ' + c_array('bytes', table).replace(
                            'bytes[]', 'bytes[] __asm__("u_blob.xgo") __attribute__((used))'))
                    exe = self.link(linker=(f'-fuse-ld={linker}',), original=(obj, ui))
                    self.assertEqual(exe.read_bytes().count(table), 1)
                    code, log, _ = self.audit(exe, table, ABSENT[32:], '-v')
                    self.assertEqual(code, 1, log)
                    self.assertIn('gen/main.c' if case == 'generated' else 'zz_evil.c', log)

    def test_extra_copy_of_a_catalog_string_fails(self):
        # A second pool with a different alignment survives string merging on both linkers.
        def aligned(text):
            return (r'__asm__(".pushsection .rodata.str1.8,\"aMS\",@progbits,1\n.balign 8\n'
                    r'.asciz \"' + text + r'\"\n.popsection");')

        label = P.BATTLING_LABEL
        copy = aligned(label.decode())
        for linker in ('bfd', 'lld'):
            if not shutil.which('ld.' + linker):
                continue
            for source in ('enhanced', 'game', 'launcher', 'shaders'):
                with self.subTest(linker=linker, source=source):
                    self.build = Path(self.tmp.name) / linker / source
                    if source in ('enhanced', 'game'):
                        path = ('game_main.dir/' + str(ROOT).lstrip('/') + '/src/main/second.c.o'
                                if source == 'game' else 'platform.dir/src/second.c.o')
                        extra = dict(enhanced=[self.compile(self.build / 'enhanced/CMakeFiles' / path, copy)])
                    else:
                        extra = dict(launcher=copy) if source == 'launcher' else dict(shader=copy)
                    exe = self.link(catalog=f'const char* translated = "{label.decode()}";', source='l10n_shared.cpp',
                                    linker=(f'-fuse-ld={linker}',), first=aligned('first pool'), **extra)
                    self.assertEqual(exe.read_bytes().count(label), 2)
                    code, log, _ = self.audit(exe, label, ABSENT, '-v')
                    self.assertEqual(code, 1, log)

    def test_merged_catalog_is_still_shared(self):
        label = P.BATTLING_LABEL
        literal = f'const char* translated = "{label.decode()}";'
        exe = self.link(catalog=literal, source='l10n_shared.cpp')
        code, log, _ = self.audit(exe, label, ABSENT, '-v')
        self.assertEqual(code, 0, log)
        self.assertIn('port/src/shared/l10n_shared.cpp [shared data, outside the parts]', log)
        # A match in a different translation still fails and identifies its source.
        text = 'A synthetic menu translation'
        exe = self.link(catalog=f'const char* translated = "{text}";', source='l10n_shared.cpp')
        code, log, _ = self.audit(exe, text.encode(), ABSENT, '-v')
        self.assertEqual(code, 1, log)
        self.assertIn('port/src/shared/l10n_shared.cpp [shared data, outside the parts]', log)
        exe = self.link(catalog=literal)  # a different shared object cannot borrow the catalog's allowance
        self.assertEqual(self.audit(exe, label, ABSENT)[0], 1)

    def test_parts_with_copies_of_their_own_stop(self):
        for four in (True, False):
            with self.subTest(four=four):
                code, log, _ = self.audit(self.link(four=four, source=None), ABSENT, ABSENT)
                self.assertEqual(code, 2, log)
                self.assertIn('no xg_shared_data in xenogears.map', log)

    def test_missing_japanese_part_stops(self):
        exe = self.link(missing='jp-enhanced')
        code, log, _ = self.audit(exe, ABSENT, ABSENT)
        self.assertEqual(code, 2, log)
        self.assertIn('enhanced-jp', log); self.assertIn('xenogears.map', log)
        exe = self.link()
        shutil.rmtree(self.build / 'jp' / 'CMakeFiles')
        code, log, _ = self.audit(exe, ABSENT, ABSENT)
        self.assertEqual(code, 2, log)
        self.assertIn('original-jp', log)

    def test_contiguous_run_charged_to_each_engine(self):
        exe = self.link(four=False)
        run = PAYLOAD + bytes(range(1, 17))
        offset, size, *_ = next(sec for sec in P.sections(exe) if sec[3] == '.rodata')
        self.assertIn(run, exe.read_bytes()[offset:offset + size])

        with self.subTest(allow='original only'):
            self.allow.write_text('port/src/us_o.c 96 # original only\n')
            code, log, _ = self.audit(exe, run, ABSENT)
            self.assertEqual(code, 1, log)
            self.assertIn('port/src/us_e.c [enhanced]', log)
            self.assertIn('port 1/16', log)
            self.assertIn('allowed 1/80', log)

        with self.subTest(allow='both engines'):
            self.allow.write_text('port/src/us_o.c 80 # original table\n'
                                  'port/src/us_e.c 16 # enhanced table\n')
            code, log, _ = self.audit(exe, run, ABSENT)
            self.assertEqual(code, 0, log)
            self.assertIn('allowed 2/96', log)

    def test_two_part_build_unchanged(self):
        for cache in ('', 'XG_BOTH_RELEASES:BOOL=OFF\n'):
            with self.subTest(cache=cache):
                exe = self.link(four=False, cache=cache)
                code, log, asked = self.audit(exe, PAYLOAD, JP_PAYLOAD)
                self.assertEqual(code, 1, log)
                self.assertEqual(asked, ['us'])
                lines = log.splitlines()
                self.assertTrue(lines[0].endswith('(US, both engines): 1 module images, runs of >= 16 bytes'), log)
                self.assertEqual(lines[1].split(), ['port', '80', 'bytes', '1', 'runs', 'port/src/us_o.c', '[original]',
                                                    '(us_o_table)'])
                self.assertTrue(lines[-1].startswith('payload FAIL: generated 0 runs/0 bytes, port 1/80, other 0/0;'), log)
                code, log, _ = self.audit(exe, LAUNCHER_PAYLOAD, ABSENT)
                self.assertEqual(code, 1, log)
                self.assertIn('no object holds these bytes [neither engine]', log)
                exe = self.link(four=False, missing='enhanced', cache=cache)
                code, log, _ = self.audit(exe, ABSENT, ABSENT)
                self.assertEqual(code, 2, log)
                self.assertIn("the enhanced engine's part is not in xenogears.map", log)


if __name__ == '__main__': unittest.main()
