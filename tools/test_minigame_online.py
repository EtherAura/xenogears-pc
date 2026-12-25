#!/usr/bin/env python3
"""Play the minigames online on a player's US Disc 1: two instances of one build on this machine, a host
and a joiner over loopback, each with its own pad script. The card game from the command line: a game to
its end, the same on both sides at every vblank, Rematch, a second game, Leave. As the menu asks: each
side's own game kept, and back as it was after Leave. A game ended on one side alone is found at that
vblank; a player who quits ends the other's session. Rock-paper-scissors, the metronome, Merry Go Pop and
Whose Balloons: a match to its end, in step. The card game with a card player's look for the host and a
character of the joiner's own. The port's COM, the same on both machines: on the host's side of the
metronome and of the card table, as Merry Go Pop's second character, and on both sides of Whose Balloons."""

import argparse
import re
import socket
import subprocess
import threading
import time
from pathlib import Path

import statecheck
import xgrun

# Pad words: Cross 0040 (confirm), Triangle 0010 and L1 0004 (the right and the left pile), Select 0100,
# Down 4000, Left 8000, Right 2000. A session's vblanks count from its own start.
# Player 1 (the host): "Start!" waits for a confirm, one every 50 vblanks until play has begun.
START = "".join(f"{v} 0040\n{v + 6} 0000\n" for v in range(300, 2701, 50))
# Player 2 (the joiner): two taps to the left (one card each), a card to the right pile, a draw on its
# empty place, then a held Right along the row.
PLAYER2 = ("2000 8000\n2004 0000\n2040 8000\n2044 0000\n2080 0010\n2084 0000\n2160 0004\n2164 0000\n"
           "2220 2000\n2300 0000\n")
END = "2800:1"  # the first game's end, asked on both sides: over by 3560, where the prompt opens
# Rematch: each player's confirm on the prompt's first choice. The second game starts at once; player 1
# takes its "Start!" as before, then leaves it by Select ("Really quit?": Down to Yes, confirm; the
# question takes its presses a moment after it opens), which ends it with no result by 6770.
REMATCH1 = "3700 0040\n3706 0000\n"
REMATCH2 = "3760 0040\n3766 0000\n"
SECOND = ("".join(f"{v} 0040\n{v + 6} 0000\n" for v in range(4100, 6401, 50)) +
          "6600 0100\n6606 0000\n6700 4000\n6706 0000\n6760 0040\n6766 0000\n")
LEAVE_SECOND = "6900 2000\n6906 0000\n6960 0040\n6966 0000\n"  # player 2: Right to Leave, confirm
LEAVE_FIRST = "3700 2000\n3706 0000\n3760 0040\n3766 0000\n"
# A loaded game for each side to keep: Fei and Citan in the Lahan house, 777 G.
KEPT = dict(XG_FIELD="7", XG_PARTY="0,2", XG_GAMESTATE="0x1924:4=777")
# Rock-paper-scissors: player 1's confirms answer the husband's lines; from 800 to 4700 each player also
# taps a direction every 30 vblanks, which is a throw while the choice is up (Up rock, Left scissors). The
# fifth throw is won by 5120; a confirm of player 1's that reaches the prompt chooses Rematch, and player
# 2's Leave (Right, confirm) ends the session.
RPS_TALK = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(300, 5601, 30))
RPS_LEAVE = "5900 2000\n5906 0000\n5960 0040\n5966 0000\n"
# The metronome: player 1's confirms answer the bank's first talk, and the arm swings from 519. The press
# at 538 is made with the arm at step 12, which stops it in the middle (a hit); then each player presses
# confirm every 40 vblanks, player 2 20 after player 1: the player whose stop is next lets the arm swing on
# and stops it. Player 1's second stop is a miss, and so is player 2's first: over by 1040, 1-0. Player 1's
# confirm on the prompt is Rematch, player 2's Right and confirm Leave.
METRONOME_TALK = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(300, 511, 30)) + "538 0040\n542 0000\n"
METRONOME_REMATCH = "1150 0040\n1156 0000\n"
METRONOME_LEAVE = "1200 2000\n1206 0000\n1260 0040\n1266 0000\n"
# Merry Go Pop on Hard: player 1's confirms take the barker's opening words; from 800 Up and Left walk
# player 1's character into the path of one low balloon, and Up and Right walk player 2's into another's,
# where it jumps (Triangle) every 60 vblanks. Player 1's confirms from 4600 take the barker's last words (over by
# 5130) and, on the prompt, Rematch; player 2's Right and confirm take Leave.
POP_PLAYER1 = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(100, 701, 30)) +
               "800 1000\n844 0000\n850 8000\n870 0000\n" +
               "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(4600, 5201, 30)))
