#!/usr/bin/env python3
"""Play the minigames' matches on a player's US Disc 1: the card game against the COM and with a second
player, rock-paper-scissors against the game's opponent and between two players, each of whom wins a
match, the metronome with a hit and a miss and in turns between two players, each of whom wins a
match, Merry Go Pop on its easy level to the end of its time, and Whose Balloons with a balloon caught and
given back. Each from its start to the end's Rematch / Leave and back to the kept game, read from the
match's log."""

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

# The metronome for two players: turns at the same arm, five stops each. After the first press each player
# presses confirm every 40 vblanks, player 2 20 after player 1: on a player's turn their press stops the arm
# and turns the bank's pages, and while the bank asks whether to go on, the next player's press swings the
# arm again. The first press at 1598 is a hit (step 12) and player 1 wins 2-0, over by 3150; at 1600 it is a
# miss (step 13) and player 2 wins 1-0, over by 3075. The presses end with the one that takes the bank's
# last question; player 2's Leave (Right, confirm) ends the match.
METRONOME_TALK = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1571, 30))
METRONOME_PAIR_LEAVE = "3400 2000\n3406 0000\n3460 0040\n3466 0000\n"


# Merry Go Pop: confirms take the barker's opening words (the match answers his question about the level
# itself), then Up and Left walk Fei into the path of the low balloons that fly out towards him, where he
# stands until the time is up (about 4500 vblanks of play). Confirms then take the barker's last words (the
# score, the prize) up to the change of field that ends the match, and Right and a confirm take Leave.
POP = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1701, 30)) +
       "1800 1000\n1844 0000\n1850 8000\n1870 0000\n" +
       "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(5630, 6171, 30)) +
       "6400 2000\n6406 0000\n6460 0040\n6466 0000\n")


# Whose Balloons: confirms take the barker's opening words. Right and Up walk Fei under the place the first
# child's balloon drifts over, where a jump (Triangle) catches it; Up then walks him to that child, who
# stands at the floor's far edge, and a confirm there is the talk that gives the balloon back. The end asked
# at 3000 runs the game's time out; confirms take the barker's last words up to the change of field (over by
# 4250), and Right and a confirm take Leave.
BALLOONS = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1871, 30)) +
            "1950 2000\n2006 0000\n2010 1000\n2099 0000\n2540 0010\n2546 0000\n2570 1000\n2728 0000\n" +
            "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(2736, 2801, 20)) +
            "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(3100, 4241, 30)) +
            "4500 2000\n4506 0000\n4560 0040\n4566 0000\n")


def presses(first, last):
    """A confirm every 40 vblanks."""
    return "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(first, last + 1, 40))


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
    # Two players: ten stops in turns, each pressed on its player's own pad (a stop is logged 3 vblanks
    # after its press, a turn 1 after the press that began it).
    for name, first, last, winner, middle in (("metronome-one", 1598, 3100, 1, "2-0"),
                                              ("metronome-two", 1600, 3030, 2, "0-1")):
        pair = run(name, "metronome,0,2", "",
                   METRONOME_TALK + f"{first} 0040\n{first + 4} 0000\n" + presses(first + 42, last),
                   presses(first + 62, last) + METRONOME_PAIR_LEAVE, 4000)
        expect(name, pair, [
            r"match start: minigame metronome, terms 16, in field 237 at entrance 0",
            r"match: player 2 plays on the second controller",
            *(rf"minigame: player {n % 2 + 1}'s stop {n // 2 + 1} of 5, " for n in range(10)),
            rf"minigame: 10 stops, in the middle {middle}$",
            rf"minigame over at vblank \d+: result {winner} ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 2: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        stops = [int(m.group(1)) for line in pair
                 if (m := re.search(r"minigame: stop \d+ pressed with the arm at step \d+, at vblank (\d+)", line))]
        turns = [int(m.group(1)) for line in pair
                 if (m := re.search(r"minigame: player \d's turn, at vblank (\d+)", line))]
        if len(stops) != 10 or len(turns) != 9:
            raise AssertionError(f"{name}: {len(stops)} stops pressed and {len(turns)} turns begun, not 10 and 9")
        for n in range(1, 10):
            # stop n + 1 is player (n % 2 + 1)'s: their own press began the turn and made the stop
            own = (first + 42 + 20 * (n % 2)) % 40
            if (turns[n - 1] - 1) % 40 != own or (stops[n] - 3) % 40 != own:
                raise AssertionError(f"{name}: stop {n + 1} (turn at vblank {turns[n - 1]}, pressed at "
                                     f"{stops[n]}) was not on player {n % 2 + 1}'s pad")
    # Merry Go Pop: the level asked for is the one the barker's question gets, the balloons Fei stands in the
    # way of pop, and the result is the script's own score.
    pop = run("pop", "pop,0", "", POP, "", 7000)
    expect("pop", pop, [
        r"match start: minigame pop, terms 0, in field 127 at entrance 0, party 0,255,255",
        r"minigame: level Easy, at vblank \d+$",
        r"minigame: a balloon popped: \+10, score 10, ",
        r"minigame: the score is -?\d+$",
        r"minigame over at vblank \d+: result 1 ",
        r"Rematch / Leave \(1 player choose\)",
        r"player 1: Leave",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    popped = [int(m.group(1)) for line in pop if (m := re.search(r"a balloon popped: ([+-]\d+), score", line))]
    score = [int(m.group(1)) for line in pop if (m := re.search(r"minigame: the score is (-?\d+)$", line))]
    if len(popped) < 3 or score != [sum(popped)]:
        raise AssertionError(f"pop: the balloons popped ({popped}) do not add up to the score ({score})")
    # Whose Balloons: the catch, the return and both counts are the script's own, read from its variables.
    balloons = run("balloons", "balloons,0", "3000:1", BALLOONS, "", 5000)
    expect("balloons", balloons, [
        r"match start: minigame balloons, terms 0, in field 128 at entrance 0, party 0,255,255",
        r"minigame: level Easy, at vblank \d+$",
        r"minigame: balloon 8 caught, at vblank \d+$",
        r"minigame: a balloon returned: 1, at vblank \d+$",
        r"minigame: the time is up, at vblank 3000$",
        r"minigame: balloons returned 1, bingos 0$",
        r"minigame over at vblank \d+: result 1 ",
        r"Rematch / Leave \(1 player choose\)",
        r"player 1: Leave",
        r"match over \(Leave\): back to the kept game",
        r"the kept game is back at vblank 601$",
    ])
    print("The minigames' matches passed: the card game against the COM and with a second player on pad 2, "
          "rock-paper-scissors against the game's opponent and between two players, each winning a match, "
          "the metronome with a hit and a miss, and in turns between two players, each winning a match, "
          "Merry Go Pop to the end of its time, Whose Balloons with a balloon caught and given back.")


if __name__ == "__main__":
    main()
