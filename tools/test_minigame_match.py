#!/usr/bin/env python3
"""Play the minigames' matches on a player's US discs: the card game against the COM and with a second player,
and with a card player's look on either side of the table, rock-paper-scissors against the game's opponent
and between two players, each of whom wins a match, the metronome with a hit and a miss and in turns
between two players, each of whom wins a match, the port's own COM at the metronome (both turns, and the
second after a player's) and as rock-paper-scissors' first side against a second player, at the card
table's near side, and in the fair's two games, Merry Go Pop on its easy level to the end of its time,
alone and with a second player whose balloons are counted apart (each player winning a match), and Whose
Balloons with a balloon caught and given back, alone and with a second player who holds and returns
balloons of their own (a draw, and each player winning a match). Each from its start to the end's Rematch /
Leave and back to the kept game, read from the match's log. They run from Disc 1; the metronome also runs
from Disc 2, which keeps its room (as the Lahan house and the fair's tents) only as a placeholder: Disc 1
goes in for the match, and Disc 2 comes back with the kept game."""

import argparse
import re
from pathlib import Path

import statecheck
import xgrun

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

# The metronome for two players: one turn each at the same arm, player 1 first, and a turn lasts until its
# first miss. In the first match both press confirm every 40 vblanks, player 2 20 after player 1: player 1's
# press at 1598 is a hit (step 12), their own next presses take the bank's pages and its question, and their
# second stop is a miss; player 2's press then swings the arm on and player 2's stop is a miss too: player 1
# wins 1-0, over by 2070. In the second match player 1's press at 1600 is a miss (step 13); player 2's press
# at 1702 begins the other turn, the one at 1728 finds the arm at step 26, a hit, and the next stop is a
# miss: player 2 wins 0-1, over by 2060. The presses end with the one that takes the bank's last question;
# player 2's Leave (Right, confirm) ends the match.
METRONOME_TALK = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1571, 30))
METRONOME_PAIR_LEAVE = "3400 2000\n3406 0000\n3460 0040\n3466 0000\n"
# The metronome from Disc 2: the change to Disc 1 takes about 30 vblanks, so the arm swings from 1606 and a
# confirm every 30 vblanks stops it at 1630 (a miss), then takes the bank's lines (over by 1740); Right and a
# confirm take the prompt's Leave.
METRONOME_DISC2 = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1721, 30)) +
                   "1900 2000\n1906 0000\n1960 0040\n1966 0000\n")


# Merry Go Pop: confirms take the barker's opening words (the match answers his question about the level
# itself), then Up and Left walk Fei into the path of the low balloons that fly out towards him, where he
# stands until the time is up (about 4500 vblanks of play). Confirms then take the barker's last words (the
# score, the prize) up to the change of field that ends the match, and Right and a confirm take Leave.
POP_PLAY = ("".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1701, 30)) +
            "1800 1000\n1844 0000\n1850 8000\n1870 0000\n" +
            "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(5630, 6171, 30)))
POP_LEAVE = "6400 2000\n6406 0000\n6460 0040\n6466 0000\n"
POP = POP_PLAY + POP_LEAVE
# Merry Go Pop for two players: player 1 as above. Player 2 walks the party's second member (Elly beside
# Fei) Up with him and then Right, into the path of another low balloon (actor 14), and jumps (Triangle)
# every 60 vblanks, which reaches a balloon that flies higher over the same place (actor 31). Player 2's
# Right and confirm take Leave.
POP_PLAYER2 = ("1800 1000\n1844 0000\n1850 2000\n1892 0000\n" +
               "".join(f"{v} 0010\n{v + 4} 0000\n" for v in range(2000, 5001, 60)) + POP_LEAVE)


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


