#!/usr/bin/env python3
"""Play the minigames' matches on a player's US Disc 1: the card game against the COM and with a second
player, rock-paper-scissors against the game's opponent and between two players, each of whom wins a
match, and the metronome with a hit and a miss. Each from its start to the end's Rematch / Leave and back
to the kept game, read from the match's log."""

import argparse
import re
from pathlib import Path

import statecheck

# Pad words: Cross 0040 (confirm), Triangle 0010 and L1 0004 (the right and the left pile), Left 8000,
# Right 2000. "Start!" waits for a confirm: player 1 presses one every 50 vblanks until play has begun.
CONFIRMS = "".join(f"{v} 0040\n{v + 6} 0000\n" for v in range(1500, 3000, 50))
# The end's prompt opens about 1150 vblanks after the end asked at 3400: Right moves to Leave, confirm takes it.
LEAVE = "4800 2000\n4806 0000\n4860 0040\n4866 0000\n"
# Player 2: two taps to the left (one card each), a card to the right pile, a draw on its empty place,
# then a held Right along the row.
PLAYER2 = ("3000 8000\n3004 0000\n3040 8000\n3044 0000\n3080 0010\n3084 0000\n3160 0004\n3164 0000\n"
           "3220 2000\n3300 0000\n")
# Rock-paper-scissors: a confirm every 30 vblanks answers the opponent's lines and takes the first choice of
# each throw; the end asked at 3000 makes the throw then in play the match's last (over by 3530), and the
# confirms stop before the prompt, where Right and a confirm take Leave.
RPS_CONFIRMS = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 3521, 30))
RPS_LEAVE = "3800 2000\n3806 0000\n3860 0040\n3866 0000\n"
# Two players: player 1's confirms answer the husband's lines as before; from 1800 to 5700 each player also
# taps a direction every 30 vblanks, which is a throw while the choice is up: Up rock, Left scissors. The
# fifth throw is chosen by 5610 and the match is over by 6140; a confirm of player 1's that reaches the
# prompt chooses Rematch, and player 2's Leave (Right, confirm) ends the match.
RPS_TALK = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 6601, 30))
RPS_PAIR_LEAVE = "6900 2000\n6906 0000\n6960 0040\n6966 0000\n"


# The metronome: confirms answer the bank's first talk ("Try it" by 1570), and the arm swings from 1577, a
# step every 2 vblanks. The press at 1598 finds it at step 12, two short of the middle, where the bank's talk
# then stops it: a hit. Two confirms take "Received 1G.", Down and a confirm "Once more"; the press at 1830
# finds the arm at step 23: a miss. Two confirms take "Stop already!", then Right and a confirm the prompt's
# Leave.
METRONOME = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1571, 30)) +
             "1598 0040\n1602 0000\n1640 0040\n1644 0000\n1670 0040\n1674 0000\n1730 4000\n1734 0000\n"
             "1750 0040\n1754 0000\n1830 0040\n1834 0000\n1860 0040\n1864 0000\n1890 0040\n1894 0000\n"
             "2100 2000\n2106 0000\n2160 0040\n2166 0000\n")


def throws(word, at):
    """A tap of a direction every 30 vblanks, between the confirms."""
    return "".join(f"{v + at} {word}\n{v + at + 4} 0000\n" for v in range(1800, 5671, 30))