POP_PLAYER2 = ("800 1000\n844 0000\n850 2000\n892 0000\n" +
               "".join(f"{v} 0010\n{v + 4} 0000\n" for v in range(1000, 4001, 60)) +
               "5400 2000\n5406 0000\n5460 0040\n5466 0000\n")

# Whose Balloons on Easy: player 1's confirms take the barker's opening words. Player 2's Elly walks Left
# under a balloon and jumps into it (2148), then Up and Left to that balloon's child, whom her confirms
# (from 2686) give it back. Player 1's Fei walks Right and Up under another and jumps into it (3316). The
# end is asked at 3700 on both sides; player 1's confirms from 3800 take the barker's last words (over by
# 4650), and player 2's Right and confirm take Leave.
BALLOONS_END = "3700:1"
BALLOONS_PLAYER1 = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(100, 1001, 30)) +
                    "3230 2000\n3276 0000\n3278 1000\n3309 0000\n3316 0010\n3322 0000\n" +
                    "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(3800, 4641, 30)))
BALLOONS_PLAYER2 = ("2090 8000\n2147 0000\n2148 0010\n2154 0000\n2600 1000\n2614 0000\n2616 8000\n2680 0000\n" +
                    "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(2686, 2801, 8)) +
                    "4900 2000\n4904 0000\n4960 0040\n4964 0000\n")


def throws(word, at):
    """A tap of a direction every 30 vblanks, between the confirms."""
    return "".join(f"{v + at} {word}\n{v + at + 4} 0000\n" for v in range(800, 4671, 30))


def presses(first, last):
    """A confirm every 40 vblanks."""
    return "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(first, last + 1, 40))


def merged(script):
    """A pad script's lines in the order of their vblanks (two series as one)."""
    return "".join(sorted(script.splitlines(keepends=True), key=lambda line: int(line.split()[0])))


