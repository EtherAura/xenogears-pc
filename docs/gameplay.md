English | [日本語](gameplay-ja.md)

# Gameplay

The boss camera fix is on by default. Other gameplay options default to the original values.

![F1 > Gameplay](img/gameplay-menu.png)

## Battle speed

![The same battle at 1x and 4x](img/clip-battle-speed.webp)

The same battle at 1x and 4x. Turns, damage and random rolls are the same,
only sooner; music keeps its tempo. Menus, target selection and dialogue
stay at 1x. F1 > Gameplay > Speed > Battle speed: Off, 1x, 2x, 4x.

![Battle speed stepped to 2x](img/gameplay.png)

In a battle, Tab (or Select + R2) steps 1x, 2x, 4x, with a note in the corner.
Space toggles Battle speed and Field speed together.

## Battles

![F1 > Battles](img/gameplay-menu-battles.png)

F1 > Battles. **Difficulty** sets Normal or Hard, Retry lost battles and, in
Advanced settings, a multiplier for each enemy stat (25% to 400%).
**Encounters and rewards** sets Random encounters and multipliers for EXP and
gold, random and story battles apart (0% to 1000%). **In battle** holds Enemy
info, Turn order, Turns shown, Deathblow learning, Deathblow hints,
Uninterrupted combos and Disable battle flashes.

The **Enhanced** presets (Normal, Hard and both Undub versions) set random
encounters to 25% of the original rate. Each random battle gives four times
the EXP and gold. Story and boss battles keep their original rewards.
Each attack gives four times the usual Deathblow practice in every battle.
Enemy HP appears only after you have defeated that type of enemy.

![Enemy info at Normal and Hard](img/gameplay-enemy-info.png)

With **Enemy info** on, tap Select alone to show or hide enemy names, HP
and statuses at the bottom center of the battle in up to two columns.
Hidden enemies stay off the list. When you target a single enemy, only
that enemy appears. With **HP once beaten**, HP stays hidden until you've
beaten that kind of enemy. Here is the same enemy at Normal and at Hard.
F1 > Battles > In battle > Enemy info
(Off, Always, HP once beaten) and F1 > Battles > Difficulty > Difficulty
(Normal, Hard).

![The purple frame in the column on the right marks the enemy under the arrow](img/gameplay-turn-order.png)

Turn order in Blackmoon Forest after a tap of Select. It's Citan's turn.
His target is second in the column.

Turn order is off by default. With **After Select**, tap Select on its
own to show or hide the order in each battle. With **Always**, it stays
on for the whole battle. The column on the right starts with whoever acts
now. That picture pulses like the portrait in the game. A purple frame
marks the enemy the arrow points to. The column disappears if it would
cover a game window. If Enemy info is on, Select opens and closes it in
either mode.

Darker pictures, shown only in the first five places, are estimates
because the game sets part of each wait at random only when a turn ends.
**Turns shown** sets the limit from 3 to 8 (default 8). In Gear battles, at
most 6 turns are shown so the column clears the Gear status display. The list
ends as soon as everyone still fighting has appeared. A fast fighter can appear
twice before then. The order can change if someone slows down, speeds up,
falls asleep or is knocked out. In a few boss fights, a script restarts
everyone's wait once, which can also change the order. You never see what
an enemy will do. Turn order is off in versus battles and online. In Practice
battle, it shows your party's turns.
F1 > Battles > In battle > Turn order and Turns shown.

![EXP at 100% and 400%](img/gameplay-rewards.png)

The same battle with EXP from random battles at 100% and 400%.
F1 > Battles > Encounters and rewards > EXP from random battles.

![Retry or Game over](img/gameplay-retry.webp)

Retry lost battles: fight again from the battle's start, with the items, HP
and Gears you had. F1 > Battles > Difficulty > Retry lost battles.

Random encounters: a slider from 0% (off) to 400% (100% is the original rate).
Story battles still happen. F1 > Battles > Encounters and rewards > Random
encounters.

Cheats, each off by default: Invincible party (no damage on foot or in a
Gear, and no status knocks anyone out), Infinite EP and Infinite Gear fuel
(full in every battle, and nothing uses them up), Items not used up (in
battle and from the menu) and One-hit kills (in random battles or in all
battles). Story battles you are meant to lose stay as they are, and no cheat
applies in a versus match. Online, both players use the host's.
F1 > Battles > Cheats.

## Changing discs

