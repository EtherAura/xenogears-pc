English | [日本語](extras-ja.md)

# Extras

The extras read your disc images and use the game's own code to load,
animate and draw what they show. F1 > Extras opens the hub while the game is
paused. It groups Battle modes, Media, Reference and Tools. Start
`xenogears --extras` to browse the disc without starting a game. Builds made
with `-DXG_EXTRAS=ON` have the hub.

![The extras](img/extras-home.png)

## Assets

![A portrait as a TIM picture](img/extras-browser.png)

Both discs' files, with their kinds, bundles, LZSS, TIM pictures, models and
sound banks, and export.

![The same file in hex](img/extras-browser-hex.png)

## Visuals

![The visual library](img/extras-visuals.png)

![Fei's field sprite](img/extras-sprites.png)

Sprites: every frame, facing and palette, animated by the game's sprite code.
PNG export of a frame, a sheet or an animation.

![A field NPC](img/extras-sprites-npc.png)

![Fei's battle sprite](img/extras-sprites-battle.png)

Field NPCs by room, and battle sprites.

![Weltall](img/extras-models.webp)

Models: Gears, enemies, arenas, field and world map models, with glTF export.

![A battle arena](img/extras-models-arena.webp)

![A Gear's animation programs](img/extras-animations.png)

Animations: Gear programs, Battling clips and field MIMe targets. A clip
that ends holds its last pose for about a second before it plays again; the
ones the game loops go round without a pause.

![Battle effects](img/extras-battlefx.webp)

Battle effects: ability sprites, effects and Gear trails.

![A field with its walkmesh, triggers and exits](img/extras-maps-walkmesh.png)

Map viewer: fields with the walkmesh, triggers, exits and actors marked,
from the game's camera or a free one.

![A field from a free camera](img/extras.png)

![The world map](img/extras-maps-world.png)

The world map from a free camera, and a top-down overview with PNG export.

![A movie](img/extras-gallery-movie.png)

Gallery: the movies, played by the game's own movie player.

![Portraits](img/extras-gallery-pictures.png)

Portraits and event pictures.

![Scenes](img/extras-gallery-scenes.png)

Scenes starts the game at a chosen cutscene.

## Jukebox

![The jukebox](img/extras-jukebox.png)

Music, sound effects and movie music, played by the game's own sound driver,
with WAV export.

## Bestiary

![An enemy in the bestiary](img/extras-bestiary.png)

Every enemy: its numbers, weaknesses, drops, attacks and where it appears.
Everything, or only what you have met (My progress).

![An enemy's attack in the battle scene](img/extras-bestiary-battle.webp)

An attack played in the battle scene.

## Tables and scripts

![Playback rates](img/extras-tables.png)

Tables: names, music, sounds and rates read from the disc and the game's
code, with TSV export.

![A room's actor routines](img/extras-scripts.png)

Scripts: a room's actor routines, variables, a trace and the dialogue history.

**Tools → Exports** shows the current export folder. Use it to choose another
folder, restore the default or open the folder.

## Battle arena

![F1 > Extras](img/extras-f1.png)

In **F1 → Extras → Battle modes → Battle arena**, choose **Local play** or
**Online play** for Gear Battling. For online matches, one player hosts and
the other joins using the host's address, port and session code. Once
connected, choose **BONUS BATTLING → PLAYER1 VS PLAYER2**.
**Battle modes → Versus battle** lists the local and online match types.
Open a match type to set it up. The bottom box describes the selected control.
When a match ends both players choose **Rematch** or **Leave**. Leave goes
back to where you were.

In a **Versus battle** player 2 fights your party with the second controller:
an enemy formation, with attacks selected in a battle window and targets
selected with the battle cursor; a **Mirror match**, your party
against a copy of itself; or **Party vs party**, where each player picks a
memory-card save and up to three of its members, with their levels,
equipment, abilities and items as saved. Edited saves are accepted.

In a mirror match or party vs party each player sees their own side's HP and
EP: on one screen the status bar shows the side whose turn it is.
**Opponent's HP and EP** (off by default) shows the other side's in the enemy
information window (Select). **Battle music** plays any of the jukebox's
songs, and **Battle stage** sets where a mirror match or party vs party is
fought, from 17 places in the game.

Either side of a versus battle can be the COM's: set **Side 1 fights by** or
**Side 2 fights by** to COM for a player against the COM, or the COM against
the COM. Enemies on a COM side take their own turns as in the game. Party
members attack with the Deathblows they have learned, heal and revive with
their Ethers and items, spend stored AP on combos, and call their Gears where
the battle allows it; in a Gear they follow attacks with Deathblows, cast
Ethers, switch the Booster on and charge. **COM level** is Easy, Normal or Hard.
With **Show COM turns** on, a COM fighter opens its command ring and makes its
choices at a player's pace; off, it acts at once. Online the host's choices
hold for both players, so each can bring a save and watch the two parties
fight. In the Battle arena, **Match** starts Battling at Player 1 vs COM,
Player 1 vs Player 2 or COM vs COM.

Online play supports Gear Battling, versus battles against an enemy formation,
party vs party, custom enemy teams, and the minigames (under
**Minigames**).
One player hosts and the other joins with the same
session word (UDP port 7461 by default). In party vs party each player brings a
party from a save on their own machine; the other player's party is not
verified, only kept within the game's ranges, and the host's battle music,
battle stage and Opponent's HP and EP hold for both. The mirror match is on one
machine for now. Each player keeps their own text language, and players with
different translations play together, patched discs included; loading from the
disc is faster in a session. A mod that changes the game itself, such as
Perfect Works, needs the same disc image on both sides.

![Battling from the battle arena](img/extras-battling.webp)

Weltall against Heimdal in Battling. **Every Gear** offers all 49 Gears, not
only those the story has reached.

## Minigames

**Battle modes → Minigames** plays the game's own minigames as matches, from
anywhere in the game. For now it has the Thames' card game, the Lahan house's
rock-paper-scissors, the Nortune metronome, and Merry Go Pop and Whose
Balloons from the Bledavik fair. Each runs as it does in the story, with its
own result. When it ends, choose **Rematch** or **Leave**.
Nothing won or lost is kept: your game comes back as it was.

Rock-paper-scissors, the metronome and the two fair games are played from
Disc 1, where their places are. With Disc 2 in the drive, the port puts Disc 1
in for the match and Disc 2 back when you leave. It uses the image of Disc 1
found beside Disc 2's, or the one chosen under **F1 → System → Discs and
BIOS**. With no image of Disc 1, the page says so and the match does not
start. The card game is played from either disc.

Every minigame also has **Online play** in the **Match** row. One player
hosts and the other joins, with the
session code, port and address as for the other online matches. The host is
player 1 and chooses the minigame. The player who joins is player 2, and also
chooses **Minigames** and **Online play** before joining. Player 2's buttons
are the same as with two players on one device. Both players choose Rematch
or Leave. After Leave, or if the connection is lost, each player's own game
comes back as it was.

**Rock-paper-scissors** is Fei against the husband in the Lahan house, who
plays as he does in the story. Choose Rock, Scissors or Paper before the count
ends: a late choice loses the throw, and a tie is thrown again. The score
shows between throws, and the first to win five throws takes the match.

With **Player 1 vs Player 2**, the second controller plays the husband. Both
players choose at the same time, unseen: Up for Rock, Left or Right for
Scissors, Down for Paper. A window shows who has chosen, never what. A player
who chooses nothing in time loses the throw; if neither chooses, the throw is
taken again. The keyboard can be player 2's here too. With **Online play**,
the player who joins plays the husband.

**The metronome** is the Metronome Piggy Bank in Nortune. The bank swings its
arm, and the confirm button stops it. A stop in the middle is a hit: the bank
pays and counts your run of hits, with the game's own messages for the long
runs. As in the story, the arm stops a moment after the press, so press just
before the middle. After each stop the bank asks whether to go on. The match
ends when you stop there, and its result is your longest run.

With **Player 1 vs Player 2**, two players take turns at the same arm, five
stops each. A stop is made on the controller of the player whose turn it is,
and the bank's messages follow that player's own run. After each stop a window
shows the score and who is next: that player's confirm button lets the arm
swing on from where it stopped, and their next press stops it. The player with
more hits wins; equal hits are a draw. With **Online play** the turns are the
same, each player on their own machine.

**Merry Go Pop** is the balloon game in the Bledavik fair's tent. Balloons
fly out from the middle of the floor: run or jump into them to pop them before
the time is up, a little over a minute. Blue balloons score 10, green 20,
yellow 40 and red 80. Any balloon can come out white, and a white one takes
100 away. **Difficulty** is the level the game's barker asks about: on
**Hard**, coloured lights hide the balloons' colours. With **One player**, the
match's result is your score.

With **Player 1 vs Player 2**, both players are in the tent at once. The
second controller moves the party's second member, with the same buttons as
player 1's: the directions, run and jump. A party of one is joined by Elly, or
by Fei when Elly leads it. Both players pop the same balloons, and a balloon
counts for the player who reaches it first. The barker gives the total, as in
the story; the match's result is each player's own points, and the player with
more wins. With **Online play**, the host plays Fei and the player who joins
plays Elly, each on their own machine.

**Whose Balloons** is the tent's other game. Children float
down and let their balloons go. Jump into a balloon to catch it, and it
follows you; then talk to the child it belongs to, who takes it back. Another
child says it is not theirs, and you can hold only one balloon at a time.
Every balloon returned lights or darkens a random panel of the floor, and a
full line of lit panels is a bingo. The time is about a minute and a half. On
**Hard**, eleven children drop in, not six. With **One player**, the match's
result is the balloons returned and the bingos.

With **Player 1 vs Player 2**, both players are in the tent at once, as in
Merry Go Pop: the second controller moves the party's second member. Each
player holds one balloon of their own, and a free balloon goes to the player
who reaches it first. A child answers the player who talks to them, and either
player's confirm button closes a child's window. The board and its bingos are
shared. The match's result is the balloons each player returned, and the
player who returned more wins. With **Online play**, the host plays Fei and
the player who joins plays Elly.

**The card game** is played against the COM, against a second player on the
same device, or online:

- **Player 1 vs COM**: the COM plays as any of the game's five card players:
  the boy at the supply entrance, the man in the beer hall, Big Joe, Queenie
  or Kanna.
- **Player 1 vs Player 2**: the second controller plays the far side of the
  table, as the card player you pick. Left and Right walk to the next card;
  L1 and R1 play it on the left or the right pile, as player 1's do. The
  keyboard can be player 2's (**Player 2 on the keyboard**); player 1 then
  plays on the gamepad. Both players choose Rematch or Leave.
- **Online play**: the host picks the card player that player 2 plays as.