def free_port():
    """A UDP port nothing holds now."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="US build directory (either engine)")
    parser.add_argument("output", type=Path, help="fresh directory for inputs, logs and private cards")
    args = parser.parse_args()
    build, output = args.build.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    command = statecheck.executable(build)[0]
    disc = str(statecheck.ROOT / statecheck.DISCS["us1"])

    def start(dest, pad, quit_at, env, words):
        """One instance, started: its folder, pad script, last vblank, environment and arguments."""
        dest.mkdir(parents=True)
        for name in ("frames", "cards"):
            (dest / name).mkdir()
        (dest / "pad").write_text("0 0000\n" + pad, encoding="ascii")
        e = xgrun.game_env(dest, quit_at, XG_DUMP_FRAMES=str(dest / "frames"), XG_PAD_SCRIPT=str(dest / "pad"),
                           XG_PACK_DIR="none", XG_ARENA_LOG="1", XG_NETPLAY_STATUS="1",
                           XG_NETPLAY_HASH_LOG=str(dest / "hash.log"),
                           XG_DUMP_RANGE=f"{quit_at - 300}-{quit_at - 300}/1")  # (one picture: the logs are read)
        e.update(env)
        log = open(dest / "port.log", "w")
        return subprocess.Popen(["nice", "-n", "19", "ionice", "-c3", "timeout", "-s", "INT", "-k", "30", "900",
                                 *command, *words, disc], env=e, stdout=log, stderr=subprocess.STDOUT, cwd=dest)

    def lines(dest):
        return [line for line in (dest / "port.log").read_text(errors="replace").splitlines()
                if line.startswith(("arena: ", "XGNP "))]

    def pair(name, host, joiner):
        """A host and a joiner (each: pad, last vblank, environment, arguments), to both their ends: the
        two logs' lines."""
        sides = []
        for side, (pad, quit_at, env, words) in (("host", host), ("joiner", joiner)):
            sides.append(start(output / name / side, pad, quit_at, env, words))
            time.sleep(1)  # the host listens before the joiner asks
        waits = [threading.Thread(target=p.wait) for p in sides]
        for w in waits:
            w.start()
        for w in waits:
            w.join()
        for side, p in zip(("host", "joiner"), sides):
            if p.returncode != 0:
                raise RuntimeError(f"{name}: the {side} failed ({p.returncode}); see {output / name / side / 'port.log'}")
        return lines(output / name / "host"), lines(output / name / "joiner")

    def expect(name, log, patterns):
        """The patterns, each on a line of its own, in this order."""
        at = 0
        for pattern in patterns:
            for at in range(at, len(log)):
                if re.search(pattern, log[at]):
                    break
            else:
                raise AssertionError(f"{name}: no line '{pattern}' after line {at} of the log")
            at += 1

    def same_hashes(name, least):
        """Both sides' state hashes, a line a vblank: the same, and at least this many."""
        h = (output / name / "host" / "hash.log").read_text().splitlines()
        j = (output / name / "joiner" / "hash.log").read_text().splitlines()
        n = min(len(h), len(j))
        if n < least or h[:n] != j[:n]:
            first = next((i for i in range(n) if h[i] != j[i]), n)
            raise AssertionError(f"{name}: the two sides' state hashes part at line {first + 1} of {n} (least {least})")

    def session(port, joiner_words=("--minigame",), game="cards,2", host_words=()):
        return (["--netplay", "host", "--code", "cards", "--port", str(port), "--minigame", game, *host_words],
                ["--netplay", "join", f"127.0.0.1:{port}", "--code", "cards", *joiner_words])

    ended, balloons_ended = {"XG_MINIGAME_END": END}, {"XG_MINIGAME_END": BALLOONS_END}

    def line():
        # From the command line: a game, Rematch, a second game left by player 1, Leave.
        host, joiner = session(free_port())
        one, two = pair("line", (START + REMATCH1 + SECOND, 8000, ended, host),
                        (PLAYER2 + REMATCH2 + LEAVE_SECOND, 8000, ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"line, {side}", log, [
                r"minigame online: cards, terms 18$",
                r"XGNP connected \S+ 3 minigame$",
                r"XGNP ready$",
                r"match start: minigame cards, terms 18, in field 321 at entrance 6, party 0,255,255$",
                r"player 2 walks from 0,310 to card 2 at vblank 2003$",
                r"player 2 plays card 1 to the right pile ",
                r"player 2 plays card 1 to the left pile ",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"player 1: Rematch",
                r"player 2: Rematch",
                r"XGNP rematch$",
                r"match start: minigame cards, terms 18, in field 321 at entrance 6, party 0,255,255$",
                r"minigame over at vblank \d+: result 0 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        if not any("player 2: Leave" in line for line in one + two):
            raise AssertionError("line: player 2 did not choose Leave")
        same_hashes("line", 6900)

    def menu():
        # As the menu asks: each side's own game is kept through the session and comes back as it was. The same
        # two games without a session give the pictures to compare.
        port = free_port()
        code = {"XG_NETPLAY_CODE": "cards", **KEPT, "XG_DUMP_RANGE": "4000-5200/100"}
        one, two = pair("menu", (START, 5200, {**code, **ended, "XG_ARENA_MATCH": f"600:online,host,{port},minigame,cards,2"}, []),
                        (PLAYER2 + LEAVE_FIRST, 5200,
                         {**code, **ended, "XG_ARENA_MATCH": f"700:online,join,127.0.0.1:{port},minigame"}, []))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"menu, {side}", log, [
                r"online session asked at vblank \d+: ",
                r"minigame online: cards, terms 18$",
                r"match start: minigame cards, terms 18, in field 321 at entrance 6, party 0,255,255$",
                r"player 2 plays card 1 to the left pile ",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
            ])
        same_hashes("menu", 3700)
        for side, pad in (("host", START), ("joiner", PLAYER2 + LEAVE_FIRST)):
            alone = output / "alone" / side
            if start(alone, pad, 5200, {**KEPT, "XG_DUMP_RANGE": "4000-5200/100"}, []).wait() != 0:
                raise RuntimeError(f"alone: the {side}'s game failed; see {alone / 'port.log'}")
            differ = statecheck.compare_frames(output / "menu" / side / "frames", alone / "frames", 4000, 5200)
            if differ:
                raise AssertionError(f"menu: the {side}'s own game is not back as it was: {differ[:3]}")

    def apart():
        # The check of the check: the game ended on the joiner's side alone parts the field's variables, which
        # the session's hash takes, so both sides stop at that vblank.
        host, joiner = session(free_port())
        one, two = pair("apart", (START, 3600, {}, host), (PLAYER2, 3600, ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            found = [int(m.group(1)) for line in log if (m := re.fullmatch(r"XGNP over desync (\d+)", line))]
            if len(found) != 1 or not 2800 <= found[0] <= 2830:
                raise AssertionError(f"apart: the {side} did not stop where the two games parted: {log[-3:]}")

    def left():
        # A player who quits ends the other's session (as in every online match).
        host, joiner = session(free_port())
        one, two = pair("left", (START, 3600, {}, host), (PLAYER2, 1500, {}, joiner))
        expect("left, host", one, [r"XGNP ready$", r"XGNP over left$"])

    def refused():
        # A joiner that asks for no minigame is refused, and so is one that asks for one of another host.
        host, joiner = session(free_port(), joiner_words=())
        asked = start(output / "refused" / "host", "", 600, {}, host)
        time.sleep(1)
        start(output / "refused" / "joiner", "", 600, {}, joiner).wait()
        asked.terminate()
        asked.wait()
        expect("refused, joiner", lines(output / "refused" / "joiner"), [r"XGNP over minigame$"])
        port = free_port()
        asked = start(output / "other" / "host", "", 600, {},
                      ["--netplay", "host", "--code", "cards", "--port", str(port)])
        time.sleep(1)
        start(output / "other" / "joiner", "", 600, {}, session(port)[1]).wait()
        asked.terminate()
        asked.wait()
        expect("other, joiner", lines(output / "other" / "joiner"), [r"XGNP over notminigame$"])

    def looks():
        # The card table's looks, each player's own: the host plays as the table's fifth card player, the joiner
        # as Chu-Chu. Both machines put the same model on the same actor (the host's on Fei's, whose pace it
        # moves at: Left from 2110 is its first step), and the game stays in step.
        host, joiner = session(free_port(), ("--minigame", "--character", "7"), host_words=("--character", "15"))
        one, two = pair("looks", (merged(START + "2110 8000\n2140 0000\n") + LEAVE_FIRST, 4200, ended, host),
                        (PLAYER2, 4200, ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"looks, {side}", log, [
                r"minigame online: cards, terms 69650$",  # two players, the looks 15 and 7 (each plus one)
                r"match start: minigame cards, terms 69650, in field 321 at entrance 6, party 0,7,255$",
                r"minigame: the far side looks like character 7 \(the party's place 1\)$",
                r"minigame: the near side \(actor 1\) looks like card player 4$",
                r"player 2 walks from 0,310 to card 2 at vblank 2003$",
                r"minigame: the near side's card player steps -4446,0 \(1/256\), at vblank \d+$",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        same_hashes("looks", 3700)

    def looks_com():
        # The game's own COM on the far side, with the look the host names for it (--character2): the host plays
        # as the table's fourth card player against a COM that looks like Bart, and the joiner watches the same
        # table.
        host, joiner = session(free_port(), game="cards,2,pc", host_words=("--character", "14", "--character2", "3"))
        one, two = pair("looks-com", (START + LEAVE_FIRST, 4200, ended, host), ("", 4200, ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"looks-com, {side}", log, [
                r"minigame online: cards, terms 36610$",  # the looks 14 and 3 (each plus one), no second player
                r"match start: minigame cards, terms 36610, in field 321 at entrance 6, party 0,3,255$",
                r"minigame: the far side looks like character 3 \(the party's place 1\)$",
                r"minigame: the near side \(actor 1\) looks like card player 3$",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        if any("player 2 walks" in line for line in one + two):
            raise AssertionError("looks-com: a second player at a table whose far side is the COM's")
        same_hashes("looks-com", 3700)

    def rps():
        # Rock-paper-scissors: both choose unseen, player 1 rock and player 2 scissors, five throws.
        host, joiner = session(free_port(), game="rps")
        one, two = pair("rps", (merged(RPS_TALK + throws("1000", 15)), 6500, {}, host),
                        (throws("8000", 20) + RPS_LEAVE, 6500, {}, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"rps, {side}", log, [
                r"minigame online: rps, terms 16$",
                r"match start: minigame rps, terms 16, in field 7 at entrance 0, party 0,255,255$",
                r"player 1 throws rock ",
                r"player 2 throws scissors ",
                r"throw 5 to player 1 \(50G\), score 5-0, ",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        same_hashes("rps", 5900)

    def metronome():
        # The metronome: one turn each at the same arm, player 1's first, each until its first miss; player 1's
        # one hit wins. The host names Billy, who is player 1's; the joiner's choice has no part in this one.
        host, joiner = session(free_port(), ("--minigame", "--character", "6"), "metronome", ("--character", "4"))
        one, two = pair("metronome", (METRONOME_TALK + presses(640, 1000) + METRONOME_REMATCH, 2000, {}, host),
                        (presses(660, 1000) + METRONOME_LEAVE, 2000, {}, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"metronome, {side}", log, [
                r"minigame online: metronome, terms 1296$",  # two players, player 1 the character 4 (plus one)
                r"match start: minigame metronome, terms 1296, in field 237 at entrance 0, party 4,255,255$",
                r"player 1's stop 1: a hit, runs 1-0, ",
                r"player 1's stop 2: a miss, runs 1-0, ",
                r"player 2's turn, ",
                r"player 2's stop 1: a miss, runs 1-0, ",
                r"minigame: 3 stops, runs 1-0$",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        same_hashes("metronome", 1200)

    def metronome_com():
        # The metronome with the COM in player 1's place (the host's choice of seats: c the COM, p a player): the
        # COM takes the first turn by itself on both machines, the same stops at the same vblanks, and the
        # joiner's presses make the second (the host watches). Both players answer the prompt, as in every
        # online match.
        host, joiner = session(free_port(), game="metronome,0,cp")
        one, two = pair("metronome-com", (METRONOME_REMATCH, 2000, {}, host), (presses(660, 1000) + METRONOME_LEAVE, 2000, {}, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"metronome-com, {side}", log, [
                r"minigame online: metronome, terms 48$",
                r"match start: minigame metronome, terms 48, in field 237 at entrance 0, party 0,255,255$",
                r"minigame: the COM \(side 1\) presses with the arm at step \d+, for step \d+, at vblank \d+$",
                r"player 1's stop 1: ",
                r"player 2's turn, ",
                r"player 2's stop 1: ",
                r"minigame: \d+ stops, runs \d+-\d+$",
                r"minigame over at vblank \d+: result [123] ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        stops = [[line for line in log if re.search(r"minigame: (the COM|player \d's stop|stop \d+ pressed)", line)]
                 for log in (one, two)]
        if stops[0] != stops[1] or any("the COM (side 2)" in line for line in stops[0]):
            raise AssertionError(f"metronome-com: the two sides did not see the same stops, the COM's first: {stops}")
        same_hashes("metronome-com", 1200)

    def pop():
        # Merry Go Pop on Hard: each player walks their own character on their own machine (the host names Bart,
        # the joiner Citan), and both sides count the same balloons for the same player.
        host, joiner = session(free_port(), ("--minigame", "--character", "2"), "pop,1", ("--character", "3"))
        one, two = pair("pop", (POP_PLAYER1, 6000, {}, host), (POP_PLAYER2, 6000, {}, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"pop, {side}", log, [
                r"minigame online: pop, terms 25617$",  # Hard, two players, the characters 3 and 2 (each plus one)
                r"match start: minigame pop, terms 25617, in field 127 at entrance 0, party 3,2,255$",
                r"minigame: level Hard, at vblank \d+$",
                r"minigame: player [12] popped balloon \d+: [+-]\d+, ",
                r"minigame: player 1 popped -?\d+, player 2 -?\d+$",
                r"minigame over at vblank \d+: result [123] ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        popped = [[line for line in log if re.search(r"minigame: player [12] popped", line)] for log in (one, two)]
        if popped[0] != popped[1] or not all(any(f"player {p} popped balloon" in line for line in popped[0]) for p in (1, 2)):
            raise AssertionError(f"pop: the two sides did not count the same balloons for both players: {popped}")
        same_hashes("pop", 5400)

    def pop_com():
        # Merry Go Pop with the COM as the second character: the host plays as above, the COM pops the same
        # balloons at the same vblanks on both machines, and the joiner watches (and takes Leave).
        host, joiner = session(free_port(), game="pop,0,pc")
        one, two = pair("pop-com", (POP_PLAYER1, 6000, {}, host),
                        ("5400 2000\n5406 0000\n5460 0040\n5466 0000\n", 6000, {}, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"pop-com, {side}", log, [
                r"minigame online: pop, terms 80$",
                r"match start: minigame pop, terms 80, in field 127 at entrance 0, party 0,1,255$",
                r"minigame: level Easy, at vblank \d+$",
                r"minigame: player 2 popped balloon \d+: [+-]\d+, ",
                r"minigame: player 1 popped -?\d+, player 2 -?\d+$",
                r"minigame over at vblank \d+: result [123] ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        popped = [[line for line in log if re.search(r"minigame: player [12] popped", line)] for log in (one, two)]
        if popped[0] != popped[1] or sum("player 2 popped balloon" in line for line in popped[0]) < 10:
            raise AssertionError(f"pop-com: the two sides did not count the same balloons, ten or more the COM's: {popped}")
        same_hashes("pop-com", 5400)

    def balloons():
        # Whose Balloons: each player catches a balloon on their own machine and player 2 returns hers, and both
        # sides count the same catches and returns for the same player. Both sides name Fei: he is the host's,
        # and the joiner gets Elly.
        host, joiner = session(free_port(), ("--minigame", "--character", "0"), "balloons", ("--character", "0"))
        one, two = pair("balloons", (BALLOONS_PLAYER1, 5400, balloons_ended, host), (BALLOONS_PLAYER2, 5400, balloons_ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"balloons, {side}", log, [
                r"minigame online: balloons, terms 272$",  # two players, player 1 the character 0 (plus one)
                r"match start: minigame balloons, terms 272, in field 128 at entrance 0, party 0,1,255$",
                r"minigame: level Easy, at vblank \d+$",
                r"minigame: player 2 caught balloon \d+, ",
                r"minigame: player 2 returned a balloon: 0 - 1, ",
                r"minigame: player 1 caught balloon \d+, ",
                r"minigame: balloons returned 1, bingos 0$",
                r"minigame: player 1 returned 0, player 2 1$",
                r"minigame over at vblank \d+: result 2 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        counted = [[line for line in log if re.search(r"minigame: player [12] (caught|returned)", line)] for log in (one, two)]
        if counted[0] != counted[1]:
            raise AssertionError(f"balloons: the two sides did not count the same catches and returns: {counted}")
        same_hashes("balloons", 4900)

    def balloons_coms():
        # Whose Balloons between two COMs: both machines watch the same catches and returns, each COM's own.
        host, joiner = session(free_port(), game="balloons,0,cc")
        one, two = pair("balloons-coms", ("", 5400, balloons_ended, host),
                        ("4900 2000\n4904 0000\n4960 0040\n4964 0000\n", 5400, balloons_ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"balloons-coms, {side}", log, [
                r"minigame online: balloons, terms 112$",
                r"match start: minigame balloons, terms 112, in field 128 at entrance 0, party 0,1,255$",
                r"minigame: level Easy, at vblank \d+$",
                r"minigame: player [12] caught balloon \d+, ",
                r"minigame: player [12] returned a balloon: \d+ - \d+, ",
                r"minigame: the time is up, at vblank \d+$",
                r"minigame: player 1 returned \d+, player 2 \d+$",
                r"minigame over at vblank \d+: result [123] ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        counted = [[line for line in log if re.search(r"minigame: player [12] (caught|returned)", line)] for log in (one, two)]
        if counted[0] != counted[1] or not all(any(f"player {p} returned a balloon" in line for line in counted[0])
                                               for p in (1, 2)):
            raise AssertionError("balloons-coms: the two sides did not count the same catches and returns, some each "
                                 f"COM's: {counted}")
        same_hashes("balloons-coms", 4900)

    def cards_com():
        # The card game with the COM on the host's side of the table: it takes "Start!", walks and plays the same
        # cards at the same vblanks on both machines, against the joiner on the far side.
        host, joiner = session(free_port(), game="cards,2,cp")
        one, two = pair("cards-com", ("", 4400, ended, host), (PLAYER2 + LEAVE_FIRST, 4400, ended, joiner))
        for side, log in (("host", one), ("joiner", two)):
            expect(f"cards-com, {side}", log, [
                r"minigame online: cards, terms 50$",
                r"match start: minigame cards, terms 50, in field 321 at entrance 6, party 0,255,255$",
                r"minigame: the COM \(side 1\) (plays card|draws at|tries) ",
                r"minigame over at vblank \d+: result 1 ",
                r"Rematch / Leave \(2 players choose\)",
                r"XGNP over leave$",
            ])
        acted = [[line for line in log if re.search(r"minigame: the COM \(side 1\)|player 2 walks", line)]
                 for log in (one, two)]
        if acted[0] != acted[1] or sum("the COM (side 1)" in line for line in acted[0]) < 4 or \
                not any("player 2 walks from 0,310 to card 2" in line for line in acted[0]):
            raise AssertionError(f"cards-com: the two sides did not see the same COM, or the joiner's walk: {acted}")
        same_hashes("cards-com", 3700)

    # Each part plays sessions of its own (its ports, its folder), two instances at a time: side by side, as many
    # pairs as tools/yield.sh's budget has room for.
    xgrun.side_by_side([line, menu, apart, left, refused, looks, looks_com, rps,
                        metronome, metronome_com, pop, pop_com, balloons, balloons_coms, cards_com], each=2)

    print("minigames online: the card game in step on both sides, Rematch, Leave; each side's own game "
          "back; a game ended on one side found at its vblank; a player's quit ends the session; other "
          "match types refused; rock-paper-scissors, the metronome, Merry Go Pop and Whose Balloons to their "
          "ends, in step; each side's look at the card table; the COM on the host's side of the metronome and "
          "of the card table, as Merry Go Pop's second character, and on both sides of Whose Balloons")


if __name__ == "__main__":
    main()
