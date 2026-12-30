#!/usr/bin/env python3
"""Run desktop folder discovery, verification and startup on synthetic images."""

import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile

import l10n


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

    def verify(*args, region="US", code=0, reason=None, expected=(), through_main=False):
        command = ["start", region, "none", "", "--verify-discs"] if through_main else [region]
        result = subprocess.run([str(exe), *command, *map(str, args)], cwd=work, timeout=10,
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
    jp_pair = ((japanese_first, "JP Disc 1"), (japanese, "JP Disc 2"))
    verify(japanese_first, japanese, through_main=True, region="handoff", expected=jp_pair)
    verify(japanese_first, japanese, through_main=True, region="JP", expected=jp_pair)
    verify(japanese_first, japanese, through_main=True, code=1, reason="requires US images")
    for region in ("handoff", "US"):
        verify(first, japanese, region=region, through_main=True, code=1, reason="different regions")
        verify(first, first, region=region, through_main=True, code=1, reason="same disc number")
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
    refuse(f"{first_entry}\nunsupported.iso\n", "expected .cue, raw .bin, .chd or .pbp")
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
               disc=1, reason=None, handoff=False, setup=False):
        result = subprocess.run([str(exe), "setup" if setup else "launch", region, str(saved), mode, str(path)],
                                cwd=work, timeout=10, capture_output=True, encoding="utf-8")
        if reason:
            assert result.returncode == 1 and reason in result.stderr, result
            assert result.stdout.splitlines() == ["startup 0, drive 0"], result
            return
        assert result.returncode == 0, result
        automatic = mode == "auto"
        rows = ["release handoff"] if handoff else []
        if setup:  # its screen has the pair, and what it starts afterwards leaves the command line's disc out
            rows += [f"setup screen {region} 0", f"first {first}", f"other {other}", "command line's disc forgotten",
                     "restart 1"]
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
    # --menu, another engine, Extras > Debug menu. Run main again with the departing engine's request.
    def switch(command, env):
        result = subprocess.run([str(exe), command, "US", str(guess_other), "auto", str(guess_first)],
                                env=env, cwd=work, timeout=10, capture_output=True, encoding="utf-8")
        assert result.returncode == 0, result
        return result.stdout.splitlines()

    sent = switch("switch", os.environ)
    assert sent[-1] == "handed over debug", sent
    received = switch("resume", dict(os.environ, XG_EXTRA_START=sent[-1].split()[-1]))
    assert received.count("prepared debug") == 1, received
    # The inherited choice must yield even to a timed save, or a setup reopened by the new engine.
    unexpected = []
    for command, options, wanted in (
        ("resume", {"XG_LOAD_SAVE": "1.07"}, "prepared save"),
        ("resume", {"XG_LOAD_SAVE": "200:1.07"}, None),
        ("resume", {"XG_SLOWDOWN": "replay.log"}, None),
        ("resume-state", {}, "queued state"),
        ("resume-setup", {}, "setup screen US 0"),
    ):
        rows = switch(command, dict(os.environ, XG_EXTRA_START="debug", **options))
        if "prepared debug" in rows or (wanted and wanted not in rows):
            unexpected.append((command, options, rows[:4]))
    assert not unexpected, unexpected
    guess_entry = guess_first.relative_to(library).as_posix()
    utf8.write_bytes(f"\ufeff# album\r\n\r\n{guess_entry}\r\n{second_entry}".encode())
    launch(utf8, first=guess_first, other=second)
    launch(guess_first.relative_to(work), first=guess_first, other=guess_other)
    launch(first.relative_to(work), saved=guess_other, first=first, other=guess_other)
    # --setup opens on the same discs: a playlist's two, an image and its other disc (of a playlist of the other
    # release's, on what is found beside it).
    launch(utf8, first=guess_first, other=second, setup=True)
    launch(m3u.relative_to(work), saved=saved_first, first=second.relative_to(work), other=first.relative_to(work),
           disc=2, setup=True)
    launch(guess_first.relative_to(work), first=guess_first, other=guess_other, setup=True)
    utf8.write_bytes(b"arrival.bin\nimport.bin\n")
    launch(utf8, saved=second, first=first, other=second, setup=True)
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


