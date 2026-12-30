English | [日本語](extras-ja.md)

# Extras

**F1 > Extras** pauses the game. Choose Battle modes, Minigames, Media,
Reference, Tools or Debug menu. On desktop, `xenogears --extras` opens the
disc browser and viewers without starting a game. Use F1 for matches.
Extras need a build with `-DXG_EXTRAS=ON`.

Use **F1 → Search** to open a page by name. Try **Attack viewer** or
**Battle Gear models** to go straight to a page in the Visual library.
You can also open the Gallery’s **Movies**, **Pictures** and **Scenes**
tabs directly. **Bookmarks** appears once you’ve saved a bookmark.

![The extras](img/extras-home.png)

## Debug menu

With a disc selected, open **Extras > Debug menu** before you start
or from F1 during play. If a game is running, you must confirm first.
Opening the menu ends that game without saving. Your memory card saves stay
intact.

Choose Field, Battle, Worldmap, Battling, Menu or Movie to start that mode
from a fresh boot. Cancel returns to Extras with Debug menu selected.
Save states and achievements pause until you return to the title screen,
load a memory card save or restart. A reset starts normally. Debug menu is
unavailable while connecting or playing online.

## Assets

![A portrait as a TIM picture](img/extras-browser.png)

**Tools → Asset browser** lets you inspect and export files from either
disc, including pictures, models and sounds.

![The same file in hex](img/extras-browser-hex.png)

## Visuals

Open **Media → Visual library**.

![The visual library](img/extras-visuals.png)