The game asks for Disc 2 at the end of Disc 1, and for the other disc when
you load a save made on it. The port puts the other disc in by itself. It
looks beside the disc you started with: in its folder, the folder above it,
and the folders in that. It reads what is on each image, so file names do not
matter. A `.pbp` that holds both discs gives the other disc itself.

If none is there, a box over the game's insert-disc screen asks for it:
**Choose its image...** picks the `.cue`, `.bin`, `.iso`, `.chd` or `.pbp`, and **Search a folder...**
looks through a folder. The disc goes in at once and is used again at the next
start. **Not now** leaves the game waiting: F1 > System > Discs and BIOS sets
the image later, and F2 swaps discs while the game asks for one. On Android,
the other disc is found in the disc folder; if it is not there, **Choose its
image...** opens the system's file picker: choose the disc's `.bin`, `.iso`, `.chd` or `.pbp`.

## Memory cards

The port uses raw 128 KB PlayStation memory card images (`.mcd`, `.mcr`, `.mc`,
`.srm`): the same format as DuckStation, Mednafen/Beetle PSX, PCSX-Redux and
original hardware dumps. Saves are compatible both ways — a card or save made in
the port loads back in an emulator or on a PlayStation (rename `.mcd` to `.mcr`
if another tool expects it). US builds use US saves (`BASLUS-00664...`) and
Japanese builds use Japanese saves (`BISLPS-01160...`).