def run_start_cases(work, exe):
    folder = work / "first start"
    folder.mkdir()

    def start(*args, region="handoff", request="none", saved="", save="", expected):
        result = subprocess.run([str(exe), "start", region, request, str(saved), *map(str, args)],
                                cwd=folder, timeout=10, capture_output=True, encoding="utf-8",
                                env=dict(os.environ, XG_LOAD_SAVE=save))
        assert result.returncode == 0, result
        rows = result.stdout.splitlines()
        assert rows == expected, (rows, expected)

    jp_start = "JP startup 1, drive 1"
    us_start = "US startup 1, drive 1"
    empty = ["US setup empty", "US startup 1, drive 0"]
    start(expected=empty)
    beside = exe.parent / "beside.bin"
    write_image(beside, 1, "SLPS_011.60")
    start(expected=["release handoff", "JP setup", jp_start])
    beside.unlink()

    jp = folder / "arrival.bin"
    write_image(jp, 1, "SLPS_011.60")
    write_image(folder / "import.bin", 2, "SLPS_011.61")
    start(expected=["release handoff", "JP setup", jp_start])
    start(region="US", expected=empty)
    start(request="new", saved=jp, expected=["release handoff", "JP saved setup_request_seen", "JP setup", jp_start])
    start(request="seen", saved=jp, expected=["release handoff", jp_start])
    start("--netplay", "host", jp, expected=["release handoff", f"JP connect {jp}", jp_start])

    us = folder / "opening.bin"
    write_image(us, 1, "SLUS_006.64")
    write_image(folder / "encore.bin", 2, "SLUS_006.69")
    start(expected=["US setup", us_start])
    start(request="new", saved=us, expected=["US saved setup_request_seen", "US setup", us_start])
    start(region="US", saved=us, save="1.07", expected=[us_start])
    start(region="US", saved=us, save="25:1.07", expected=[us_start])
    start("--extras", us, region="US", expected=["extras", us_start])
    start("--netplay", "host", us, expected=[f"US connect {us}", us_start])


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
    discover((first, "US", 1), (second, "US", 2))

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


