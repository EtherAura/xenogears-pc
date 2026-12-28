#!/usr/bin/env python3
"""The release version: its one definition, which every packaging helper and release check reads.

    python packaging/release_version.py check VERSION         exit 0 for a release's version, 1 otherwise
    python packaging/release_version.py tag TAG               the version of a release tag (v<version>)
    python packaging/release_version.py legacy VERSION        the form the older updaters read
    python packaging/release_version.py android-code VERSION  the Android app's versionCode

A release is named by its tag, v<version>, and a version has one of two forms:

  YYYY.MM.N     the releases up to November 2026's counter 40 (LAST_COUNTER): month 01-12, N a
                whole number from 0 without leading zeros, that month's count of releases.
  YYYY.MM.DD.R  the releases from 1 December 2026 on (FIRST_DAY): DD a day of that month as the
                calendar has it (two digits), R that day's release, 0 through 99, without a
                leading zero.

YYYY is 2000 through 2099, every digit is ASCII, and no version is longer than 15 characters
(the room a save state's header has for it). Every YYYY.MM.DD.R comes after every YYYY.MM.N.

The updaters released before the day form read YYYY.MM.N only, and to them an update manifest
whose version= line is anything else is no answer at all. So a day release also has a legacy
form, YYYY.MM.N with N = DD * 100 + R (day 1's release 0 is N 100, day 31's release 99 is N
3199), which comes after every earlier release in their order too. release_lines() is what the
update manifest and the release.txt of each package those updaters unpack (the Linux tarball and
the Windows zip) say: version= the legacy form, for them, and release= the version itself, which
the later updaters read instead (port/src/system/release.h). A YYYY.MM.N release is its own
legacy form and has no release= line.

The same rules are written again where Python is not at hand: the game's reader
(port/src/system/release.c), the CMake package (port/cmake/deb.cmake) and the tag checks of the
release workflows (.github/workflows/release-source.yml in both repositories, plus
disc-free-build.yml and winget.yml in the port's repository). The development repository
runs one table of versions through each of them and through this file, and fails on any
disagreement. Standard library only.
"""
from __future__ import annotations

import calendar
import re
import sys
from typing import NamedTuple

LAST_COUNTER = (2026, 11, 40)  # the last YYYY.MM.N release: year, month, N
FIRST_DAY = (2026, 12, 1)  # the day of the first YYYY.MM.DD.R release: year, month, day
RELEASES_A_DAY = 100  # R is 0 through 99
LENGTH_MAX = 15  # characters: a save state header's room for the version
NSIS_PART_MAX = 0xFFFF  # each part of a Windows setup's version (VIProductVersion) is a 16-bit number
ANDROID_COUNTER_MAX = 999  # a YYYY.MM.N versionCode (YYYYMMNNN) keeps three digits for N

# ASCII digits only ([0-9], not \d, which takes every script's digits).
COUNTER = re.compile(r"(20[0-9]{2})\.(0[1-9]|1[0-2])\.(0|[1-9][0-9]*)")
DAY = re.compile(r"(20[0-9]{2})\.(0[1-9]|1[0-2])\.(0[1-9]|[12][0-9]|3[01])\.(0|[1-9][0-9]?)")


def _rule(v: str) -> str:
    return (f"{v}YYYY.MM.N (through November 2026's counter 40; month 01-12, N a whole number from 0) or "
            f"{v}YYYY.MM.DD.R (from 1 December 2026; a real day, R a whole number from 0 through 99)")


RULE, TAG_RULE = _rule(""), _rule("v")  # for messages: what a version, and a tag, must be


class Version(NamedTuple):
    year: int
    month: int
    counter: int | None  # YYYY.MM.N's N
    day: int | None  # YYYY.MM.DD.R's DD
    release: int | None  # and its R