Default cards are `card1.mcd` and `card2.mcd` in `~/.local/share/xenogears/`
(Windows: `%APPDATA%\xenogears\`). F1 > Memory cards swaps the image in
either slot while the game is paused, lists saves on the card, imports and
exports single saves (`.mcs`, plus import of 54-byte header saves such as
Xploder/Action Replay), and restores from the last ten automatic backups kept
beside each image (`<image>.backups/`). Container formats with extra headers
(`.gme`, `.vmp`, `.psv`) need to be converted to a raw 128 KB image or `.mcs`
first.

The command line manages cards without starting the game:

```sh
xenogears --card list   1
xenogears --card export 1 BASLUS-006640 save.mcs
xenogears --card import 1 save.mcs [--replace]
xenogears --card delete 1 BASLUS-006640
xenogears --card format 1
```

Pass `1`, `2`, or a path to a 128 KB card image. `card1` and `card2` in
`settings.ini`, and the `XG_CARD1`, `XG_CARD2` and `XG_CARD_DIR` environment
variables, set the card paths.

## Save states and rewind

![F1 > Save states](img/gameplay-states.png)

There are 30 slots, each with a picture. F7 saves and F8 loads. F9 moves to
the next slot and Shift+F9 to the previous one. Shift+F8 undoes the last load.
Shift+F7 undoes the last save over a slot. The state it replaced is kept
until the next such save. Memory cards are never changed by a state.

Scroll through the pictures in F1 > Save states. Each says where it was made,
in which chapter, and who was in the party at which level (older states keep
showing the place only).
Choose one to load it, save to it or delete it. New save takes the first empty
slot, or the oldest when all are full. On a gamepad, with Save state buttons on
there, Select+R1 saves to the selected slot and Select+L1 loads it.

**Sharing between devices.** To move a portable slot to another device, open
F1 > Save states, pick the slot, and choose **Share save state...** (on
Android, **Share** or **Save as file**). This writes one self-contained `.xgs`
file with host-specific details removed. On the other device, choose **Bring
in a save state...** to copy it into an empty slot without loading it. Both
devices must use the same disc region; if the state was made with the other
engine (Original or Enhanced), the game offers to switch engines, restart, and
load it after you accept it. Slots marked **This version only** need the build
that saved them. If you sync files between your own devices with a sync tool,
sync only `states/`, `schemas/`, and `card*.mcd` — never share `state.key` or
`devices` between devices.

When you sync or copy state files, include the `about/` folder inside `states/`
to see the chapter and party on the other device. A state loads without this
folder. The shared `.xgs` file leaves it out.

**Trust and safety.** The first time you load a save state from another device,
the game shows its device kind and version as reported in the file and asks
whether to **Do not load**, **Load once**, or **Always accept this device**.
You can remove accepted devices at any time under **F1 > Save states >
Accepted devices**. States saved by your own installation load exactly as they
were; states from another device or version are checked and converted to resume
from the last safe point before they were saved (one saved during a movie, a
prompt or a memory card access cannot be converted and is refused).

For an **unsigned save state**, the game cannot verify who made it. If you
trust the file, choose **Load once** or **Load and remember**. The latter
remembers only that exact file on this installation. If the file changes,
the game asks again. You cannot share an unsigned save state through the
game, even after you have approved it.

Before you choose to load a shared save state, the port checks the file,
signature and layout carefully. Once you choose to load it, however, the
original 1998 game engine resumes directly on that file's memory and scripts; a
deliberately crafted save state can crash the game or harm your computer (or
your data inside the app on Android). Treat a `.xgs` save state from someone
else like an untrusted program: load save states only from your own devices or
people you trust. To share progress with people you do not know, share a memory
card save (`.mcs`) instead.

![Rewind](img/clip-rewind.webp)

Hold R or Select + L2 to rewind. Release to play on from there.
**F1 > Save states > Rewind** starts off and remembers up to 30 seconds
when first enabled. The four Enhanced presets turn it on and keep up to
two minutes, capturing every other frame with a 1 GB memory limit. Save states
and rewind are off while connecting or in an online session.

## Where your files are

Everything the game writes goes in one save folder: `settings.ini`, the
memory cards and their backups, save states, the shader cache, language files,
update downloads, optional achievements files (`achievements.key`, kept out of
saves backups and logs; see [Achievements](achievements.md)) and logs.

| System | Save folder |
|---|---|
| Windows | `%APPDATA%\xenogears\` |
| Linux and FreeBSD | `~/.local/share/xenogears/` |
| Android | the app's own storage (F1 > Memory cards > Backup copies it to a `.zip` file); the logs are in another folder, named below |

**F1 > Memory cards > Save folder** shows where it is, with a button that
opens it. The game writes nothing in its install folder or the registry, and
uninstalling leaves the save folder alone. To go through the first-run setup
again without touching your saves, choose **Run the setup again...** under
**F1 > System > Discs and BIOS > Setup** (on desktop), or start with
`--setup`. To start again with an empty save folder, quit the game and rename
or delete it (copy `card1.mcd` and `card2.mcd` somewhere else first if you
want to keep your saves).

**Portable copy.** An empty file named `portable.txt` beside `xenogears.exe`
(on Linux, beside `bin/xenogears` from the `.tar.gz`) makes the game keep
everything in a `userdata` folder there instead. A line in `portable.txt`
naming a folder, a full path or one relative to the game's folder, uses that
folder; lines starting with `#` are ignored. The Windows setup offers this as
its **Portable** component. A portable copy can't be in Program Files, which
only administrators may write, so the setup proposes `C:\Games\Xenogears PC`.
If the folder can't be written, the game says so at every start and uses the
usual save folder. Saves don't move by themselves: copy the save folder's
contents into `userdata`. The `XG_DATA_DIR` environment variable names a save
folder for one run. RecompLauncher uses it to keep the save folder in
`recompdata` inside the game's folder
([Desktop release packages](building.md#desktop-release-packages)).

**If the game crashes.** At its next start it asks whether to make a report: a
ZIP with the game's log, saved in the save folder's `reports` folder, and the
bug report form opened in your browser with the facts filled in.
**F1 > System > Report a problem** does the same at any time, for any problem.
Nothing is sent by itself: opening the form passes the filled-in facts to
GitHub, and a file is public as soon as you add it there.

On Windows, Linux and FreeBSD the logs themselves are in the save folder:
`last-crash.log` is the run that crashed, with where it did at the end,
`last-run.log` the newest run and `previous-run.log` the one before it. If the
game does not get as far as the question, attach `last-crash.log` to your
[issue](https://github.com/EtherAura/xenogears-pc/issues), or `last-run.log`
for any other problem. These logs show your home folder as `~` and leave out
network addresses. The ZIP's logs also leave out the folders of your discs and
packs; look through them before you post. On Android the app shows its own
[crash report](android.md#if-the-app-closes-unexpectedly) instead and keeps its
logs in `Android/data/io.github.etheraura.xgport/files/logs/`; those leave out
network addresses too.

## Gauntlet

![Boss gauntlet setup](img/gameplay-gauntlet.png)

The story's bosses one after another. The party comes from a memory card
save or from **Ready-made heroes** at the level you choose. With a save you
fight the bosses up to where you saved. With heroes, **Fight up to** lets
you choose the last chapter to include or **Every boss**. The number of
fights appears under the list. Afterwards the game is put back as it was.

The heroes' **Level** can also be **Fits the boss**: each fight is then fought
at the level a party has at that point of the story, with the equipment, Gears
and items that go with it. Rico, and Id and Grahf in their first fights, are
far too strong for that party, so the heroes meet these three at a higher
level. When the level changes, everybody keeps the same share of HP, EP, Gear
HP and fuel, and you keep as many items of each kind as you had left. A hero
can still have a level of their own. **Change equipment** and **Change Gear
frames, engines and armor** open the game's own menu and Gear shop with the
heroes, as for a versus battle.

Or let the bosses fit your party: **Bosses** defaults to **As in the story**,
and **Follow the party's level** makes every boss stronger or weaker with it
(when heroes use **Fits the boss**, bosses stay as in the story). At level 90 as at level 5
a boss then takes about as many turns as in the story, and its blows about the
same share of your HP. With ready-made heroes only their level counts, so
better equipment still helps; a save's party counts with everything it wears.
The difficulty comes on top. At high levels a few bosses would need larger
numbers than the game can hold; those are easier than they should be. Rico, on
the other hand, takes very long to beat with a party below level 20.

Choose Boss gauntlet from Battle modes in F1 > Extras. Set **Party fights by**
to COM to watch the COM fight with your party. Its clears are not kept as
records.

**Show the timer** puts a stopwatch in the corner: the time since the run
began, with your best time for the same run beside it.
At the end a note gives your time, or says it is a new best.

![Weltall against the Musha Mk100s](img/gameplay-gauntlet-fight.webp)

Recovery between fights: full, 25%, 50%, revive only or none. A lost fight can
be retried. **Best times** shows your fastest clear for each recovery,
difficulty and number of fights, with its retries. With ready-made heroes, the
**Level**, **Equipment** and **Items** settings also count. Changing a hero's
level or equipment by hand puts the run in a separate category. Runs whose
bosses follow the party's level have best times of their own.
Here a Gear fight, Weltall against the Musha Mk100s.

## Controls and audio

![F1 > Controls](img/gameplay-controls.png)

**Control scheme** (F1 > Controls > Controller > Control scheme) switches
between US (Cross confirms) and Japanese (Circle confirms) buttons; key and
gamepad bindings, vibration and mouse settings are in F1 > Controls. The first
setup asks which buttons confirm and cancel, starting on Circle for Japanese
discs or a Japanese system; presets leave your choice alone. In the F1 menu
the mouse starts off; clicking or scrolling with it asks once whether to turn
it on, and **F1 > Controls > Mouse > Mouse in F1 menu** changes it later.

With two controllers, the one you last pressed a button on is pad 1, the pad
the game reads; the other is pad 2. While a second player plays (Battling's
PLAYER1 VS PLAYER2, versus battles), each controller keeps its pad.

**Auto-run**, on the same page: the party runs in fields without a button held,
on foot or in a Gear. Hold the run button (the game's Cancel) to walk, and to
make the shorter jump. Rooms where the game allows no running stay as they are.
It starts off: hold the button to run, as on the PlayStation.

**Page through equipment**, on the same page: with a list open on the Equip
screens, L1 and R1 move a page at a time, as they do in the item list. It starts off.

**Comfort buttons**, on the same page: in the game's own menu, Square does more.
On the Item page it puts the items in order by kind, pressed again by name. On
the Equip screens it gives the member or the Gear shown the strongest weapon you
have; accessories, and guns with their ammunition, stay your choice. Both pages
show the button and what it does, in the language of the page itself: English on
the US discs, Japanese on the Japanese release. On the Equip screens that is in
the box at the lower left while no description needs it. The setting starts off.
The four Enhanced presets turn it on.

**Party change (experimental)** is the next setting. It starts off and is
always off online. With it on, hold L2 alone for half a second while on foot
in a field to open Party Change. Save first. The shortcut works during
certain visits to Margie's cabin on the Yggdrasil, the guest lounge in
Shevat palace and the area around the rendezvous in Krelian's laboratory.
You must be free to move and have a reserve member who can join. After
you pick a character, dimmed cards show who can't swap with them. Elsewhere on
foot, holding L2 shows a note that party change isn't possible here.

**Button symbols**, on the same page: the symbols the game's prompts and the
menus show for the buttons. **Automatic** shows the controller's own, so an Xbox
controller shows A, B, X and Y. **PlayStation**, **Xbox** or **Nintendo** shows
that family's symbols on any controller, each for the button in its place: with
PlayStation, the bottom button shows the game's own Cross. Xbox and Nintendo
letters are drawn in the style of the game's own buttons, in each family's
colours, and the touch pad shows them too. **Keyboard** shows the keys bound
to the buttons, drawn as keys. The first setup offers the choice too, with
**Advanced** settings.

![The touch pad over the game](img/gameplay-touch.webp)

The touch pad draws a PlayStation pad over the game, for touch screens.
F1 > Controls > Touch pad: Off, On, or Automatic (from your first touch until
you use a controller or a keyboard; Android's default). Layout: Buttons, or
Buttons and sticks. On a computer the rows show with a touchscreen, or once
`touch_pad` is set in `settings.ini`.

With the Enhanced engine (F1 → System → Engine and updates → Engine), turn on
**First-person look** under **F1 → Camera → View**. In a field or while
travelling the world map on foot, in a Gear or aboard the Yggdrasil, press
**V**, or hold **L2** and click **L3**. Look with the right stick, **J/L** and
**I/K**, or a right mouse drag.

Turn on **First-person move** to walk forward, back or sideways relative
to where you look. In flight, the Yggdrasil keeps its usual steering and throttle,
and the view follows the ship as it turns. With that option off, stand still to look and move to leave.
Press the shortcut again to return to the previous view. Both options start off.
Dialogue, scripted shots and fixed-view rooms use the game camera.

**Free camera** on the same page lets you look around the party on the
world map with either engine and in fields with the Enhanced engine.
Scenes and rooms with a fixed camera keep the game's view.

Under **F1 → Camera → View**, set **Battle camera** to **Right stick** for
battles on foot and in Gears with either engine. You can turn all the way
around where the arena allows it. Elsewhere the camera slows to a stop
before it would reveal an unfinished edge. Attacks and other scripted
shots keep their original camera moves, then your view returns.

Applying an **Enhanced** preset (Normal or Hard, including both Undub
versions) selects **Right stick**. The default and the **Faithful** preset
use **The game's**. Online play always uses the game's camera.

Both cameras start and stop gently. Turn and tilt with the right stick.
Hold **L2** and move it up or down to zoom. On a keyboard, use **J/L** to
turn, **I/K** to tilt and **U/O** to zoom. **R3** or **Home** resets the
view even if you're holding the stick. Let it centre before moving again.

**Photo mode** is off at first. Turn it on under **F1 → Camera → View** in
either engine. In a room, in battle or on the world map, press **P**, or hold
**Select** and press **Circle** on a controller. The game pauses and text
windows and menus disappear. You can hide the party or everyone in the scene.
While Photo mode is on, **Select** does its own job as you let it go.

In the Enhanced engine, turn and tilt with the right stick, **J/L** and
**I/K**, or a left mouse drag; hold **L2** and move the right stick up or down
(or use **U/O** or the mouse wheel) to zoom; shift the view with the left
stick or **W/A/S/D**; press **R3** or **Home** to reset; and use **L1** and
**R1** to turn by 45 degrees. Fixed-camera rooms keep their view. In the
Original engine, use **L1** and **R1** or the **Turn** row where the game lets
you turn the camera. In battles the view stays fixed in that engine.

**Look** changes this one photo: choose a ready-made look such as **Soft
background** or **Film**, or try effects, the filter, TV colour and the TV
shader one by one. Your settings stay as they are. (Ready-made looks and
effects need the Enhanced engine.)

**Frame and caption** puts a white border, black bars or the game's own
window round the picture. **C**, or **Square** on a controller, shows and
hides a small window at the lower left with the place and the play time (in
the story). In the same list you choose what it says and can write a line of
your own. **H**, or **Triangle** on a controller, hides and shows the Photo
mode panel.

You can also change how the people in the picture stand. Choose a
**Figure** on its line or by clicking it in the picture; a small arrow
marks it. Turn it (**Facing**) and go through every **Pose** the game
has a drawing of. The confirm button on **Pose** shows them all on one
page. A pose has two sides; Gears can only be turned. Everyone stands as
before when you resume the game.

Choose **Take the picture** (or press confirm when the panel is hidden or on a
row that does not open a list) to save the picture in the `Xenogears` folder
inside your pictures folder, or in your phone's gallery on Android. **Photo
size** defaults to **Screen size** and can save twice or four times as large.
With **Resolution** above 1x, larger pictures are also drawn finer, up to 12
times the PlayStation's resolution on desktop (up to 4 times on Android); at
1x they keep the PlayStation's pixels. With a TV shader, a picture always has
the size of the screen. Press the cancel button to resume the game at the very
moment you paused it. Photo mode is unavailable in movies, menus and online
play.

Under **F1 → Controls → Vibration**, choose **Off**, **The game's** or
**Enhanced**. **The game's** reproduces the DualShock feedback in the
Battling arena when the arena's own Vibration option is on. **Enhanced**
also responds to hits taken and dealt, knock-outs, Gear impacts, deathblows
and camera shakes in battles and fields. It pulses in time with heartbeats
and adds feedback for heavy footsteps and landings, blasts, doors opening
and closing, and the sound of entering battle. Gear thrusters build to a
low rumble, machinery jolts as it engages and lifts give a gentle pulse
when they start and stop. Gunshots and cannon fire give a sharp kick.
You can also feel thunder roll during the storm in the Aveh transport
scene, and the opening logo splash vibrates in time with its effects.
Use **Vibration strength** to adjust the intensity and **Test**
to try a short pulse. You'll need a controller with motors on pad 1.

**F1 > Audio > Sound > Binaural audio** places instruments and panned sound
effects across a frontal soundstage. Switch it on or off while playing to
compare. Movie audio keeps its stereo mix.

**F1 > Audio > Sound > Random battle music > Keep the area's song** lets the
music of the place go on when a random battle starts, in rooms and on the world
map. Where a place has only wind, cave or factory sounds, and in a few other
places, the battle song plays as usual. Bosses, story battles and online play
always keep their music. It defaults to **The game's**.

![F1 > Audio](img/gameplay-audio.png)

Battle voices and cutscene audio from your Japanese discs, in the US version.
F1 > Audio > Japanese audio.

## Other settings

| Setting | What it does |
|---|---|
| Speedup | Shorter memory card and loading waits; turns on smoothed motion |
| Field speed | Fields and the world map at 2x or 4x, their scenes and dialogue included; menus, movies and battles keep their own speed. There Tab (or Select + R2) steps 1x, 2x, 4x; while it is on, Select does its own job there (the area map, the minimap) as you let it go |
| Speedup transitions | Opening the main menu from the field or the world map and closing it, going from room to room on the field, and the way into a battle, at 4x: the fades, the loads, the menu's own animation, and a battle's shatter and loading; the menu itself, the field, the battle and every other screen keep their speed |
| Dialogue backlog | Keeps the text the game shows (field, world map, a battle's story lines, movie captions); H, or holding Select and pressing Square, opens it over the paused game in the game's own window and letters, Up and Down scroll, L1 and R1 page |
| Second language | Choose another disc's text, a text image or a text pack in [Language & text](translations.md#two-languages-at-once). While someone speaks in a room or in battle, or a place name appears on the world map, hold R2, T or the A/ア touch button to read it in that language. The game pauses and pages turn automatically, or with Left and Right. Release to switch back. To swap the two languages and save the change, hold Select and press Triangle, or press Ctrl+T. Press again to swap back. Change the controls in `settings.ini` with `text_second_button` and `text_second_key` for one line, or `text_swap_button` and `text_swap_key` for the swap. Both are off during an online session. |
| PS1 frame rate | Heavy scenes drawn as slowly as on the PlayStation: each picture takes the time the console's CPU needed for it (a model of it); the game keeps its speed. Original engine |
| Original-game bug fixes | Fixes a list of bugs in the original game: [Bug fixes](bugfixes.md) |
| Boss camera fix | Prevents a camera stall during one late-game boss attack |
| Text speed | Original, 2x, 3x, 4x, 8x, Instant |
| Text speed while holding confirm | Holding confirm shows the rest of a page faster, or at once |
| Auto-advance text | A finished page goes on by itself after 1 to 8 s |
| Deathblow learning | Practice per attack, 0% to 1000% |
| Deathblow hints | Off by default. On the Skills page in the game's menu, hints replace the progress bar. The percentage stays. The hints cycle through the button strings you still need and how many more times to use each. They also show the required level if yours is too low. Only attacks on foot count. A hidden Deathblow shows ?????? in place of its name. The hints are off when Deathblow learning is at 0% |
| Uninterrupted combos | A Combo's deathblows back to back: no charge-up pose before each after the first, and the jump back into the ready stance only where a deathblow needs it (to start on the enemy's far side, or well away from where the last one ended) |
| Disable battle flashes | Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes when performing attacks; fades to and from black stay as they are |
| Achievements | Off by default. Casual-mode [Achievements](achievements.md) on your RetroAchievements account with the original US discs (**F1 → System → Achievements**); pauses automatically during extra modes and online play |
