#!/usr/bin/env python3
"""Run desktop folder discovery, verification and startup on synthetic images."""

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

    def launch(path, *, region="US", saved="", mode="auto", first=None, other=None,
               disc=1, reason=None, handoff=False):
        result = subprocess.run([str(exe), "launch", region, str(saved), mode, str(path)],
                                cwd=work, timeout=10, capture_output=True, encoding="utf-8")
        if reason:
            assert result.returncode == 1 and reason in result.stderr, result
            assert result.stdout.splitlines() == ["startup 0, drive 0"], result
            return
        assert result.returncode == 0, result
        automatic = mode == "auto"
        rows = ["release handoff"] if handoff else []
        rows += [f"startup 1, drive {disc}", f"first {first}", f"other {other}", f"data {first}",
                 f"other number {3 - disc}, automatic {int(automatic)}",
                 f"after polls {3 - disc if automatic else disc}", f"after swap {3 - disc}",
                 f"first {other}", f"other {first}"]
        assert result.stdout.splitlines() == rows, result

    saved_first = images / "saved.bin"
    write_image(saved_first, 1, "SLUS_006.64")
    launch(m3u.relative_to(work), saved=saved_first, first=second.relative_to(work),
           other=first.relative_to(work), disc=2, mode="manual")
    guess_first = images / "Disc 1.bin"
    guess_other = images / "Disc 2.bin"
    write_image(guess_first, 1, "SLUS_006.64")
    write_image(guess_other, 2, "SLUS_006.69")
    guess_entry = guess_first.relative_to(library).as_posix()
    utf8.write_bytes(f"\ufeff# album\r\n\r\n{guess_entry}\r\n{second_entry}".encode())
    launch(utf8, first=guess_first, other=second)
    launch(guess_first.relative_to(work), first=guess_first, other=guess_other)
    launch(first.relative_to(work), saved=guess_other, first=first, other=guess_other)
    utf8.write_bytes(b"arrival.bin\nimport.bin\n")
    launch(utf8, region="JP", first=japanese_first, other=japanese)
    launch(utf8, region="handoff", first=japanese_first, other=japanese, handoff=True)
    launch(utf8, reason="requires US images")
    for contents, reason in (
        (f"{first_entry}\nimport.bin\n", "different regions"),
        (f"{first_entry}\n{first_entry}\n", "same disc number"),
        (f"{first_entry}\nbroken.cue\n", "cannot open"),
        (f"{first_entry}\nabsent.bin\n", "cannot open"),
        (f"{first_entry}\ninvalid.bin\n", "identity"),
        (f"{first_entry}\n", "missing entries"),
    ):
        utf8.write_bytes(contents.encode())
        launch(utf8, region="handoff", saved=guess_other, reason=reason)
    utf8.write_bytes(first_entry.encode() + b"\n\xff.bin\n")
    launch(utf8, reason="invalid UTF-8")
    launch(library / "absent.m3u", reason="cannot open playlist")