def shape(text: object) -> Version | None:
    """The parts of text written in either form, by its pattern alone: no calendar, no change-over and no length
    rule. What a name that looks like a release's has (the state corpora's made-up stand-ins too)."""
    if not isinstance(text, str):
        return None
    m = COUNTER.fullmatch(text)
    if m:
        return Version(int(m[1]), int(m[2]), int(m[3]), None, None)
    m = DAY.fullmatch(text)
    if m:
        return Version(int(m[1]), int(m[2]), None, int(m[3]), int(m[4]))
    return None


def parse(version: object) -> Version | None:
    """The parts of a release's version, every rule kept; None for anything else."""
    if not isinstance(version, str) or len(version) > LENGTH_MAX:
        return None
    v = shape(version)
    if v is None:
        return None
    if v.counter is not None:
        return v if (v.year, v.month, v.counter) <= LAST_COUNTER else None
    if v.day > calendar.monthrange(v.year, v.month)[1] or (v.year, v.month, v.day) < FIRST_DAY:
        return None
    return v


def valid(version: object) -> bool:
    """True for a release's version (the tag without its v)."""
    return parse(version) is not None


def version_of_tag(tag: object) -> str | None:
    """The version of a release tag, v<version>; None when tag is not one."""
    if isinstance(tag, str) and tag.startswith("v") and valid(tag[1:]):
        return tag[1:]
    return None


def _need(version: object) -> Version:
    v = parse(version)
    if v is None:
        raise ValueError(f"version {version!r} is not {RULE}")
    return v


def legacy(version: str) -> str:
    """The version as the older updaters read it: YYYY.MM.N itself, a day release as YYYY.MM.(DD * 100 + R)."""
    v = _need(version)
    if v.counter is not None:
        return version
    return f"{v.year}.{v.month:02d}.{v.day * RELEASES_A_DAY + v.release}"


def release_lines(version: str) -> list[str]:
    """The lines that name the release in the update manifest and in the release.txt of the tarball and the zip:
    version= in the form every updater reads, then for a day release release= the version itself."""
    old = legacy(version)
    return [f"version={old}"] if old == version else [f"version={old}", f"release={version}"]


def android_code(version: str) -> int:
    """The Android app's versionCode, which grows with every release: YYYYMMNNN, then YYYYMMDDRR."""
    v = _need(version)
    if v.counter is None:
        return v.year * 1000000 + v.month * 10000 + v.day * 100 + v.release
    if v.counter > ANDROID_COUNTER_MAX:
        raise ValueError(f"version {version!r}: N is above {ANDROID_COUNTER_MAX}, too large for its versionCode")
    return v.year * 100000 + v.month * 1000 + v.counter


def nsis_version(version: str) -> str:
    """The Windows setup's four-part version (VIProductVersion, 16 bits a part): YYYY.M.N.0, then YYYY.M.D.R."""
    v = _need(version)
    if v.counter is None:
        return f"{v.year}.{v.month}.{v.day}.{v.release}"
    if v.counter > NSIS_PART_MAX:
        raise ValueError(f"version {version!r}: N is above {NSIS_PART_MAX}, too large for NSIS's 16-bit version parts")
    return f"{v.year}.{v.month}.{v.counter}.0"


def order(version: str) -> tuple[int, int, int, int]:
    """A sort key that puts releases in the order they came out."""
    v = _need(version)
    if v.counter is not None:
        return (v.year, v.month, 0, v.counter)
    return (v.year, v.month, v.day, v.release)


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    commands = ("check", "tag", "legacy", "android-code")
    if len(args) != 2 or args[0] not in commands:
        print(f"usage: release_version.py {{{','.join(commands)}}} VERSION_OR_TAG", file=sys.stderr)
        return 2
    command, text = args
    try:
        if command == "check":
            if not valid(text):
                raise ValueError(f"version {text!r} is not {RULE}")
        elif command == "tag":
            version = version_of_tag(text)
            if version is None:
                raise ValueError(f"release tag {text!r} is not {TAG_RULE}")
            print(version)
        elif command == "legacy":
            print(legacy(text))
        else:
            print(android_code(text))
    except ValueError as error:
        print(f"release_version: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