def sorted_pad(script):
    """A pad script's lines in the order of their vblanks (two series merged)."""
    return sorted(script.splitlines(keepends=True), key=lambda line: int(line.split()[0]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="US build directory (either engine)")
    parser.add_argument("output", type=Path, help="fresh directory for inputs, logs and private cards")
    args = parser.parse_args()
    build, output = args.build.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)

    def run(name, match, end, pad1, pad2, until):
        dest = output / name
        dest.mkdir()
        (dest / "pad1").write_text("0 0000\n" + pad1, encoding="ascii")
        (dest / "pad2").write_text("0 0000\n" + pad2, encoding="ascii")
        env = dict(XG_PAD_SCRIPT=str(dest / "pad1"), XG_PAD_SCRIPT2=str(dest / "pad2"), XG_PACK_DIR="none",
                   XG_ARENA_MATCH=f"600:minigame,{match}", XG_ARENA_LOG="1",
                   XG_DUMP_RANGE=f"{until - 300}-{until - 300}/1")  # (one picture: the log is read)
        if end:
            env["XG_MINIGAME_END"] = end
        if statecheck.run_port(build, dest, "us1", until, env) != 0:
            raise RuntimeError(f"{name} failed; see {dest / 'port.log'}")
        return [line for line in (dest / "port.log").read_text(errors="replace").splitlines()
                if line.startswith("arena: ")]

    def play(name, players, result, pad2):
        return run(name, f"cards,2,{players}", f"3400:{result}", CONFIRMS + LEAVE, pad2, 5000)

    def expect(name, log, patterns):
        """The patterns, each on a line of its own, in this order."""
        at = 0
        for pattern in patterns:
            for at in range(at, len(log)):
                if re.search(pattern, log[at]):
                    break
            else:
                raise AssertionError(f"{name}: no line '{pattern}' after line {at} of the match's log")
            at += 1

    com = play("com", 1, 1, "")
    expect("com", com, [
        r"match start: minigame cards, terms 2, in field 321 at entrance 6",
        r"minigame over at vblank \d+: result 1 ",
        r"Rematch / Leave \(1 player choose\)",
        r"player 1: Leave",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    if any("player 2" in line for line in com):
        raise AssertionError("com: a second player in a match against the COM")

    # The opponent stands where player 2 left it: at its start 400 vblanks into the play (the COM's first
    # walk is in the play's first frames), then at each card walked to.
    two = play("two", 2, 2, PLAYER2 + LEAVE)
    expect("two", two, [
        r"match start: minigame cards, terms 18, in field 321 at entrance 6",
        r"match: player 2 plays on the second controller",
        r"player 2 walks from 0,310 to card 2 ",
        r"player 2 walks from -77,260 to card 1 ",
        r"player 2 plays card 1 to the right pile ",
        r"player 2 plays card 1 to the left pile ",
        r"player 2 walks from -231,260 to card 2 ",
        r"player 2 walks from -77,260 to card 3 ",
        r"player 2 walks from 77,260 to card 4 ",
        r"minigame over at vblank \d+: result 2 ",
        r"Rematch / Leave \(2 players choose\)",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    for player in (1, 2):
        if not any(f"player {player}: Leave" in line for line in two):
            raise AssertionError(f"two: player {player} did not choose Leave")

    # Each throw is a talk of its own; the count reaches the match's end at the throw the end was asked in.
    rps = run("rps", "rps", "3000:1", RPS_CONFIRMS + RPS_LEAVE, "", 4400)
    expect("rps", rps, [
        r"match start: minigame rps, terms 0, in field 7 at entrance 0",
        r"minigame: throw 1 to ",
        r"minigame: throw 2 to ",
        r"minigame over at vblank \d+: result 1 ",
        r"Rematch / Leave \(1 player choose\)",
        r"player 1: Leave",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    # Two players, no end asked: each match runs to its fifth throw. Player 1 throws rock (Up) and player 2
    # scissors (Left), then the other way round.
    for name, word1, word2, winner in (("rps-one", "1000", "8000", 1), ("rps-two", "8000", "1000", 2)):
        pair = run(name, "rps,0,2", "", "".join(sorted_pad(RPS_TALK + throws(word1, 15))),
                   throws(word2, 20) + RPS_PAIR_LEAVE, 7500)
        expect(name, pair, [
            r"match start: minigame rps, terms 16, in field 7 at entrance 0",
            r"match: player 2 plays on the second controller",
            *(rf"minigame: throw {n} to player {winner} " for n in range(1, 6)),
            rf"minigame over at vblank \d+: result {winner} ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 2: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        for player, throw in ((winner, "rock"), (3 - winner, "scissors")):
            if not any(f"player {player} throws {throw}" in line for line in pair):
                raise AssertionError(f"{name}: player {player} did not throw {throw}")
        if any(f"to player {3 - winner} " in line for line in pair):
            raise AssertionError(f"{name}: a throw went to player {3 - winner}")
    # The metronome: the bank's talk tests the arm two steps after the press found it.
    metronome = run("metronome", "metronome", "", METRONOME, "", 2600)
    expect("metronome", metronome, [
        r"match start: minigame metronome, terms 0, in field 237 at entrance 0",
        r"the arm swings from step 0,",
        r"stop 1 pressed with the arm at step 12,",
        r"stop 1: a hit, the arm at step 14, run 1, longest 1$",
        r"the arm swings from step 14,",
        r"stop 2 pressed with the arm at step 23,",
        r"stop 2: a miss, the arm at step 25, run 0, longest 1$",
        r"minigame: 2 stops, longest run 1$",
        r"minigame over at vblank \d+: result 1 ",
        r"Rematch / Leave \(1 player choose\)",
        r"player 1: Leave",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    print("The minigames' matches passed: the card game against the COM and with a second player on pad 2, "
          "rock-paper-scissors against the game's opponent and between two players, each winning a match, "
          "the metronome with a hit and a miss.")


if __name__ == "__main__":
    main()