def run_discovery_cases(work, exe):
    folder = work / "folder search"
    # Beyond loose discovery's three-level limit, with no disc numbers in the names.
    nested = folder / "collection" / "release" / "images" / "originals"
    nested.mkdir(parents=True)
    first = nested / "opening.cue"
    second = nested / "終幕.bin"
    first.write_text('FILE "opening.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n',
                     encoding="ascii")
    write_image(first.with_suffix(".bin"), 1, "SLUS_006.64")
    write_image(second, 2, "SLUS_006.69")
    japanese_first = nested / "import first.bin"
    japanese = nested / "import.bin"
    write_image(japanese_first, 1, "SLPS_011.60")
    write_image(japanese, 2, "SLPS_011.61")
    invalid = nested / "invalid.bin"
    invalid.write_bytes(bytes(2352))

    def discover(*expected, reason=None, limit=None):
        args = [str(exe), "discover", str(folder)]
        if limit is not None:
            args.append(str(limit))
        result = subprocess.run(args, cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8")
        assert result.returncode == 0, result
        rows = [f"{path}: {region} Disc {disc}" for path, region, disc in expected]
        assert result.stdout.splitlines() == rows, (rows, result)
        if reason:
            assert reason in result.stderr, result

    def entry(path):
        return path.relative_to(folder).as_posix()

    discover()
    for name in ("reversed.M3U", "選択.m3u8"):
        playlist = folder / name
        playlist.write_text(f"{entry(second)}\n{entry(first)}\n", encoding="utf-8")
        discover((first, "US", 1), (second, "US", 2))
        playlist.unlink()

    loose_first = folder / "loose.cue"
    loose_first.write_text('FILE "loose.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n',
                           encoding="ascii")
    write_image(loose_first.with_suffix(".bin"), 1, "SLUS_006.64")
    loose_us = (loose_first, "US", 1)
    discover(loose_us)
    playlist.write_text(f"{entry(japanese)}\n{entry(japanese_first)}\n", encoding="utf-8")
    discover(loose_us, (japanese_first, "JP", 1), (japanese, "JP", 2), limit=3)
    discover(loose_us, limit=2)
    discover(loose_us, limit=1)
    for other, reason in (
        ("", "missing entries"),
        ("absent.bin", "cannot open"),
        (entry(first), "same disc number"),
        (entry(invalid), "identity"),
        (entry(japanese), "different regions"),
    ):
        playlist.write_text(f"{entry(first)}\n{other}\n", encoding="utf-8")
        discover(loose_us, reason=reason)
    playlist.write_text(f"{entry(second)}\n{entry(first)}\n", encoding="utf-8")
    discover(loose_us, (first, "US", 1), (second, "US", 2))
    playlist.write_text(f"{entry(second)}\n{entry(loose_first)}\n", encoding="utf-8")
    discover(loose_us, (second, "US", 2), limit=2)

    playlist.write_text(f"{entry(second)}\n{entry(first)}\n", encoding="utf-8")
    loose = folder / "loose images"
    loose.mkdir()
    loose_second = loose / "encore.bin"
    write_image(loose_second, 2, "SLUS_006.69")
    discover(loose_us, (loose_second, "US", 2))
    playlist.unlink()
    discover(loose_us, (loose_second, "US", 2))


def run_raw_image_cases(work, exe):
    """Raw .iso/.img images: accepted only when sector-aligned with a Xenogears identity."""
    folder = work / "raw images"
    folder.mkdir()

    def discover(*expected, limit=None, reason=None):
        args = [str(exe), "discover", str(folder)]
        if limit is not None:
            args.append(str(limit))
        result = subprocess.run(args, cwd=work, timeout=10, capture_output=True, encoding="utf-8")
        assert result.returncode == 0, result
        rows = [f"{path}: {region} Disc {disc}" for path, region, disc in expected]
        assert result.stdout.splitlines() == rows, (rows, result)
        if reason:
            assert reason in result.stderr, (reason, result)

    first = folder / "opening.iso"
    second = folder / "encore.IMG"
    write_image(first, 1, "SLUS_006.64")
    write_image(second, 2, "SLUS_006.69")
    # A cooked image of 2048-byte sectors, its identity where a cooked sector 23 would be.
    cooked = bytearray(80 * 2048)
    cooked[23 * 2048:23 * 2048 + 14] = b"DS01_XENOGEARS"
    (folder / "cooked.iso").write_bytes(cooked)
    (folder / "one sector.iso").write_bytes(bytes(2048))
    (folder / "wrong.img").write_bytes(bytes(80 * 2352))  # sector-aligned, no identity
    discover((first, "US", 1), (second, "US", 2),
             reason=f"{folder / 'cooked.iso'} is not a raw image of 2352-byte sectors")

    # Beside the CUE/BIN and loose BIN discoveries already supported, in release order, within the limit.
    cue_folder = folder / "cue"
    cue_folder.mkdir()
    japanese_first = cue_folder / "arrival.cue"
    japanese_first.write_text('FILE "arrival.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n',
                              encoding="ascii")
    write_image(japanese_first.with_suffix(".bin"), 1, "SLPS_011.60")
    bin_folder = folder / "bin"
    bin_folder.mkdir()
    japanese = bin_folder / "import.bin"
    write_image(japanese, 2, "SLPS_011.61")
    discover((first, "US", 1), (second, "US", 2), (japanese_first, "JP", 1), (japanese, "JP", 2))
    discover((first, "US", 1), (second, "US", 2), (japanese, "JP", 2), limit=3)
    discover((second, "US", 2), limit=1)  # the first found in name order, as for .bin

    # A raw image with no pair of its own keeps a folder playlist's pair merged in ahead of it.
    other = work / "raw beside playlist"
    nested = other / "collection" / "release" / "images" / "originals"
    nested.mkdir(parents=True)
    cue = nested / "opening.cue"
    cue.write_text('FILE "opening.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n', encoding="ascii")
    write_image(cue.with_suffix(".bin"), 1, "SLUS_006.64")
    encore = nested / "encore.bin"
    write_image(encore, 2, "SLUS_006.69")
    (other / "pair.m3u").write_text(
        f"{encore.relative_to(other).as_posix()}\n{cue.relative_to(other).as_posix()}\n", encoding="utf-8")
    raw_japanese = other / "arrival.img"
    write_image(raw_japanese, 1, "SLPS_011.60")
    folder = other
    discover((cue, "US", 1), (encore, "US", 2), (raw_japanese, "JP", 1))


def main():
    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "sdl3"], text=True))
    with tempfile.TemporaryDirectory(prefix="cd-playlist-", dir=ROOT) as scratch:
        work = Path(scratch)
        exe = work / "playlisttest"
        cc = ["cc", "-std=c11", "-Wall", "-Wextra", "-DPLATFORM_PC", "-I", str(CD.parent),
              "-ffunction-sections", "-fdata-sections"]
        entries = []
        for region in ("US", "JP"):
            obj = work / f"desktop{region}.o"
            subprocess.run([*cc, *flags, f"-DVERSION_{region}", f"-DXG_ENGINE_ENTRY=desktop{region}",
                            f"-DstartKernel=startKernel{region}", "-c", str(CD.parent / "main.c"),
                            "-o", str(obj)], check=True)
            entries.append(str(obj))
        subprocess.run([*cc, *entries,
                        str(CD / "test/playlisttest.c"), str(CD / "setup.c"),
                        str(CD / "verify.c"), str(CD / "disc.c"), str(CD / "drive.c"),
                        str(CD / "swap.c"), *flags, "-Wl,--gc-sections,--wrap=SDL_Init", "-lm", "-o", str(exe)],
                       check=True)
        run_cases(work, exe)
        run_discovery_cases(work, exe)
        run_raw_image_cases(work, exe)
    print("CD playlist: production folder discovery, verification, desktop startup, drive selection and swap checks passed")


if __name__ == "__main__":
    main()