def run_raw_beside_cases(work, exe):
    """The other disc beside a chosen raw .iso/.img, found by desktop startup (cdFindImageBeside)
    when no Disc 2 is saved: a raw image of the right region and disc, never a cooked one."""

    def launch(path, region, other):
        result = subprocess.run([str(exe), "launch", region, "", "auto", str(path)], cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8")
        assert result.returncode == 0, result
        assert result.stdout.splitlines()[:3] == ["startup 1, drive 1", f"first {path}", f"other {other}"], result

    boots = {"US": ("SLUS_006.64", "SLUS_006.69"), "JP": ("SLPS_011.60", "SLPS_011.61")}
    for case, (chosen, wanted) in enumerate((("opening.iso", "encore.iso"), ("opening.img", "encore.img"),
                                            ("opening.ISO", "encore.Img"), ("opening.IMG", "encore.iSo"))):
        for region, wrong in (("US", "JP"), ("JP", "US")):
            images = work / f"raw beside {case} {region}" / "images"
            images.mkdir(parents=True)
            first = images / chosen
            write_image(first, 1, boots[region][0])
            # Ahead of it in name order: a cooked Disc 2, the other region's Disc 2 and another Disc 1.
            write_cooked(images / "a cooked.iso", 80)
            write_image(images / "b other region.img", 2, boots[wrong][1])
            write_image(images / "c same disc.iso", 1, boots[region][0])
            second = images / wanted
            write_image(second, 2, boots[region][1])
            launch(first, region, second)

    # Cue sheets still take precedence, and a .bin and an .iso are taken in name order.
    images = work / "raw beside sheets" / "images"
    images.mkdir(parents=True)
    first = images / "opening.iso"
    write_image(first, 1, "SLUS_006.64")
    write_image(images / "a encore.iso", 2, "SLUS_006.69")
    sheet = images / "z encore.cue"
    sheet.write_text('FILE "z encore.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n', encoding="ascii")
    write_image(sheet.with_suffix(".bin"), 2, "SLUS_006.69")
    launch(first, "US", sheet)
    for earlier, later in (("a encore.bin", "b encore.img"), ("a encore.IMG", "b encore.bin")):
        images = work / f"raw beside {earlier}" / "images"
        images.mkdir(parents=True)
        first = images / "opening.img"
        write_image(first, 1, "SLUS_006.64")
        write_image(images / later, 2, "SLUS_006.69")
        write_image(images / earlier, 2, "SLUS_006.69")
        launch(first, "US", images / earlier)


def write_cooked(path, sectors):
    """An original cooked image: 2048-byte user data only, ISO volume descriptor and
    Xenogears identity where a cooked image keeps them."""
    cooked = bytearray(sectors * 2048)
    cooked[16 * 2048:16 * 2048 + 6] = b"\x01CD001"
    cooked[23 * 2048:23 * 2048 + 14] = b"DS01_XENOGEARS"
    path.write_bytes(cooked)


def run_image_diagnostic_cases(work, exe):
    """An explicit image the game cannot use: its name and why, in the player's language."""
    folder = work / "explicit images"
    folder.mkdir()
    cooked = folder / "終幕 cooked.iso"
    write_cooked(cooked, 80)
    aligned = folder / "aligned cooked.img"
    write_cooked(aligned, 147)  # 147 * 2048 == 128 * 2352: the length alone could be raw
    assert aligned.stat().st_size % 2352 == 0
    foreign = folder / "other game.img"
    raw = bytearray(80 * 2352)
    raw[16 * 2352 + 24:16 * 2352 + 30] = b"\x01CD001"  # a readable raw disc, no Xenogears identity
    foreign.write_bytes(raw)
    missing = folder / "absent disc.iso"
    unreadable = folder / "folder.iso"
    unreadable.mkdir()

    def refused(path, language, *wanted, unwanted=()):
        env = dict(os.environ, XG_UI_LANGUAGE=language)
        result = subprocess.run([str(exe), "image", "US", "", "auto", str(path)], cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8", env=env)
        assert result.returncode == 1, result  # as before: the run ends
        assert result.stdout.splitlines() == ["startup 1, drive 0"], result
        line = next((row for row in result.stderr.splitlines() if str(path) in row and "disc setup: " in row
                     and wanted[0] in row), None)
        assert line is not None, (path, language, wanted, result)
        for text in wanted:
            assert text in line, (text, line)
        for text in unwanted:
            assert text not in result.stderr, (text, result)

    english_cooked = ("2048-byte ISO", "movies and cutscenes", "raw CUE/BIN", "2352")
    for path in (cooked, aligned):
        refused(path, "en", *english_cooked, unwanted=("not Xenogears",))
        refused(path, "ja", "2048バイト", "ムービーやイベントシーンの映像と音声", "CUE/BIN",
                unwanted=("2048-byte ISO", "Not a Xenogears disc"))
        refused(path, "fr", "2048 octets", "CUE/BIN", unwanted=("2048-byte ISO",))
    refused(foreign, "en", "Not a Xenogears disc", "CUE or BIN", unwanted=("2048-byte ISO",))
    refused(foreign, "ja", "ゼノギアスのディスクではありません", unwanted=("not Xenogears", "CUE/BIN"))
    for path in (missing, unreadable):
        refused(path, "en", "was left out", "cannot be read",
                unwanted=("not Xenogears", "2048-byte ISO", "CUE/BIN"))
        refused(path, "ja", "は使いません", "読み取れません", unwanted=("ゼノギアスのディスクではありません", "2048バイト"))

    # A cue sheet whose relative FILE names a cooked image: the sheet is named, with the cooked image's reason.
    sheets = folder / "sheets"
    (sheets / "tracks").mkdir(parents=True)
    write_cooked(sheets / "tracks" / "aligned cooked.img", 147)  # takes the sheet's raw track type
    cooked_sheets = []
    for name, file, track in (("終幕 cooked.cue", "../終幕 cooked.iso", "MODE2/2048"),
                              ("aligned cooked.cue", "tracks/aligned cooked.img", "MODE2/2352")):
        sheet = sheets / name
        sheet.write_text(f'FILE "{file}" BINARY\n  TRACK 01 {track}\n    INDEX 01 00:00:00\n', encoding="utf-8")
        cooked_sheets.append(sheet)
    for sheet in cooked_sheets:
        refused(sheet, "en", *english_cooked, unwanted=("not Xenogears",))
        refused(sheet, "ja", "2048バイト", "ムービーやイベントシーンの映像と音声", "CUE/BIN",
                unwanted=("2048-byte ISO", "Not a Xenogears disc"))
        refused(sheet, "fr", "2048 octets", "CUE/BIN", unwanted=("2048-byte ISO",))

    # A sheet naming a foreign or missing image keeps its own reason, never the cooked-image advice.
    for name, file in (("other game.cue", "../other game.img"), ("absent.cue", "absent disc.bin")):
        sheet = sheets / name
        sheet.write_text(f'FILE "{file}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n', encoding="utf-8")
        for language in ("en", "ja"):
            result = subprocess.run([str(exe), "image", "US", "", "auto", str(sheet)], cwd=work, timeout=10,
                                    capture_output=True, encoding="utf-8",
                                    env=dict(os.environ, XG_UI_LANGUAGE=language))
            assert result.returncode == 1, result
            assert result.stdout.splitlines() == ["startup 1, drive 0"], result
            for text in ("movies and cutscenes", "2048バイト", "2048-byte"):
                assert text not in result.stderr, (sheet, text, result)

    # A valid raw image named .iso or .img, or a cue sheet of one, starts as before, with nothing said against it.
    raw_sheet = sheets / "raw disc.cue"
    raw_sheet.write_text('FILE "tracks/raw disc.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n',
                         encoding="utf-8")
    write_image(sheets / "tracks" / "raw disc.bin", 1, "SLUS_006.64")
    raw_other = sheets / "raw other.bin"
    write_image(raw_other, 2, "SLUS_006.69")
    for command in ("launch", "image"):
        result = subprocess.run([str(exe), command, "US", str(raw_other), "auto", str(raw_sheet)], cwd=work,
                                timeout=10, capture_output=True, encoding="utf-8",
                                env=dict(os.environ, XG_UI_LANGUAGE="en"))
        assert result.returncode == 0, result
        assert result.stdout.splitlines()[:3] == ["startup 1, drive 1", f"first {raw_sheet}",
                                                  f"other {raw_other}"], result
        assert "left out" not in result.stderr, result
    for name in ("raw disc.iso", "raw disc.IMG"):
        first = folder / name
        write_image(first, 1, "SLUS_006.64")
        other = folder / f"other {name}"
        write_image(other, 2, "SLUS_006.69")
        for command in ("launch", "image"):
            result = subprocess.run([str(exe), command, "US", str(other), "auto", str(first)], cwd=work,
                                    timeout=10, capture_output=True, encoding="utf-8",
                                    env=dict(os.environ, XG_UI_LANGUAGE="ja"))
            assert result.returncode == 0, result
            assert result.stdout.splitlines()[:3] == ["startup 1, drive 1", f"first {first}", f"other {other}"], result
            assert "left out" not in result.stderr and "使いません" not in result.stderr, result


def catalog_text(language, english):
    """The text the interface shows for an English one: the built-in catalog's, which must have it."""
    if language == "en":
        return english
    entries = l10n.read_po(CD.parent / f"ui/lang/{language}.po")
    text = next((e.msgstr for e in entries if e.key == english and l10n.usable(e) is None), None)
    assert text and text != english, (language, "no translation", english)
    return text


# What a .chd that libchdr does not open is left out with (cd/container.c chdReason), by run_chd_refusal_cases' files.
CHD_REASONS = {
    "damaged.chd": "the .chd cannot be read (it may be damaged or incomplete): copy it again, or make a new one with "
                   "chdman createcd",
    "child.chd": "the .chd was made as the difference from another .chd (its parent) and cannot be used alone: "
                 "make a complete one with chdman createcd",
    "newer.chd": "the .chd is of a version or compression the port does not read: "
                 "make it again with a current chdman createcd",
}


def small_chd(at=0, data=b"", track=b"MODE2_RAW"):
    """A .chd of version 5 (its big-endian header, as libchdr's chd.h lays it out) of one hunk, not compressed and not
    stored, and one track; `data` written over it from `at` on."""
    says = (b"TRACK:1 TYPE:%s SUBTYPE:NONE FRAMES:8 PREGAP:0 PGTYPE:MODE2_RAW PGSUB:NONE POSTGAP:0\0" % track)
    hunk, header = 8 * 2448, 124
    chd = bytearray(struct.pack(">8sII16xQQQII60x", b"MComprHD", header, 5, hunk, header, header + 4, hunk, 2448))
    chd += struct.pack(">I4sIQ", 0, b"CHT2", len(says), 0) + says  # the hunk's place (none), then the track's entry
    chd[at:at + len(data)] = data
    return bytes(chd)


def run_chd_refusal_cases(work, exe):
    """The .chd files the folder search leaves out, each with its reason in every language of the catalogs; one with a
    track number keeps the technical detail in the reader's log."""
    folder = work / "searched chds"
    folder.mkdir()
    files = {
        "damaged.chd": small_chd(40, struct.pack(">Q", 1 << 20)),  # its map past the file's end
        "child.chd": small_chd(104, b"\x01"),  # its parent's SHA-1
        "newer.chd": small_chd(12, struct.pack(">I", 6)),  # its version
        "track.chd": small_chd(track=b"MODE9"),
    }
    for name, chd in files.items():
        (folder / name).write_bytes(chd)
    for language in ("en", *sorted(po.stem for po in (CD.parent / "ui/lang").glob("*.po"))):
        result = subprocess.run([str(exe), "miniatures", str(folder)], cwd=work, timeout=10, capture_output=True,
                                encoding="utf-8", env=dict(os.environ, XG_UI_LANGUAGE=language))
        assert result.returncode == 0 and not result.stdout, result
        lines = sorted(row for row in result.stderr.splitlines() if row.startswith("disc setup: "))
        reasons = {name: catalog_text(language, reason) for name, reason in CHD_REASONS.items()}
        reasons["track.chd"] = catalog_text(language, "Cannot read the tracks in this CHD. Make a raw BIN image from your disc.")
        wanted = sorted(f"disc setup: {folder / name}: {reason}" for name, reason in reasons.items())
        assert lines == wanted, (language, wanted, lines)


def run_scan_reads(work, exe):
    """Count file opens and directory listings, including the reader's case corrections."""
    def scan(folder):
        result = subprocess.run([str(exe), "reads", str(folder)], cwd=work, timeout=60, check=True,
                                capture_output=True, text=True, env=dict(os.environ, XG_UI_LANGUAGE="en"))
        counts, *found = result.stdout.splitlines()
        print(folder.name, "opens, sheets, listings, shown, extra:", counts)
        return tuple(map(int, counts.split())), found, result.stderr.splitlines()

    # Each oversized file is one byte short of a whole sector. A real disc sorts after them.
    loose = work / "loose"
    loose.mkdir()
    for i in range(1000):
        with (loose / f"{i:04}.iso").open("wb") as f:
            f.truncate(50000 * 2048 - 1)
    late = loose / "last.bin"
    write_image(late, 2, "SLUS_006.69")
    (opens, _, _, shown, more), found, messages = scan(loose)
    assert found == [f"{late}: US Disc 2"] and (shown, more) == (8, 992)

    # Whole sectors require a probe, even beyond the eighth warning. Reuse that open file.
    aligned = work / "aligned"
    aligned.mkdir()
    for i in range(32):
        with (aligned / f"{i:02}.bin").open("wb") as f:
            f.truncate(50000 * 2352)
    partner = aligned / "last.iso"
    write_image(partner, 2, "SLUS_006.69")
    (probes, _, _, shown, more), found, _ = scan(aligned)
    assert found == [f"{partner}: US Disc 2"] and (shown, more) == (8, 24)

    # Nine FILE lines per failed sheet, each resolved by a case-insensitive directory lookup.
    library = work / "sheets"
    library.mkdir()
    for i in range(100):
        files = []
        for j in range(9):
            stem = f"{i:03}-{j}"
            (library / (stem + ".bin")).write_bytes(bytes(2352))
            files.append(f'FILE "{stem}.BIN" BINARY\nTRACK {j+1:02} MODE2/2352\nINDEX 01 00:00:00\n')
        (library / f"{i:03}.cue").write_text("".join(files))
    (_, sheets, listings, listed, extra), discs, warnings = scan(library)
    assert not discs and (listed, extra) == (8, 92)

    # One readable sheet with tracks below it, one unreadable sheet and a genuinely loose disc.
    mixed = work / "subfolder"
    tracks = mixed / "tracks"
    tracks.mkdir(parents=True)
    (mixed / "locked.cue").touch()
    sheet = mixed / "game.cue"
    sheet.write_text('FILE "tracks/DATA.BIN" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n'
                     'FILE "tracks/audio.bin" BINARY\nTRACK 02 AUDIO\nINDEX 01 00:00:00\n')
    write_image(tracks / "data.bin", 1, "SLUS_006.64")
    with (tracks / "audio.bin").open("wb") as f:
        f.truncate(50000 * 2352)
    second = tracks / "extra.img"
    write_image(second, 2, "SLUS_006.69")
    _, names, refused = scan(mixed)
    problems = []
    if probes > 33 + 8:
        problems.append(("repeated raw probes", probes))
    if opens > 8 * 2 + 1 or len(messages) != 8:
        problems.append(("refusals past the limit", opens, len(messages)))
    if sheets != 100 or listings > 903 or len(warnings) != 8:
        problems.append(("repeated sheets", sheets, listings, len(warnings)))
    if names != [f"{sheet}: US Disc 1", f"{second}: US Disc 2"] or any("audio.bin" in row for row in refused):
        problems.append(("sheet tracks treated as loose images", names, refused))
    if not any("locked.cue" in row and "cannot be read" in row for row in refused):
        problems.append(("unreadable sheet", refused))
    assert not problems, problems


def run_mixed_folder(work, exe):
    """One cue, its track, a loose partner and bad images on both sides of the scan's size limit."""
    folder = work / "mixed" / "discs"
    folder.mkdir(parents=True)
    cue = folder / "opening.cue"
    cue.write_text('FILE "OPENING.ISO" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n', encoding="ascii")
    write_image(folder / "opening.iso", 1, "SLUS_006.64")
    second = folder / "ending.IMG"
    write_image(second, 2, "SLUS_006.69")
    for name, length in (("tiny.img", 99_999_999), ("broken.bin", 100_000_000), ("lost.iso", 100_000_001)):
        path = folder / name
        write_cooked(path, 80)
        with path.open("r+b") as f:
            f.truncate(length)
    for language in ("ja", "en"):
        result = subprocess.run([str(exe), "discover", str(folder)], cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8", env=dict(os.environ, XG_UI_LANGUAGE=language))
        assert result.returncode == 0, result
        assert result.stdout.splitlines() == [f"{cue}: US Disc 1", f"{second}: US Disc 2"], result
        lines = result.stderr.splitlines()
        assert len(lines) == 2 and all(("2048バイト" if language == "ja" else "2048-byte") in line
                                      and "2352" in line and "CUE/BIN" in line for line in lines), result
        for name in ("broken.bin", "lost.iso"):
            assert sum(name in line for line in lines) == 1, result
        assert "tiny.img" not in result.stderr, result


def run_discovery_refusal_cases(work, exe):
    """The folder search's .iso/.img and .chd/.pbp it leaves out: their names and why, in the player's language."""
    folder = work / "searched images"
    nested = folder / "release"
    nested.mkdir(parents=True)
    cooked = nested / "終幕 cooked.iso"
    write_cooked(cooked, 80)
    foreign = folder / "other game.img"
    raw = bytearray(80 * 2352)
    raw[16 * 2352 + 24:16 * 2352 + 30] = b"\x01CD001"  # a readable raw disc, no Xenogears identity
    foreign.write_bytes(raw)
    valid = folder / "raw disc.iso"
    write_image(valid, 1, "SLUS_006.64")
    damaged = folder / "damaged raw.IMG"  # Xenogears by its identity, refused for its missing file table
    raw = bytearray(80 * 2352)
    raw[15::2352] = b"\x02" * 80
    raw[23 * 2352 + 24:23 * 2352 + 38] = b"DS01_XENOGEARS"
    damaged.write_bytes(raw)
    (folder / "unrelated.bin").write_bytes(bytes(80 * 2352))
    # A separate .iso beside a sheet is examined too.
    sheet = folder / "sheet"
    sheet.mkdir()
    cue = sheet / "encore.cue"
    cue.write_text('FILE "encore.bin" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n', encoding="ascii")
    write_image(cue.with_suffix(".bin"), 2, "SLUS_006.69")
    beside_cue = sheet / "beside cue.iso"
    write_cooked(beside_cue, 80)
    # Containers their reader refuses: no disc in the .pbp; a table of contents that does not read, as a PlayStation
    # Store copy's; and a .chd of its first word alone, so of version 0.
    empty = folder / "空 empty.pbp"
    empty.write_bytes(b"\0PBP" + bytes(4092))
    store = folder / "store copy.pbp"
    pbp = bytearray(0x28 + 0x100000 + 1)
    pbp[:4] = b"\0PBP"
    struct.pack_into("<I", pbp, 0x24, 0x28)
    pbp[0x28:0x28 + 12] = b"PSISOIMG0000"
    pbp[0x28 + 0x800:0x28 + 0x800 + 0x3FC] = b"\xff" * 0x3FC
    store.write_bytes(pbp)
    header = folder / "header.chd"
    header.write_bytes(b"MComprHD" + bytes(4088))
    refused = {
        empty: "the .pbp holds no PlayStation disc",
        store: "the .pbp's disc is encrypted (a PlayStation Store copy) or damaged: "
               "make a .cue/.bin image of your disc instead",
        header: CHD_REASONS["newer.chd"],
    }

    def discover(language):
        env = dict(os.environ, XG_UI_LANGUAGE=language)
        result = subprocess.run([str(exe), "miniatures", str(folder)], cwd=work, timeout=10,
                                capture_output=True, encoding="utf-8", env=env)
        assert result.returncode == 0, result
        assert result.stdout.splitlines() == [f"{valid}: US Disc 1", f"{cue}: US Disc 2"], result
        lines = [row for row in result.stderr.splitlines() if row.startswith("disc setup: ")]
        for quiet in (valid, cue, cue.with_suffix(".bin")):
            assert not any(str(quiet) in row for row in lines), (quiet, result)
        found = {}
        for path in (cooked, foreign, damaged, beside_cue, folder / "unrelated.bin", *refused):
            rows = [row for row in lines if str(path) in row]
            assert len(rows) == 1, (path, language, result)
            found[path] = rows[0]
        assert len(lines) == 8, result
        # A container reader's reason, whole and without the path said twice, in the player's language.
        for path, reason in refused.items():
            wanted = f"disc setup: {path}: {catalog_text(language, reason)}"
            assert found[path] == wanted, (language, wanted, found[path])
        # The verifier's own reason, in the player's language; never that it is another game's.
        wanted = catalog_text(language, "Cannot read SYSTEM.CNF from the ISO directory. "
                                        "The image is incomplete or malformed.")
        assert found[damaged] == f"disc setup: {damaged}: {wanted}", (language, wanted, found[damaged])
        assert "not Xenogears" not in found[damaged] and "ゼノギアスのディスクではありません" not in found[damaged], found[damaged]
        return found[cooked], found[foreign]

    english_cooked = ("2048-byte ISO", "movies and cutscenes", "raw CUE/BIN", "2352")
    cooked_line, foreign_line = discover("en")
    for text in english_cooked:
        assert text in cooked_line, (text, cooked_line)
    assert "not Xenogears" not in cooked_line, cooked_line
    assert "Not a Xenogears disc" in foreign_line and "CUE or BIN" in foreign_line, foreign_line
    assert "CUE/BIN" not in foreign_line, foreign_line
    cooked_line, foreign_line = discover("ja")
    for text in ("2048バイト", "ムービーやイベントシーンの映像と音声", "CUE/BIN"):
        assert text in cooked_line, (text, cooked_line)
    assert "2048-byte ISO" not in cooked_line, cooked_line
    assert "ゼノギアスのディスクではありません" in foreign_line and "not Xenogears" not in foreign_line, foreign_line
    cooked_line, foreign_line = discover("fr")
    for text in ("2048 octets", "CUE/BIN"):
        assert text in cooked_line, (text, cooked_line)
    assert "disque de Xenogears" in foreign_line and "not Xenogears" not in foreign_line, foreign_line


def run_window_cases(work, exe):
    """No window can be made: without a Vulkan driver the player reads why, on screen and in the log."""
    disc = work / "no window.bin"
    write_image(disc, 1, "SLUS_006.64")

    def start(vulkan, headless):
        result = subprocess.run([str(exe), "window", vulkan, headless, str(disc)], capture_output=True, text=True,
                                env={**os.environ, "SDL_VIDEODRIVER": "dummy"})
        why = "SDL_Init: test SDL failure" if vulkan == "sdl" else "SDL_CreateWindow: no window on this PC"
        assert why in result.stderr, result
        return result

    init = start("sdl", "0")
    assert init.returncode == 1 and not init.stdout, init
    shown = start("none", "0")
    assert shown.returncode == 3 and shown.stdout == "message box: translated reason\n", shown
    assert "xenogears: English reason" in shown.stderr, shown
    unattended = start("none", "1")
    assert unattended.returncode == 3 and not unattended.stdout, unattended
    assert "xenogears: English reason" in unattended.stderr, unattended
    other = start("driver", "0")  # Vulkan is there: another fault, which the log names
    assert other.returncode == 1 and not other.stdout and "reason" not in other.stderr, other


def build_l10n(work, flags):
    """The port's own interface-language lookup and built-in catalogs, as the game links them."""
    gen = work / "gen"
    gen.mkdir()
    subprocess.run(["python3", str(ROOT / "tools/l10n.py"), "embed", str(gen / "l10n_catalogs.h"),
                    *map(str, sorted((CD.parent / "ui/lang").glob("*.po")))], check=True)
    skin = work / "skin.cpp"
    skin.write_text("namespace skin { bool native() { return true; } }\n", encoding="ascii")
    objects = []
    for source in (CD.parent / "ui/l10n.cpp", skin):
        obj = work / f"{source.stem}.o"
        subprocess.run(["c++", "-std=c++17", "-DPLATFORM_PC", "-I", str(CD.parent), "-I", str(CD.parent / "ui"),
                        "-I", str(gen), *flags, "-c", str(source), "-o", str(obj)], check=True)
        objects.append(str(obj))
    return objects


def build_containers(work):
    """The .chd and .pbp readers' libraries (port/CMakeLists.txt XG_CHDR_SOURCES, puff), as vendored: no warnings."""
    third = CD.parent.parent / "third_party"
    chdr = third / "libchdr"
    sources = [third / "puff/puff.c", third / "rcheevos/src/rhash/md5.c",
               *sorted((chdr / "src").glob("*.c")), chdr / "deps/lzma-26.02/src/LzmaDec.c",
               chdr / "deps/miniz-3.1.2/miniz.c", chdr / "deps/zstd-1.6.0/zstddeclib.c"]
    objects = []
    for source in sources:
        obj = work / f"lib-{source.stem}.o"
        subprocess.run(["cc", "-O1", "-w", "-ffunction-sections", "-fdata-sections", "-DMINIZ_NO_ARCHIVE_APIS",
                        "-DMINIZ_NO_DEFLATE_APIS", "-DMINIZ_NO_STDIO", "-DMINIZ_NO_TIME", "-c", str(source),
                        "-o", str(obj)], check=True)
        objects.append(str(obj))
    return objects



def run_android_reader(work, cc, entries, flags):
    """Compile the loader's disc reader on Linux, without the Android lifecycle or JNI."""
    loader = (ROOT / "port/android/loader/xgloader.c").read_text(encoding="utf-8")
    reader = loader[loader.index("#define SECTOR 2352"):loader.index("/* ---- the game library")]
    harness = work / "loader.c"
    harness.write_text(r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cd/cd_internal.h"
""" + reader + r"""
int main(int argc, char** argv) {
    assert(argc == 5);
    char arg[100], list[100] = "", key[40];
    for (int i = 1; i < argc; i++) {
        FILE* f = fopen(argv[i], "rb");
        assert(f);
        int fd = fileno(f);
        snprintf(arg, sizeof arg, "%d:%s", fd, argv[i]);
        addImage(arg);
        giveImage(fd, arg);
        snprintf(key, sizeof key, "XG_ANDROID_NAME_%d", fd);
        assert(!strcmp(getenv(key), argv[i]));
        size_t at = strlen(list);
        snprintf(list + at, sizeof list - at, "%s%d", at ? "," : "", fd);
    }
    assert(imageCount == 3 && imageFor(0, 1) && imageFor(0, 2) && imageFor(1, 1) && !imageFor(1, 2));
    assert(givenCount == 4 && !strcmp(givenList, list));
    unreadableImage("gone.iso");
    giveImage(-1, "99:denied.bin");
    assert(!strcmp(givenList + strlen(list), ",-5,-6"));
    assert(!strcmp(getenv("XG_ANDROID_NAME_-5"), "gone.iso"));
    assert(!strcmp(getenv("XG_ANDROID_NAME_-6"), "denied.bin"));
    return 0;
}
""", encoding="utf-8")
    exe = work / "reader"
    subprocess.run([*cc, "-Wno-unused-function", "-Wno-unused-variable", str(harness), str(CD / "container.c"),
                    *entries, *flags, "-Wl,--gc-sections", "-lm", "-lstdc++", "-o", str(exe)], check=True)
    folder = work / "android"
    folder.mkdir()
    write_image(folder / "one.iso", 1, "SLUS_006.64")
    write_image(folder / "two.img", 2, "SLUS_006.69")
    write_image(folder / "jp.iso", 1, "SLPS_011.60")
    raw = bytearray((folder / "jp.iso").read_bytes())
    (folder / "jp.iso").write_bytes(b"".join(raw[i+24:i+2072] for i in range(0, len(raw), 2352)))
    raw[44 * 2352 + 24] = 32  # Truncated record. Its name no longer belongs to the record.
    (folder / "short.bin").write_bytes(raw)
    subprocess.run([str(exe), "one.iso", "two.img", "jp.iso", "short.bin"], cwd=folder, check=True)


def main():
    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "sdl3"], text=True))
    with tempfile.TemporaryDirectory(prefix="cd-playlist-", dir=ROOT) as scratch:
        work = Path(scratch)
        exe = work / "app" / "playlisttest"
        exe.parent.mkdir()  # Keep the executable's discovery folder separate from the working directory.
        # (main.c's own headers name one of the game's: card/party.h, main/game_state.h)
        cc = ["cc", "-std=c11", "-Wall", "-Wextra", "-DPLATFORM_PC", "-I", str(CD.parent),
              "-I", str(ROOT / "include"), "-ffunction-sections", "-fdata-sections"]
        entries = build_containers(work)
        if Path("/proc/self/fd").is_dir():
            run_android_reader(work, cc, entries, flags)
        entries += build_l10n(work, flags)
        for region in ("US", "JP"):
            obj = work / f"desktop{region}.o"
            subprocess.run([*cc, *flags, f"-DVERSION_{region}", f"-DXG_ENGINE_ENTRY=desktop{region}",
                            f"-DstartKernel=startKernel{region}", "-c", str(CD.parent / "main.c"),
                            "-o", str(obj)], check=True)
            entries.append(str(obj))
        subprocess.run([*cc, *entries,
                        str(CD / "test/playlisttest.c"), str(CD / "setup.c"),
                        str(CD / "verify.c"), str(CD / "disc.c"), str(CD / "container.c"), str(CD / "drive.c"),
                        str(CD / "swap.c"), *flags, "-Wl,--gc-sections,--wrap=SDL_Init"
                        ",--wrap=SDL_Vulkan_LoadLibrary,--wrap=SDL_ShowSimpleMessageBox"
                        ",--wrap=fopen,--wrap=fopen64,--wrap=SDL_EnumerateDirectory", "-lm", "-lstdc++",
                        "-o", str(exe)],
                       check=True)
        run_scan_reads(work, exe)
        run_mixed_folder(work, exe)
        run_start_cases(work, exe)
        run_cases(work, exe)
        run_discovery_cases(work, exe)
        run_raw_image_cases(work, exe)
        run_raw_beside_cases(work, exe)
        run_image_diagnostic_cases(work, exe)
        run_discovery_refusal_cases(work, exe)
        run_chd_refusal_cases(work, exe)
        run_window_cases(work, exe)
    print("CD playlist: production folder discovery, verification, desktop startup, drive selection and swap checks passed")


if __name__ == "__main__":
    main()