# Whose Balloons for two players. The barker's question comes 31 vblanks later with a second character in the
# tent, so the confirms run one longer and the play begins 30 vblanks later; with two characters the children
# and balloons also drift elsewhere. Both players begin at the same place, in front of the floor.
#   BALLOONS2_NEAR, from that place: Up to under where the first child's balloon (number 8) drifts, a jump
#     into it, then Right and Up to that child and confirms: the talk that gives it back, and its window's close.
#   BALLOONS2_FAR, player 1's when player 2 plays NEAR: Right and Up early, to where the second child's
#     balloon (number 9) passes, and a jump into it at the moment of player 2's.
#   BALLOONS2_CHILD, after FAR: Up and Left across the floor to where that child comes by, a turn to face
#     it, and confirms while it stands there.
# The end asked at 3700 runs the time out; player 1's confirms take the barker's last words up to the change
# of field (over by 4645), and Right and a confirm take Leave.
BALLOONS2_START = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(700, 1901, 30))
BALLOONS2_NEAR = ("2700 1000\n2735 0000\n2742 0010\n2748 0000\n2800 2000\n2830 0000\n2832 1000\n2840 0000\n" +
                  "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(2842, 2953, 10)))
BALLOONS2_FAR = ("1980 2000\n2036 0000\n2040 1000\n2129 0000\n2740 0010\n2746 0000\n2800 8000\n2820 0000\n"
                 "2838 1000\n2841 0000\n" + "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(2850, 2951, 10)))
BALLOONS2_CHILD = ("2960 9000\n3076 0000\n3076 8000\n3093 0000\n3168 1000\n3170 0000\n" +
                   "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(3172, 3261, 8)) +
                   "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(3425, 3501, 8)))
BALLOONS2_LAST = "".join(f"{v} 0040\n{v + 4} 0000\n" for v in range(3800, 4641, 30))
BALLOONS2_LEAVE = "4900 2000\n4906 0000\n4960 0040\n4966 0000\n"


# The port's COM in the fair's two games (the match's seats: p a player, c the COM). Two COMs play Merry Go
# Pop to the end of its time and take the barker's last words themselves (over by 6200); in Whose Balloons
# the end asked at 4400 runs the time out, and the barker's last words are over by 5300. Nothing is pressed
# on either pad until the prompt, where Right and a confirm take Leave.
POP_COMS_LEAVE = "6700 2000\n6706 0000\n6760 0040\n6766 0000\n"
BALLOONS_COMS_LEAVE = "5700 2000\n5706 0000\n5760 0040\n5766 0000\n"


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

    def run(name, match, end, pad1, pad2, until, disc="us1"):
        dest = output / name
        dest.mkdir()
        (dest / "pad1").write_text("0 0000\n" + pad1, encoding="ascii")
        (dest / "pad2").write_text("0 0000\n" + pad2, encoding="ascii")
        env = dict(XG_PAD_SCRIPT=str(dest / "pad1"), XG_PAD_SCRIPT2=str(dest / "pad2"), XG_PACK_DIR="none",
                   XG_ARENA_MATCH=f"600:minigame,{match}", XG_ARENA_LOG="1",
                   XG_DUMP_RANGE=f"{until - 300}-{until - 300}/1")  # (one picture: the log is read)
        if end:
            env["XG_MINIGAME_END"] = end
        if statecheck.run_port(build, dest, disc, until, env) != 0:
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

    def com_stops(name, log, sides):
        meant = {}  # the step each of the COM's presses meant, by the stop it made
        stops = 0
        for line in log:
            if m := re.search(r"minigame: the COM \(side (\d)\) presses with the arm at step \d+, for step (\d+),", line):
                if int(m.group(1)) not in sides:
                    raise AssertionError(f"{name}: the COM pressed for side {m.group(1)}, which is not its side")
                meant[stops + 1] = int(m.group(2))
            elif m := re.search(r"minigame: stop (\d+) pressed with the arm at step (\d+),", line):
                stops = int(m.group(1))
                if stops in meant and meant[stops] != int(m.group(2)):
                    raise AssertionError(f"{name}: the COM meant step {meant[stops]} and stopped at {m.group(2)}")
                step = int(m.group(2))
            elif m := re.search(r"minigame: player \d's stop \d+: (a hit|a miss),", line):
                if (m.group(1) == "a hit") != (step in (12, 26, 27)):
                    raise AssertionError(f"{name}: {m.group(1)} with the arm stopped at step {step}")
        if not meant:
            raise AssertionError(f"{name}: the COM made no stop")
        return meant

    def cards_com(name, log):
        plays = 0
        for line in log:
            if m := re.search(r"minigame: the COM \(side 1\) plays card \d \(rank (\d+)\) to the \w+ pile "
                              r"\(rank (\d+)\)", line):
                if abs(int(m.group(1)) - int(m.group(2))) not in (1, 12):
                    raise AssertionError(f"{name}: a card that does not go on its pile: '{line}'")
                plays += 1
        acts = sum(1 for line in log if re.search(r"minigame: the COM \(side 1\) (plays card|draws at|tries) ", line))
        if plays < 2 or acts < 6:
            raise AssertionError(f"{name}: the COM played {plays} cards in {acts} presses: fewer than 2 in 6")

    def popped_by(name, log):
        points = {1: [], 2: []}
        for line in log:
            if m := re.search(r"minigame: player ([12]) popped balloon \d+: ([+-]\d+), (-?\d+) - (-?\d+), ", line):
                points[int(m.group(1))].append(int(m.group(2)))
                if [int(m.group(3)), int(m.group(4))] != [sum(points[1]), sum(points[2])]:
                    raise AssertionError(f"{name}: the running points do not add up at '{line}'")
        totals = [[int(m.group(1)), int(m.group(2))] for line in log
                  if (m := re.search(r"minigame: player 1 popped (-?\d+), player 2 (-?\d+)$", line))]
        result = [int(m.group(1)) for line in log if (m := re.search(r"minigame over at vblank \d+: result (\d) ", line))]
        if totals != [[sum(points[1]), sum(points[2])]]:
            raise AssertionError(f"{name}: the balloons each popped ({points}) are not the match's totals ({totals})")
        if result != [1 if totals[0][0] > totals[0][1] else 2 if totals[0][0] < totals[0][1] else 3]:
            raise AssertionError(f"{name}: result {result} with the points {totals}")
        return points

    def returned_by(name, log):
        counts = [0, 0]
        caught = [0, 0]
        for line in log:
            if m := re.search(r"minigame: player ([12]) caught balloon \d+, ", line):
                caught[int(m.group(1)) - 1] += 1
            elif m := re.search(r"minigame: player ([12]) returned a balloon: (\d+) - (\d+), ", line):
                counts[int(m.group(1)) - 1] += 1
                if [int(m.group(2)), int(m.group(3))] != counts:
                    raise AssertionError(f"{name}: the running returns do not add up at '{line}'")
        totals = [[int(m.group(1)), int(m.group(2))] for line in log
                  if (m := re.search(r"minigame: player 1 returned (\d+), player 2 (\d+)$", line))]
        result = [int(m.group(1)) for line in log if (m := re.search(r"minigame over at vblank \d+: result (\d) ", line))]
        if totals != [counts] or any(c > k for c, k in zip(counts, caught)):
            raise AssertionError(f"{name}: {counts} returned of {caught} caught, and the match's totals {totals}")
        if result != [1 if counts[0] > counts[1] else 2 if counts[0] < counts[1] else 3]:
            raise AssertionError(f"{name}: result {result} with the returns {counts}")
        return counts

    def com():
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

    def two():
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

    def cards_looks():
        # The card table's looks: either side one of the eleven characters or of the table's own five card
        # players. Player 1 as its fourth card player against the COM as Bart, which plays like the third: the
        # party is Fei (whose actor wears the card player's model, at his pace: a step of 4446/256 a frame) and
        # Bart (whose sprites the opponent's actor takes). Left from 3050 is the model's first step.
        looks = run("cards-looks", "cards,2,pc,14,3", "3400:2", CONFIRMS + "3050 8000\n3100 0000\n" + LEAVE, "", 5000)
        expect("cards-looks", looks, [
            r"match start: minigame cards, terms 36610, in field 321 at entrance 6, party 0,3,255$",
            r"minigame: the far side looks like character 3 \(the party's place 1\)$",
            r"minigame: the near side \(actor 1\) looks like card player 3$",
            r"minigame: the near side's card player steps -4446,0 \(1/256\), at vblank \d+$",
            r"minigame over at vblank \d+: result 2 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])

    def cards_looks_two():
        # Two players, Elly against the second card player's model on the opponent's actor (whose own number is
        # the third's): player 2 walks and plays it as before.
        pair = run("cards-looks-two", "cards,2,pp,1,12", "3400:1", CONFIRMS + LEAVE, PLAYER2 + LEAVE, 5000)
        expect("cards-looks-two", pair, [
            r"match start: minigame cards, terms 107026, in field 321 at entrance 6, party 1,255,255$",
            r"match: player 2 plays on the second controller",
            r"minigame: the far side looks like card player 1$",
            r"player 2 walks from 0,310 to card 2 ",
            r"player 2 plays card 1 to the right pile ",
            r"minigame over at vblank \d+: result 1 ",
            r"Rematch / Leave \(2 players choose\)",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        if any("the near side" in line for line in pair):
            raise AssertionError("cards-looks-two: a look put on the near side, where a character plays as herself")

    def rps():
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

    def rps_one():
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

    def metronome():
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

    def metronome_one():
        # Two players: one turn each, a turn until its first miss, each stop pressed on its player's own pad (a
        # stop is logged 3 vblanks after its press, a turn 1 after the press that began it).
        for name, pad1, pad2, stops, winner in (
                ("metronome-one", "1598 0040\n1602 0000\n" + presses(1640, 2060), presses(1660, 2060),
                 ((1, "a hit", "1-0"), (1, "a miss", "1-0"), (2, "a miss", "1-0")), 1),
                ("metronome-two", "1600 0040\n1604 0000\n1642 0040\n1646 0000\n",
                 "1702 0040\n1706 0000\n1728 0040\n1732 0000\n" + presses(1770, 2050),
                 ((1, "a miss", "0-0"), (2, "a hit", "0-1"), (2, "a miss", "0-1")), 2)):
            pair = run(name, "metronome,0,2", "", METRONOME_TALK + pad1, pad2 + METRONOME_PAIR_LEAVE, 4000)
            made = {1: 0, 2: 0}
            counted = []
            for player, outcome, runs in stops:
                if player == 2 and made[2] == 0:
                    counted.append(r"minigame: player 2's turn, at vblank \d+$")
                made[player] += 1
                counted.append(rf"minigame: player {player}'s stop {made[player]}: {outcome}, runs {runs}, ")
            expect(name, pair, [
                r"match start: minigame metronome, terms 16, in field 237 at entrance 0",
                r"match: player 2 plays on the second controller",
                *counted,
                rf"minigame: 3 stops, runs {stops[-1][2]}$",
                rf"minigame over at vblank \d+: result {winner} ",
                r"Rematch / Leave \(2 players choose\)",
                r"player 2: Leave",
                r"match over \(Leave\): back to the kept game",
                r"the kept game is back at vblank 601$",
            ])
            pressed = [int(m.group(1)) for line in pair
                       if (m := re.search(r"minigame: stop \d+ pressed with the arm at step \d+, at vblank (\d+)", line))]
            turns = [int(m.group(1)) for line in pair
                     if (m := re.search(r"minigame: player \d's turn, at vblank (\d+)", line))]
            if len(pressed) != 3 or len(turns) != 1:
                raise AssertionError(f"{name}: {len(pressed)} stops pressed and {len(turns)} turns begun, not 3 and 1")
            if name == "metronome-one":
                # player 1's own press made the second stop; player 2's began the other turn and made its stop
                if (pressed[1] - 3) % 40 != 0 or (turns[0] - 1) % 40 != 20 or (pressed[2] - 3) % 40 != 20:
                    raise AssertionError(f"{name}: stops pressed at {pressed}, the turn at {turns}: not each on its "
                                         "player's own pad")

    def metronome_coms():
        # The port's COM at the metronome (the match's seats: p a player, c the COM). It takes a side's whole
        # turn, the bank's talk included, and stops the arm one step before the step it means to; a stop meant
        # for the middle (steps 12, 26 and 27, as a player's above) is a hit and any other a miss, however the
        # COM's draws fall. With a side the COM's the end's prompt is one player's, on either pad.
        coms = run("metronome-coms", "metronome,0,cc", "", "", METRONOME_PAIR_LEAVE, 4000)
        expect("metronome-coms", coms, [
            r"match start: minigame metronome, terms 112, in field 237 at entrance 0",
            r"minigame: the COM \(side 1\) presses with the arm at step \d+, for step \d+, at vblank \d+$",
            r"minigame: player 1's stop 1: ",
            r"minigame: player 2's turn, at vblank \d+$",
            r"minigame: the COM \(side 2\) presses with the arm at step \d+, for step \d+, at vblank \d+$",
            r"minigame: player 2's stop 1: ",
            r"minigame: \d+ stops, runs \d+-\d+$",
            r"minigame over at vblank \d+: result [123] ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",  # the one choice, here made on the second controller (the first presses nothing)
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        com_stops("metronome-coms", coms, (1, 2))
        if any("plays on the second controller" in line for line in coms):
            raise AssertionError("metronome-coms: a second player in a match between two COMs")

    def metronome_com():
        # A player against the COM: player 1's turn as in the first two-player match (a hit, then a miss), and
        # the COM takes the second turn by itself; player 1's presses do nothing in it.
        versus = run("metronome-com", "metronome,0,pc", "", METRONOME_TALK + "1598 0040\n1602 0000\n" + presses(1640, 2060) +
                     "3400 2000\n3406 0000\n3460 0040\n3466 0000\n", "", 4000)
        expect("metronome-com", versus, [
            r"match start: minigame metronome, terms 80, in field 237 at entrance 0",
            r"minigame: player 1's stop 1: a hit, runs 1-0, ",
            r"minigame: player 1's stop 2: a miss, runs 1-0, ",
            r"minigame: player 2's turn, at vblank \d+$",
            r"minigame: the COM \(side 2\) presses with the arm at step \d+, for step \d+, at vblank \d+$",
            r"minigame: player 2's stop 1: ",
            r"minigame: \d+ stops, runs 1-\d+$",
            r"minigame over at vblank \d+: result [123] ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        if 1 in com_stops("metronome-com", versus, (2,)) or 2 in com_stops("metronome-com", versus, (2,)):
            raise AssertionError("metronome-com: the COM made one of player 1's stops")

    def rps_com():
        # Rock-paper-scissors with the COM as side 1 (Fei) against player 2, who throws scissors each time: the
        # COM answers the husband's lines and draws its throws, and each throw goes to the side whose sign won.
        # The throws are drawn, so the match has no set length: player 2 throws until 3900, and the end asked
        # then makes the next throw the last (the opponent's match). A throw player 2 no longer makes is late,
        # and the COM's. Nothing is pressed from there to Leave (a direction would move the prompt's choice).
        beats = {"rock": "scissors", "scissors": "paper", "paper": "rock"}
        rps_com = run("rps-com", "rps,0,cp", "3900:2", "",
                      "".join(f"{v} 8000\n{v + 4} 0000\n" for v in range(1820, 3900, 30)) + RPS_PAIR_LEAVE, 7500)
        expect("rps-com", rps_com, [
            r"match start: minigame rps, terms 48, in field 7 at entrance 0",
            r"match: player 2 plays on the second controller",
            r"minigame: the COM \(side 1\) throws (rock|paper|scissors) at vblank \d+$",
            r"minigame: throw 1 to ",
            r"minigame over at vblank \d+: result 2 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",  # the one choice, player 2's own on the second controller
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        thrown, answered, counted = None, False, 0
        for line in rps_com:
            if m := re.search(r"minigame: the COM \(side 1\) throws (\w+) at", line):
                if thrown is not None:
                    answered = False  # (a tie before: this is the next throw)
                thrown = m.group(1)
            elif "minigame: player 2 throws scissors" in line:
                if answered:
                    thrown = None  # (a tie before)
                answered = True
            elif m := re.search(r"minigame: throw \d+ to (player 1|player 2|the opponent) ", line):
                won = 1 if m.group(1) == "player 1" else 2
                if thrown is None or (answered and (thrown == "scissors" or (beats[thrown] == "scissors") != (won == 1))):
                    raise AssertionError(f"rps-com: the COM's {thrown} against scissors, and the throw went to side {won}")
                if not answered and won != 1:
                    raise AssertionError(f"rps-com: a throw player 2 did not make went to side {won}")
                counted += answered
                thrown, answered = None, False
        if counted < 1:
            raise AssertionError("rps-com: no throw of the COM's against player 2's was counted")

    def cards_coms():
        # The card game with the COM on the near side: it takes "Start!" by itself, walks the row and presses
        # the piles' buttons as player 1 would. A card it plays goes on a pile whose top is one rank away (the
        # ace and the king are neighbours). Against the game's own COM across the table, then against player 2,
        # whose Leave on the second controller is the prompt's one choice.
        coms = run("cards-coms", "cards,2,cc", "3400:1", LEAVE, "", 5000)
        expect("cards-coms", coms, [
            r"match start: minigame cards, terms 34, in field 321 at entrance 6",
            r"minigame: the COM \(side 1\) (plays card|draws at|tries) ",
            r"minigame over at vblank \d+: result 1 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        cards_com("cards-coms", coms)
        if any("player 2" in line for line in coms):
            raise AssertionError("cards-coms: a second player in a match between two COMs")
        versus = run("cards-com", "cards,3,cp", "3400:2", "", PLAYER2 + LEAVE, 5000)
        expect("cards-com", versus, [
            r"match start: minigame cards, terms 51, in field 321 at entrance 7",  # (the fourth card player's)
            r"match: player 2 plays on the second controller",
            r"minigame: the COM \(side 1\) (plays card|draws at|tries) ",
            r"minigame over at vblank \d+: result 2 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        cards_com("cards-com", versus)
        if not any(re.search(r"player 2 walks from 0,310 to card 2 ", line) for line in versus):
            raise AssertionError("cards-com: player 2 did not walk the far side")

    def metronome_disc2():
        # From Disc 2, whose image has Disc 1's beside it: Disc 1 goes in for the match, the match plays as from
        # Disc 1, and Disc 2 comes back with the kept game.
        second = run("metronome-disc2", "metronome", "", METRONOME_DISC2, "", 2400, disc="us2")
        expect("metronome-disc2", second, [
            r"match start: minigame metronome, terms 0, in field 237 at entrance 0",
            r"stop 1: a miss, ",
            r"minigame over at vblank \d+: result 1 ",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        swaps = [line for line in (output / "metronome-disc2" / "port.log").read_text(errors="replace").splitlines()
                 if line.startswith("cd: disc ") and line.endswith(" put in for the reset")]
        if len(swaps) != 2 or "(Disc 1)" not in swaps[0] or "(Disc 2)" not in swaps[1]:
            raise AssertionError(f"metronome-disc2: Disc 1 in for the match, then Disc 2 back, expected: {swaps}")

    def pop():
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

    def pop2():
        # Merry Go Pop for two players: each walks their own character, the balloons each pops are counted apart
        # with the script's own points (their sum is the script's score), and the one with more points wins.
        pop2 = run("pop2", "pop,0,2", "", POP_PLAY, POP_PLAYER2, 7000)
        expect("pop2", pop2, [
            r"match start: minigame pop, terms 16, in field 127 at entrance 0, party 0,1,255",
            r"minigame: level Easy, at vblank \d+$",
            r"minigame: player [12] popped balloon \d+: [+-]\d+, ",
            r"minigame: the score is -?\d+$",
            r"minigame: player 1 popped -?\d+, player 2 -?\d+$",
            r"minigame over at vblank \d+: result 2 ",  # (player 2's jumps reach the balloons worth more)
            r"Rematch / Leave \(2 players choose\)",
            r"player 2: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        points = {1: [], 2: []}
        reached = {1: set(), 2: set()}
        for line in pop2:
            if m := re.search(r"minigame: player ([12]) popped balloon (\d+): ([+-]\d+), (-?\d+) - (-?\d+), ", line):
                points[int(m.group(1))].append(int(m.group(3)))
                reached[int(m.group(1))].add(int(m.group(2)))
                if [int(m.group(4)), int(m.group(5))] != [sum(points[1]), sum(points[2])]:
                    raise AssertionError(f"pop2: the running points do not add up at '{line}'")
        score = [int(m.group(1)) for line in pop2 if (m := re.search(r"minigame: the score is (-?\d+)$", line))]
        totals = [[int(m.group(1)), int(m.group(2))] for line in pop2
                  if (m := re.search(r"minigame: player 1 popped (-?\d+), player 2 (-?\d+)$", line))]
        result = [int(m.group(1)) for line in pop2 if (m := re.search(r"minigame over at vblank \d+: result (\d) ", line))]
        if len(points[1]) < 3 or len(points[2]) < 3 or totals != [[sum(points[1]), sum(points[2])]]:
            raise AssertionError(f"pop2: the balloons each popped ({points}) are not the match's totals ({totals})")
        if score != [sum(totals[0])]:
            raise AssertionError(f"pop2: the players' points ({totals}) do not add up to the script's score ({score})")
        if reached[1] != {16} or not {14, 31} <= reached[2] or reached[1] & reached[2]:
            raise AssertionError(f"pop2: player 1 reached {reached[1]}, player 2 {reached[2]}: not each their own")
        if result != [1 if totals[0][0] > totals[0][1] else 2 if totals[0][0] < totals[0][1] else 3]:
            raise AssertionError(f"pop2: result {result} with the points {totals}")

    def pop2_first():
        # With player 2 left where the game begins, out of every balloon's way, the balloons are player 1's alone.
        first = run("pop2-first", "pop,0,2", "", POP, "", 7000)
        expect("pop2-first", first, [
            r"match start: minigame pop, terms 16, in field 127 at entrance 0, party 0,1,255",
            r"minigame: player 1 popped balloon 16: \+10, 10 - 0, ",
            r"minigame: player 1 popped [1-9]\d*, player 2 0$",
            r"minigame over at vblank \d+: result 1 ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 1: Leave",
            r"the kept game is back at vblank 601$",
        ])
        if any("player 2 popped balloon" in line for line in first):
            raise AssertionError("pop2-first: a balloon was counted for a player 2 who never moved")

    def pop_coms():
        # Merry Go Pop between two COMs: each walks its own character round the ring and jumps into the balloons,
        # the barker's pages are theirs to turn, and the points are counted as two players' are.
        coms = run("pop-coms", "pop,0,cc", "", "", POP_COMS_LEAVE, 7300)
        expect("pop-coms", coms, [
            r"match start: minigame pop, terms 112, in field 127 at entrance 0, party 0,1,255",
            r"minigame: level Easy, at vblank \d+$",
            r"minigame: player [12] popped balloon \d+: [+-]\d+, ",
            r"minigame: the score is -?\d+$",
            r"minigame: player 1 popped -?\d+, player 2 -?\d+$",
            r"minigame over at vblank \d+: result [123] ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",  # the one choice, here made on the second controller
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        points = popped_by("pop-coms", coms)
        if len(points[1]) < 10 or len(points[2]) < 10 or sum(points[1]) <= 0 or sum(points[2]) <= 0:
            raise AssertionError(f"pop-coms: the COMs popped {points}: fewer than ten balloons each, or more lost than won")
        if any("plays on the second controller" in line for line in coms):
            raise AssertionError("pop-coms: a second player in a match between two COMs")

    def pop_com():
        # A player against the COM: player 1 as in the match alone (the balloon Fei stands in the way of), and the
        # COM plays the second character. The barker has more pages for the COM's score, each closed by a
        # confirm of player 1's; so from 6200 Right and a confirm alternate, 30 vblanks apart: a confirm closes a
        # page, and on the prompt the Right before it has moved the choice to Leave.
        versus = run("pop-com", "pop,0,pc", "", POP_PLAY +
                     "".join(f"{v} 2000\n{v + 6} 0000\n{v + 30} 0040\n{v + 36} 0000\n" for v in range(6200, 6801, 60)),
                     "", 7300)
        expect("pop-com", versus, [
            r"match start: minigame pop, terms 80, in field 127 at entrance 0, party 0,1,255",
            r"minigame: level Easy, at vblank \d+$",
            r"minigame: player 2 popped balloon \d+: [+-]\d+, ",
            r"minigame: player 1 popped -?\d+, player 2 -?\d+$",
            r"minigame over at vblank \d+: result 2 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        points = popped_by("pop-com", versus)
        if len(points[2]) < 10 or sum(points[2]) <= sum(points[1]):
            raise AssertionError(f"pop-com: the COM popped {points[2]} to the standing player's {points[1]}")

    def balloons_coms():
        # Whose Balloons between two COMs: each catches the balloons let go and takes each to its own child, and
        # a return counts for the side whose talk it was.
        coms = run("balloons-coms", "balloons,0,cc", "4400:1", BALLOONS_COMS_LEAVE, "", 6300)
        expect("balloons-coms", coms, [
            r"match start: minigame balloons, terms 112, in field 128 at entrance 0, party 0,1,255",
            r"minigame: level Easy, at vblank \d+$",
            r"minigame: player [12] caught balloon \d+, at vblank \d+$",
            r"minigame: player [12] returned a balloon: \d+ - \d+, at vblank \d+$",
            r"minigame: the time is up, at vblank \d+$",
            r"minigame: balloons returned \d+, bingos \d+$",
            r"minigame: player 1 returned \d+, player 2 \d+$",
            r"minigame over at vblank \d+: result [123] ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        counts = returned_by("balloons-coms", coms)
        if min(counts) < 3:
            raise AssertionError(f"balloons-coms: the COMs returned {counts}: fewer than three balloons each")

    def balloons_com():
        # The COM in player 1's place against a player 2 who never moves: the barker's pages and every balloon
        # are the COM's, and player 2's Leave is the prompt's one choice.
        versus = run("balloons-com", "balloons,0,cp", "4400:1", "", BALLOONS_COMS_LEAVE, 6300)
        expect("balloons-com", versus, [
            r"match start: minigame balloons, terms 48, in field 128 at entrance 0, party 0,1,255",
            r"match: player 2 plays on the second controller",
            r"minigame: player 1 caught balloon \d+, at vblank \d+$",
            r"minigame: player 1 returned a balloon: 1 - 0, at vblank \d+$",
            r"minigame: the time is up, at vblank \d+$",
            r"minigame over at vblank \d+: result 1 ",
            r"Rematch / Leave \(1 player choose\)",
            r"player 1: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        counts = returned_by("balloons-com", versus)
        if counts[0] < 3 or counts[1] != 0:
            raise AssertionError(f"balloons-com: the returns {counts}: the COM's fewer than three, or some a standing player's")

    def balloons():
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

    def balloons2():
        # Whose Balloons for two players: each catches a balloon of their own at the same moment and holds it, and
        # each gives theirs back to its child: a return counts for the player whose talk it was.
        both = run("balloons2", "balloons,0,2", "3700:1", BALLOONS2_START + BALLOONS2_FAR + BALLOONS2_CHILD + BALLOONS2_LAST,
                   BALLOONS2_NEAR + BALLOONS2_LEAVE, 5400)
        expect("balloons2", both, [
            r"match start: minigame balloons, terms 16, in field 128 at entrance 0, party 0,1,255",
            r"match: player 2 plays on the second controller",
            r"minigame: level Easy, at vblank \d+$",
            r"minigame: player 1 caught balloon 9, at vblank \d+$",
            r"minigame: player 2 caught balloon 8, at vblank \d+$",
            r"minigame: player 2 returned a balloon: 0 - 1, at vblank \d+$",
            r"minigame: player 1 returned a balloon: 1 - 1, at vblank \d+$",
            r"minigame: the time is up, at vblank \d+$",
            r"minigame: balloons returned 2, bingos 0$",
            r"minigame: player 1 returned 1, player 2 1$",
            r"minigame over at vblank \d+: result 3 ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 2: Leave",
            r"match over \(Leave\): back to the kept game",
            r"the kept game is back at vblank 601$",
        ])
        caught = [(int(m.group(1)), int(m.group(2))) for line in both
                  if (m := re.search(r"minigame: player ([12]) caught balloon (\d+), ", line))]
        if caught != [(1, 9), (2, 8)]:
            raise AssertionError(f"balloons2: the balloons caught ({caught}) are not one each, each their own")

    def balloons2_second():
        # Player 1 keeps the balloon caught and never takes it to its child: player 2's return wins the match.
        second = run("balloons2-second", "balloons,0,2", "3700:1", BALLOONS2_START + BALLOONS2_FAR + BALLOONS2_LAST,
                     BALLOONS2_NEAR + BALLOONS2_LEAVE, 5400)
        expect("balloons2-second", second, [
            r"minigame: player 1 caught balloon 9, at vblank \d+$",
            r"minigame: player 2 caught balloon 8, at vblank \d+$",
            r"minigame: player 2 returned a balloon: 0 - 1, at vblank \d+$",
            r"minigame: player 1 returned 0, player 2 1$",
            r"minigame over at vblank \d+: result 2 ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 2: Leave",
            r"the kept game is back at vblank 601$",
        ])
        if any("player 1 returned a balloon" in line for line in second):
            raise AssertionError("balloons2-second: a return was counted for player 1, who gave no balloon back")

    def balloons2_first():
        # With player 2 left where the game begins, player 1's catch and return win it.
        first = run("balloons2-first", "balloons,0,2", "3700:1",
                    BALLOONS2_START + BALLOONS2_NEAR + BALLOONS2_LAST + BALLOONS2_LEAVE, "", 5400)
        expect("balloons2-first", first, [
            r"minigame: player 1 caught balloon 8, at vblank \d+$",
            r"minigame: player 1 returned a balloon: 1 - 0, at vblank \d+$",
            r"minigame: player 1 returned 1, player 2 0$",
            r"minigame over at vblank \d+: result 1 ",
            r"Rematch / Leave \(2 players choose\)",
            r"player 1: Leave",
            r"the kept game is back at vblank 601$",
        ])
        if any("player 2 caught" in line or "player 2 returned a" in line for line in first):
            raise AssertionError("balloons2-first: a balloon was counted for a player 2 who never moved")

    # Each part plays matches of its own, in a folder of its own: side by side.
    xgrun.side_by_side([com, two, cards_looks, cards_looks_two, rps, rps_one,
                        metronome, metronome_one, metronome_coms, metronome_com, rps_com, cards_coms,
                        metronome_disc2, pop, pop2, pop2_first, pop_coms, pop_com,
                        balloons_coms, balloons_com, balloons, balloons2, balloons2_second, balloons2_first], each=2)

    print("The minigames' matches passed: the card game against the COM and with a second player on pad 2, "
          "and with a card player's look on either side, "
          "rock-paper-scissors against the game's opponent and between two players, each winning a match, "
          "the metronome with a hit and a miss, in turns between two players, each winning a match, and from "
          "Disc 2 with Disc 1 put in for the match, the COM at the metronome, at rock-paper-scissors, at the "
          "card table's near side and in the fair's two games, "
          "Merry Go Pop to the end of its time, alone and for two players with their balloons counted apart, "
          "Whose Balloons with a balloon caught and given back, alone and for two players with a balloon each.")


if __name__ == "__main__":
    main()
