#!/usr/bin/env python3
"""Run the desktop verification command and real disc reader on synthetic images."""

from pathlib import Path
import shlex
import struct
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
CD = ROOT / "port/src/cd"


def write_image(path, disc, boot):
    # Minimal Mode 2 identity, ISO directory and Xenogears index, as in verifytest.c.
    raw = bytearray(80 * 2352)
    raw[15::2352] = b"\x02" * 80

    def sector(lba):
        offset = lba * 2352 + 24
        return memoryview(raw)[offset:offset + 2048]

    sector(23)[:14] = f"DS0{disc}_XENOGEARS".encode("ascii")
    sector(16)[:6] = b"\x01CD001"
    struct.pack_into("<I", sector(16), 158, 44)
    struct.pack_into("<I", sector(16), 166, 2048)
    cnf = f"BOOT = cdrom:\\{boot};1\r\n".encode("ascii")
    directory = sector(44)
    directory[0] = 46
    struct.pack_into("<I", directory, 2, 43)
    struct.pack_into("<I", directory, 10, len(cnf))
    directory[32:45] = b"\x0cSYSTEM.CNF;1"
    sector(43)[:len(cnf)] = cnf
    sector(24)[:10] = (45).to_bytes(3, "little") + struct.pack("<I", 2048) + b"\xff" * 3
    sector(40)[:121] = b"\x01\x00" + b"\xff" * 118 + bytes([disc])
    path.write_bytes(raw)


def run_cases(work, exe):
    library = work / "my library"
    library.mkdir()
    images = library / "disc images"
    images.mkdir()
    first = images / "opening.CUE"
    second = images / "終幕 encore.BIN"
    japanese = library / "import.bin"
    japanese_first = library / "arrival.bin"
    write_image(first.with_suffix(".bin"), 1, "SLUS_006.64")
    write_image(second, 2, "SLUS_006.69")
    write_image(japanese, 2, "SLPS_011.61")
    write_image(japanese_first, 1, "SLPS_011.60")
    first.write_text('FILE "opening.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n',
                     encoding="ascii")
    (library / "invalid.bin").write_bytes(bytes(2352))
    (library / "broken.cue").write_text(
        'FILE "absent.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n', encoding="ascii")

    def verify(*args, region="US", code=0, reason=None, expected=()):
        result = subprocess.run([str(exe), region, *map(str, args)], cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8")
        assert result.returncode == code, (args, region, result)
        if reason:
            assert reason in result.stderr, (args, reason, result)
        rows = result.stdout.splitlines()
        assert len(rows) == len(expected), (args, result)
        for row, (path, identity) in zip(rows, expected):
            assert row.startswith(f"{path}: {identity}, "), (path, identity, result)
            assert "identity and file-table checks passed" in row, result

    m3u = library / "reversed.M3U"
    first_entry = first.relative_to(library).as_posix()
    second_entry = second.relative_to(library).as_posix()
    first_row = (first.relative_to(work), "US Disc 1")
    second_row = (second.relative_to(work), "US Disc 2")
    m3u.write_bytes(f"{second_entry}\n{first_entry}\n".encode())
    verify(m3u.relative_to(work), expected=(second_row, first_row))
    utf8 = library / "選択 list.m3u8"
    utf8.write_bytes(f"\ufeff \t# comment\r\n\t \r\n{second}\r\n{first_entry}".encode())
    verify(utf8, expected=((second, "US Disc 2"), (first, "US Disc 1")))
    verify(utf8, region="JP", code=1, reason="requires JP images")
    utf8.write_bytes(b"arrival.bin\nimport.bin\n")
    verify(utf8, region="JP", expected=((japanese_first, "JP Disc 1"), (japanese, "JP Disc 2")))
    verify(first.relative_to(work), expected=(first_row,))
    verify(second.relative_to(work), first.relative_to(work), expected=(second_row, first_row))
    verify(first, japanese, region="any", code=1, reason="different regions")
    verify(code=2, reason="Usage:")
    verify(m3u, first, code=2, reason="give a playlist by itself")
    verify(first, m3u, code=2, reason="give a playlist by itself")
    verify(library / "absent.m3u", code=1, reason="cannot open playlist")
    directory_playlist = library / "directory.m3u"
    directory_playlist.mkdir()
    verify(directory_playlist, code=1, reason="cannot open playlist")

    def refuse(contents, reason, region="US"):
        utf8.write_bytes(contents.encode() if isinstance(contents, str) else contents)
        verify(utf8, code=1, reason=reason, region=region)

    refuse("", "missing entries")
    refuse(f" # ignored\n\n{first_entry}\n", "missing entries")
    refuse(f"{first_entry}\n{second_entry}\nimport.bin\n", "extra entries")
    refuse(f"{first_entry}\nunsupported.chd\n", ".chd is not supported")
    refuse(f"{first_entry}\nnested.m3u\n", "unsupported playlist entry")
    refuse(f"{first_entry}\nabsent.bin\n", f"disc verification: cd: cannot open {library / 'absent.bin'}")
    refuse(f"{first_entry}\nbroken.cue\n", f"disc verification: cd: cannot open {library / 'absent.bin'}")
    refuse(f"{first_entry}\ninvalid.bin\n", "identity")
    refuse(f"{first_entry}\n{first_entry}\n", "same disc number")
    refuse(f"{first_entry}\nimport.bin\n", "different regions")
    refuse(f"{first_entry}\x00\n{second_entry}\n", "embedded NUL")
    refuse(f"{first_entry}\r{second_entry}\n", "unexpected carriage return")
    refuse(first_entry.encode() + b"\n\xff.bin\n", "invalid UTF-8")
    refuse(f"{first_entry}\n{'a' * 4096}.bin\n", "line is too long")
    refuse(f"{first_entry}\n{'a' * 4091}.bin\n", "overlong path")
    verify("a" * 4096 + ".m3u", code=1, reason="playlist path is too long")


def main():
    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "sdl3"], text=True))
    with tempfile.TemporaryDirectory(prefix="cd-playlist-", dir=ROOT) as scratch:
        work = Path(scratch)
        exe = work / "playlisttest"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-DPLATFORM_PC", "-I", str(CD.parent),
                        str(CD / "test/playlisttest.c"), str(CD / "setup.c"),
                        str(CD / "verify.c"), str(CD / "disc.c"), *flags, "-o", str(exe)],
                       check=True)
        run_cases(work, exe)
    print("CD playlist: production command, disc reader and pair verification checks passed")


if __name__ == "__main__":
    main()