![Fei's field sprite](img/extras-sprites.png)

View sprites frame by frame or in motion. Save a frame or sheet as a PNG,
or an animation as a **PNG sequence**.

![A field NPC](img/extras-sprites-npc.png)

![Fei's battle sprite](img/extras-sprites-battle.png)

Field NPCs by room, and battle sprites.

![Weltall](img/extras-models.webp)

Models: Gears, enemies, arenas, field and world map models, with glTF export.

![A battle arena](img/extras-models-arena.webp)

![A Gear's animation programs](img/extras-animations.png)

Watch Gear and Battling animations and changes in field models. With
looping on, a clip that ends holds its last pose for about a second before
repeating. Animations that loop in the game repeat without a pause.

![Battle effects](img/extras-battlefx.webp)

Try **Ability effects**, **Common effects** and **Gear trails**.

**Attack viewer** plays character, Gear and enemy moves in a battle arena.
Some moves need their story scene and can't play here. Press Square to
pause or resume and Triangle to step one frame. You can slow a move to
half or quarter speed, repeat it, or save a PNG or a silent GIF of up to
20 seconds.

![A field with its walkmesh, triggers and exits](img/extras-maps-walkmesh.png)

**Map viewer** needs Disc 1. See where you can walk, what triggers events,
who is in the room and where the exits are. Use the game's camera or move
it yourself.

![A field from a free camera](img/extras.png)

![The world map](img/extras-maps-world.png)

The world map from a free camera, and a top-down overview with PNG export.

![A movie](img/extras-gallery-movie.png)

**Media → Movies and pictures** opens the **Gallery**. Movies play from the disc.

![Portraits](img/extras-gallery-pictures.png)

Portraits and event pictures.

![Scenes](img/extras-gallery-scenes.png)

**Save before starting a scene.** In **Scenes**, starting the game at a
cutscene ends your current game. **Play this scene** uses a verified
start. With **Try this start** you may need to move or talk to someone.
Some scenes need story events that haven't happened.

## Jukebox

![The jukebox](img/extras-jukebox.png)

Music, sound effects and movie music, played by the game's own sound driver,
with WAV export.

## Bestiary

![An enemy in the bestiary](img/extras-bestiary.png)

In **Reference → Bestiary**, open **Overview**. **Everything** shows all
enemies on your discs. With **My progress**, meeting an enemy reveals
its name, picture and locations.
Defeating it reveals its stats, weaknesses, drops and attacks.

Load your game and choose **Fight** on an enemy you've met to face it with
your party. Some story enemies can't fight outside their event. Choose
**Rematch** to fight again or **Leave** to return to your game. Nothing
won or lost carries over.

![An enemy's attack in the attack viewer](img/extras-bestiary-battle.webp)

An attack played in the attack viewer.

## Treasure

While exploring the field, press **Select + Cross** to pause and see
the current area's items. Press the same buttons again to resume.
The four full Enhanced presets enable **Controls → Controller → Treasure
shortcut**. You can turn it off and still use **F1 → Extras → Reference
→ Treasure** or search for **Treasure**.

In Extras, choose **This game** or a save on either memory card. The list
shows areas you’ve reached. Open one to see all its rooms with treasure,
including rooms you haven’t entered. The count and percentage include
both chests and one-time gifts.

Both lists show **?** in place of an item’s name until you find it.
To see names in advance, turn on **Show unfound item names** on the
Treasure page. You can also find this setting in **F1 → Search** by
typing **unfound**. Applying a preset keeps your choice.

The list needs your Disc 1 image, even on Disc 2. Loose items count as
chests. Money and finds without a clear mark in the save are excluded.
Some places and rewards may no longer be accessible.

## Tables and scripts

![Playback rates](img/extras-tables.png)

**Reference → Game tables** lists items, enemies, shops, music and more.
Export a table as a tab-separated file (TSV).

![A room's actor routines](img/extras-scripts.png)

**Tools → Scripts and dialogue** shows what the people and objects in a
room do, the values the game tracks and the dialogue history.

**Tools → Exports** shows the current export folder. Use it to choose another
folder, restore the default or open the folder.

## Battle arena

![Battle arena set to Local play](img/extras-f1.png)

**F1 → Extras → Battle modes → Battle arena** opens Gear Battling.
Choose **Local play** or **Online play** under **Play mode**. Once
connected, choose **BONUS BATTLING → PLAYER1 VS PLAYER2**.

Open **Battle modes → Versus battle** and choose a match under **Local play**
or **Online play**. Locally, player 2 can use a second controller or
**Player 2 on the keyboard** with player 1 on a gamepad.

- **Enemy battle** lets player 2 command a **Preset formation**. To build
  enemy teams for one or both sides, set **Enemy team** to **Custom teams**.
- **Mirror match** pits your party against a copy of itself (local only).
- **Party vs party** lets each player bring a party of their own.
- **Mixed teams** lets characters and enemies fight together on foot.
  Online, each player brings a party, adds enemies if desired and reviews
  the teams before confirming.

**Practice battle** is under **Local play**. The enemy never acts and HP,
EP, fuel and items aren't used up. **Enemy info** and your party's **Turn
order** work here. Escape always works. If **Allow dismounting** replaces
Escape with Special in a Gear, dismount first or choose **Leave the match**
in F1. Where available, **Start in Gear** puts compatible fighters in their
Gears and **Enable Gear** lets you call a Gear during battle.

Choose one to three members from a memory card save, with their levels,
equipment, abilities and items. Edited saves must stay within the game's
ranges. Or choose **Ready-made heroes** at the top of the party list,
also available in Practice battle and Boss gauntlet. Choose one to three
characters at levels 1 to 99, with one form each of Citan and Emeralda at
most. **Equipment** offers **As in the story**, **Stronger** (shops a few
chapters ahead) or **The best there is**. **Items** gives you **None**,
**A few** (three of each) or **Plenty** (nine of each).

![Ready-made heroes in Party vs party](img/extras-heroes.png)

**Change equipment** opens the game's own menu with these heroes and everything
they can wear in the bag. What you change on its Equip and Gear pages stays
with them. **Change Gear frames, engines and armor** opens the game's Gear shop
in the same way. Your own game waits meanwhile and comes back as it was. Open a
hero's level and equipment to see what they wear, to give that hero a level of
their own or to choose another Gear. Where both sides bring a party on one
machine, **Level** can also be **As the other side**. Heroes without a level
of their own take the other party's average level, whether that party comes
from a save or is ready-made too. If both sides choose this setting,
player 1's level counts for both.

![Elly's weapons in the game's own menu](img/extras-heroes-menu.webp)

In Mirror match and Party vs party the status bar on a shared screen
follows the player whose turn it is. **Opponent's HP and EP** starts off.
Turn it on and tap Select for the opponent's HP and, where there's room,
EP for fighters on foot who have it. **Battle stage** offers 18 locations.
**Battle music** previews a song as you highlight it.

**Equal party rules** in Mirror match, Party vs party and Mixed teams starts
off. Turn it on to give player 2's party the same attack bonuses as player
1's. Called Gears then take free spots, and fallen members keep theirs.
Online, the host's choice counts for both.

Set **Side 1 fights by** or **Side 2 fights by** to **COM** to let the
computer play either or both sides. Enemies use their usual moves. Party
members can use Deathblows and Ethers. On **Normal** and **Hard** they can
also heal, revive, use combos and call Gears. On **Hard** they can switch
on the Booster. **COM level** also offers **Easy**. **Show COM turns**
lets you watch the computer choose commands. In Battle arena, **Match**
can take you straight to Player 1 vs COM, Player 1 vs Player 2 or COM vs COM.

At the end of a two-player match, both players choose **Rematch** or
**Leave**. Leave returns you to your game. The menu or result stays on
screen while the match loads. How long it takes depends on your device.

**Online play.** Use the same game version and disc region. One player
hosts. The other enters the host's address and port (UDP 7461 by default).
Enter the same **Session code** on both devices. Each player can see the
other's IP address. The host chooses the gameplay settings. In Party vs
party the host can also match ready-made heroes to the other party's
average level with **As the other side**.

Conversations the game waits for use each player's disc. Other text keeps
the chosen language. Translated discs can play together. If play falls
out of step, try the same image. For a mod that changes gameplay, use the
same image on both sides. Second language, swapping languages, Turn order
and the free camera are off online. While connecting or playing online,
save states, rewind, Photo mode, memory cards, restarting and the Debug
menu are unavailable.

![Battling from the battle arena](img/extras-battling.webp)

Weltall against Heimdal in Battling. **Every Gear** offers all 49 Gears, not
only those the story has reached.

## Minigames

**F1 → Extras → Minigames** offers the Thames' card game, the Lahan house's
rock-paper-scissors, the Nortune metronome, and Merry Go Pop and Whose
Balloons from the Bledavik fair. When a match ends, choose **Rematch** or
**Leave**. You return to your game with nothing won or lost.

Rock-paper-scissors, the metronome and the two fair games are played from
Disc 1, where their places are. With Disc 2 in the drive, the port puts Disc 1
in for the match and Disc 2 back when you leave. It uses the image of Disc 1
found beside Disc 2's, or the one chosen under **F1 → System → Discs and
BIOS**. With no image of Disc 1, the page says so and the match does not
start. The card game is played from either disc.

In local play, **Side 2 is played by** starts at **COM** for cards and
rock-paper-scissors, and **Nobody** for the metronome and the two fair
games. Choose **Player 2** for a second player. With **Player 2** or
**COM** on side 2, **Side 1 is played by** lets the computer play your
side too. Set both to **COM** to watch.

In cards and rock-paper-scissors the computer on side 2 is the game's
own opponent. The other computer players use the same buttons as you.
**COM level** sets their skill, except in rock-paper-scissors, where
throws are random. Locally, both players choose Rematch or Leave. With
a computer player, one choice decides.

**Play mode** has **Local play**, on this device, and **Online play**. Online,
one player hosts and the other joins, with the session code, port and address
as for the other online matches. The host is player 1 and chooses the
minigame. The player who joins is player 2, and also chooses **Minigames** and
**Online play** before joining. Player 2's buttons are the same as with two
players on one device. The host can give a side to the COM, where the
minigame has a COM for that side; the player whose side it takes watches the
match. A small mark shows you which character is yours; the other player does
not see it, and **Mark your character** turns it off. At the metronome there
is one character for both, and no mark. Both players choose Rematch or Leave.
After Leave, or if the connection is lost, each player's own game comes back
as it was.

The card game, the metronome and the two fair games let you choose who plays.
**Player 1 plays as** lets you choose a playable character, wherever your
game is, and the card game and the fair games have **Player 2 plays as** for
the second side. Where the COM plays a side, the row is **COM plays as**
(**COM 1 plays as** and **COM 2 plays as** where it plays both).
Locally, player 1 defaults to your party's leader and a fair game's player 2
to its second member or Elly. Rock-paper-scissors is always Fei's game. With
**Online play**, each player chooses their own character on their own machine,
and the host chooses the COM's. If both players choose the same one, the host
plays it and the game picks another for the player who joins.

**Rock-paper-scissors** is Fei against the husband in the Lahan house, who
plays as he does in the story. Choose Rock, Scissors or Paper before the count
ends: a late choice loses the throw, and a tie is thrown again. The score
shows between throws, and the first to win five throws takes the match.

With **Player 2** on the second side, the second controller plays the husband.
Both players choose at the same time, unseen: Up for Rock, Left or Right for
Scissors, Down for Paper. A window shows who has chosen, never what. A player
who chooses nothing in time loses the throw; if neither chooses, the throw is
taken again. The keyboard can be player 2's here too. With the **COM** on the
first side, it throws for Fei, each sign as often as the others. With
**Online play**, the player who joins plays the husband.

**The metronome** is the Metronome Piggy Bank in Nortune. The bank swings its
arm, and the confirm button stops it. A stop in the middle is a hit: the bank
pays and counts your run of hits, with the game's own messages for the long
runs. As in the story, the arm stops a moment after the press, so press just
before the middle. With **Nobody** on the second side, the bank asks after
each stop whether to go on. The match ends when you stop there, and its
result is your longest run.

With **Player 2** on the second side, two players have one turn each at the
same arm, player 1 first. A turn lasts until that player's first miss, and the
bank's messages follow that player's own run. After each stop a window shows
both runs and who is next: that player's confirm button lets the arm swing on
from where it stopped, and their next press stops it. The player with the
longer run wins; equal runs are a draw. The **COM** takes a side's turn the
same way, and misses less often at a higher **COM level**. With **Online
play** the turns are the same, each player on their own machine.

**Merry Go Pop** is the balloon game in the Bledavik fair's tent. Balloons
fly out from the middle of the floor: run or jump into them to pop them before
time runs out. Balloons score 10, 20, 40 or 80 points. White ones cost
you 100. **Difficulty** is the level the game's barker asks about: on
**Hard**, coloured lights hide the balloons' colours. With **Nobody** on the
second side, the match's result is your score.

With **Player 2** on the second side, both players are in the tent at once.
The second controller moves player 2's character, with the same buttons as
player 1's: the directions, run and jump. Both players pop the same balloons,
and a balloon counts for the player who reaches it first. The barker gives the
total, as in the story; the match's result is each player's own points, and
the player with more wins. With **Online play**, each player moves their own
character on their own machine.

The **COM** goes for a nearby balloon it can reach and jumps if needed.
It skips white balloons. On **Easy** it rests after each pop and may hit
a white one on the way. On **Normal** it rests less and tries to avoid
them. On **Hard** it keeps moving and favours higher scores for the
distance travelled.

**Whose Balloons** is the tent's other game. Children float
down and let their balloons go. Jump into a balloon to catch it, and it
follows you; then talk to the child it belongs to, who takes it back. Another
child says it is not theirs, and you can hold only one balloon at a time.
Every balloon returned lights or darkens a random panel of the floor, and a
full line of lit panels is a bingo. Six children drop in on **Easy** and
eleven on **Hard**. With **Nobody** on side 2, the result shows how many
balloons you returned and how many bingos you made.

With **Player 2** on the second side, both players are in the tent at once, as
in Merry Go Pop: the second controller moves player 2's character. Each
player holds one balloon of their own, and a free balloon goes to the player
who reaches it first. A child answers the player who talks to them, and either
player's confirm button closes a child's window. The board and its bingos are
shared. The match's result is the balloons each player returned, and the
player who returned more wins. With **Online play**, each player moves their
own character.

The **COM** catches the nearest free balloon and takes it to its child. On
**Easy** it walks, rests after each catch and takes one balloon in three to
another child first; on **Normal** it runs, with a short rest after a catch;
on **Hard** it runs and never rests.

**The card game** is played against the COM, against a second player on the
same device, or online. Each side can choose a playable character
or one of the game's five card players: the boy at the supply
entrance, the man in the beer hall, Big Joe, Queenie or Kanna. On your side
of the table, a card player walks as fast as Fei.

- **COM** on the second side: the game's own COM plays the far side of the
  table. **COM plays like** chooses which of the five card players it plays
  like, from the easiest to the hardest, whoever it plays as. Until you
  choose under **COM plays as**, it is that card player.
- **Player 2** on the second side: the second controller plays the far side.
  Left and Right walk to the next card; L1 and R1 play it on the left or the
  right pile, as player 1's do. The keyboard can be player 2's (**Player 2 on
  the keyboard**); player 1 then plays on the gamepad. Until you choose under
  **Player 2 plays as**, player 2 is one of the card players.
- **COM** on the first side: the port's COM plays your side of the table. It
  chooses as the game's own card players do: now and then it tries a card
  blind or waits, and otherwise it looks at the cards, plays the nearest one
  that fits, or draws on an empty place. A higher **COM level** looks more
  often and rests less, and on **Hard** it runs. With a COM on both sides the
  rows are **COM 1 level**, for the near side, and **COM 2 plays like**.
- **Online play**: the player who joins plays the far side, as the character
  chosen on their own machine.
