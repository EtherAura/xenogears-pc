English | [日本語](gameplay-ja.md)

# Gameplay

Presets can change the defaults below.
**F1 > Controls > Hotkeys** lists your active shortcuts.

![F1 > Gameplay > Speed](img/gameplay-menu.png)

## Battle speed

![The same battle at 1x and 4x](img/clip-battle-speed.webp)

**F1 > Gameplay > Speed > Battle speed** starts **Off**. Choose **1x**,
**2x** or **4x** to enable the shortcut. At 4x the same turns, damage
and rolls come sooner. Music keeps its tempo. Menus, targeting, dialogue
and the start of each attack name stay at 1x.

![Battle speed stepped to 2x](img/gameplay.png)

Tab or Select + R2 cycles through 1x, 2x and 4x in battle. Random battles
use your saved speed. Story and boss fights start at 1x and a change with
Tab or Select + R2 lasts only for that fight. Space switches Battle speed
and Field speed off together or restores their last fast speeds (2x at
first). Online play stays at 1x.

## Battles

![F1 > Gameplay > Difficulty](img/gameplay-menu-battles.png)

Open **F1 > Gameplay** for battle settings. **Difficulty** offers Normal,
Hard and Retry lost battles. In Advanced settings you can adjust six enemy
stats (25% to 400% on top of Normal or Hard). Changes apply to the next fight.
**Encounters and rewards** sets the random encounter rate and EXP and gold
(0% to 1000%, separately for random and story fights in Advanced settings).
**In battle** includes Enemy info, Turn order, Deathblow learning and hints,
Uninterrupted combos and Disable battle flashes.

**Enhanced (Normal Mode)**, **Enhanced (Hard Mode)** and their Undub
versions set random encounters to 25% and random battle EXP and gold to
400%. Story and boss rewards stay at 100%. Normal attacks give four times
the usual Deathblow practice. These presets enable Retry lost battles
and set Enemy info to **HP once beaten**.

![Enemy info at Normal and Hard](img/gameplay-enemy-info.png)

With **Enemy info** on, tap Select alone to show or hide enemy names, HP
and statuses at the bottom center of the battle in up to two columns.
Hidden and defeated enemies stay off the list. When you target a single
enemy, only that enemy appears. With **HP once beaten**, HP stays hidden until you've
beaten that kind of enemy. Here is the same enemy at Normal and at Hard.
F1 > Gameplay > In battle > Enemy info
(Off, Always, HP once beaten) and F1 > Gameplay > Difficulty > Difficulty
(Normal, Hard). Versus matches use **Opponent's HP and EP** instead.

![The turn order shows party members and enemies in the column on the right](img/gameplay-turn-order.png)

Turn order in Blackmoon Forest after a tap of Select. It's Citan's turn.

The four Enhanced presets use **After Select**. Tap Select on its
own to show or hide the order in each battle. With **Always**, it stays
on for the whole battle. The column on the right starts with whoever acts
now. That picture pulses like the portrait in the game. When you target one enemy,
its picture briefly dims. The column disappears if it would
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
F1 > Gameplay > In battle > Turn order and Turns shown.

![EXP at 100% and 400%](img/gameplay-rewards.png)

The same battle with EXP from random battles at 100% and 400%.
F1 > Gameplay > Encounters and rewards > EXP from random battles.

![Retry or Game over](img/gameplay-retry.webp)

**F1 > Gameplay > Difficulty > Retry lost battles** lets you retry a fight
that would end your game, with the items, HP and Gears you started with.
You can change Difficulty before choosing Retry. Scripted losses still happen.

Random encounters: a slider from 0% (off) to 400% (100% is the original rate).
Story battles still happen. F1 > Gameplay > Encounters and rewards > Random
encounters.

**F1 > Gameplay > Cheats**. All start off. **Invincible party** prevents
damage and knockouts on foot and in Gears. **One-hit kills** defeats an
enemy with a damaging hit in random or all battles. These two leave
scripted defeats alone. **Infinite EP** and **Infinite Gear fuel** keep
both full in battle. **Items not used up** also works in the menu.
Versus matches disable cheats even when the host has them on.

## Changing discs

With **Automatic disc swap** on (the default), the game inserts Disc 2
at the end of Disc 1 and switches discs when a save needs it. A two-disc
`.pbp` supplies both. On desktop the game also looks beside your starting
image, one folder up and in that folder's subfolders. It checks the disc
contents and region, so the file names can differ.

If none is there, a box over the game's insert-disc screen asks for it:
**Choose its image...** picks the `.cue`, `.bin`, `.iso`, `.chd` or `.pbp`, and **Search a folder...**
looks through a folder. The disc goes in at once and is used again at the next
start. **Not now** leaves the game waiting: F1 > System > Discs and BIOS sets
the image later, and F2 swaps discs while the game asks for one. On Android,
the other disc is found in the disc folder; if it is not there, **Choose its
image...** opens the system's file picker: choose the disc's `.bin`, `.iso`, `.img`, `.chd` or `.pbp`.

## Memory cards

Use raw 128 KB PlayStation memory card images (`.mcd`, `.mcr`, `.mc`,
`.srm`). Match your saves to the discs you play, US (`BASLUS-00664...`)
or Japanese (`BISLPS-01160...`).

The default cards are `card1.mcd` and `card2.mcd` in your save folder.
**F1 > Saves** shows save states first, then memory cards and the save
folder. Under **Memory cards**, you can change either card, list its saves,
import and export individual saves (`.mcs`), and restore up to ten earlier versions
of each card from `<image>.backups/`. You can also import individual saves
with a 54-byte header. Convert other formats such as `.gme`, `.vmp` or
`.psv` to a raw image or `.mcs` first.

**Load a save from anywhere.** Choose a save in the list and press **Load...**.
Confirm with **Load** to resume from that save without going back to the
title screen. The game you were playing is kept. To return to it, press
Shift+F8 or choose **Undo the last load** under **F1 > Saves > Last load**.
If the save needs the other disc, set up that disc's image first. You
can't load a card save during an online session.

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

![F1 > Saves > Save states](img/gameplay-states.png)

There are 30 slots, each with a picture. F7 saves, even during an attack.
F8 loads. F9 moves to the next slot and Shift+F9 to the previous one. Shift+F8 undoes the last load.
Shift+F7 undoes the last save over a slot. The state it replaced is kept
until the next such save. Memory cards are never changed by a state.

In **F1 > Saves**, each save state slot shows its location. New states
also show the chapter and active party's levels when available.
Choose one to load it, save to it or delete it. New save takes the first empty
slot, or the oldest when all are full. On a gamepad, with Save state buttons on
there, Select+R1 saves to the selected slot and Select+L1 loads it.

**Sharing between devices.** To move a portable slot to another device, open
F1 > Saves, pick the slot, and choose **Share save state...** (on
Android, **Share** or **Save as file**). This writes one self-contained `.xgs`
file. On the other device, **Bring in a save state...** copies it into
an empty slot without loading it. Both devices need the same disc region.
If the state needs the other engine and it's installed, the game can
offer to switch, restart and load it. **This version only** needs the
same installation and build. **This run only** expires when you quit.
If you sync files between your devices, sync only `states/`, `schemas/`
and `card*.mcd`. Never share `state.key` or `devices`.

When you sync or copy state files, include the `about/` folder inside `states/`
to see the chapter and party on the other device. A state loads without this
folder. The shared `.xgs` file leaves it out.

**Trust and safety.** The first time you load a signed state from another
device, check the device and version reported by the file. Choose **Do not
load**, **Load once** or **Always accept this device**. Remove devices
under **F1 > Saves > Accepted devices**.

Your own states can resume at the exact moment you saved. After a restart
on some systems, or on a different device or version, the game may resume
a little earlier, even before a movie or a long scene. If it can't convert
the state, it tells you why. Keep long-term progress on memory cards.

For an **unsigned save state**, the game cannot verify who made it. If you
trust the file, choose **Load once** or **Load and remember**. The latter
remembers only that exact file on this installation. If the file changes,
the game asks again. You cannot share an unsigned save state through the
game, even after you have approved it.

**Only load states from your own devices or people you trust.** Even a
file that passes the game's checks can crash it or harm your computer
(or your app data on Android). To share progress with strangers, use a
memory card save (`.mcs`).

![Rewind](img/clip-rewind.webp)

Hold R or Select + L2 to rewind. Release to play from there. If R is
already assigned, try End. **F1 > Controls > Hotkeys** shows which key is
available.
**F1 > Saves > Rewind** starts off. Turn it on and choose
**How far back** to set the duration. The default is 30 seconds.
The four Enhanced presets above keep up to two minutes with a 1 GB limit,
capturing every other frame.

In **Advanced** mode, **Rewind smoothness** sets how often the game
records a frame. **Smoothest** captures every frame, **Balanced** every
other frame and **Best performance** every fourth frame. **Rewind memory**
limits memory use. **Compare threads** sets how many CPU threads share
the work.

Restarting clears rewind history. Save states and rewind are unavailable
while connecting or playing online, in the Debug menu and while an extra
mode has your game on hold.

## Where your files are

Your save folder holds `settings.ini`, the default memory cards and their
backups, save states and optional [Achievements](achievements.md) files.
Photos and exports can go elsewhere.

| System | Save folder |
|---|---|
| Windows | `%APPDATA%\xenogears\` |
| Linux and FreeBSD | `$XDG_DATA_HOME/xenogears/` (usually `~/.local/share/xenogears/`) |
| Android | Private app storage. **Before uninstalling**, use **F1 > Saves > Backup** to save a ZIP elsewhere. Uninstalling removes your saves. |

**F1 > Saves > Save folder** shows the location. On desktop you
can open it here. To repeat setup without losing saves, choose **Run
the setup again...** under **F1 > System > Discs and BIOS > Setup** or
start with `--setup`. To start fresh on desktop, quit and rename the save
folder so you can get your old files back.

**Portable copy.** An empty file named `portable.txt` beside `xenogears.exe`
(on Linux, beside `bin/xenogears` from the `.tar.gz`) makes the game keep
your saves and settings in a `userdata` folder there. To choose a different
folder, put its full path or a path relative to the program in `portable.txt`.
Lines starting with `#` are ignored. The Windows installer's **Portable**
component requires a writable location outside Program Files and suggests
`C:\Games\Xenogears PC` on drive C. If the folder isn't writable, the game
warns you and uses the usual save folder. To move your saves, copy the
save folder's contents to `userdata`. The `XG_DATA_DIR` environment variable
can also set the folder for one run
([Desktop release packages](building.md#desktop-release-packages)).

**If the game crashes on desktop**, it can offer to make a report next
time. You can also open **F1 > System > Report a problem**. **Save only**
keeps a ZIP with the log in the save folder's `reports` folder. **Save
and open the form** also sends the filled-in details to GitHub to open
a report in your browser. Check the ZIP before attaching it to a public
issue.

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

**F1 > Extras > Battle modes > Boss gauntlet** pits you against the bosses
on the discs you've set up. A memory card save gives you its party and
the bosses up to that point in the story. With **Ready-made heroes**, use
**Fight up to** to pick the last chapter or **Every boss**. Bosses with
no known place in the story are left out. Check the fight count below
the list. Afterwards you return to your game as you left it.

Set the heroes' **Level** to **Fits the boss** to start each fight with
a level, equipment, Gears and items suited to that part of the story.
You get a higher level for Rico and the first fights with Id and Grahf.
When levels change you keep the same share of HP, EP, Gear HP and fuel.
You keep the number of items left of each kind, though some may improve.
You can set a hero's level separately. **Change equipment** and **Change
Gear frames, engines and armor** open the game's own menu and Gear shop,
as in a versus battle.

**Bosses** starts at **As in the story**. Unless you're using **Fits the
boss**, choose **Follow the party's level** to make bosses stronger or
weaker with your party. The aim is a similar challenge. For a saved party,
equipment counts too. For ready-made heroes, only level counts, so better
equipment gives you an edge. Difficulty still applies. At high levels,
some bosses hit the game's limits and may be easier than expected.

Set **Party fights by** to **COM** to watch the computer fight. Runs with
COM or cheats enabled aren't recorded. Skip a fight and the run can go in
your history but won't count towards a best time.

**Show the timer** displays your time in the corner. If the run counts
and you have a best time under the same rules, it appears alongside.
When you finish, a note gives your time or announces a new best.

![Weltall against the Musha Mk100s](img/gameplay-gauntlet-fight.webp)

**Recovery** between fights starts at **Full**, restoring HP, EP, Gear HP
and fuel. You can restore 25% or 50% of each maximum, choose **Revive only**
(bring fallen members back at 10% HP) or **None**. Used items stay used.
You can retry a lost fight. **Best times** shows your fastest clear for
each recovery, difficulty and number of fights, with its retries. With
ready-made heroes, the **Level**, **Equipment** and **Items** settings
also count. Changing a hero's level or equipment by hand puts the run
in a separate category. Runs whose bosses follow the party's level have
best times of their own.

## Controls and audio

![F1 > Controls > Controller](img/gameplay-controls.png)

Under **F1 > Controls > Controller > Control scheme**, choose **US: Cross
confirms** or **Japanese: Circle confirms**. First setup offers this choice
in **Advanced** settings. It starts on Circle for Japanese discs or a
Japanese system. Presets leave your choice alone.

**F1 > Controls** also has key and gamepad bindings, vibration and mouse
settings. The mouse starts off in F1. Click or scroll to get a prompt to
turn it on, or use **F1 > Controls > Mouse > Mouse in F1 menu**.

With two controllers, the one you last pressed a button on is pad 1, the pad
the game reads; the other is pad 2. While a second player plays (Battling's
PLAYER1 VS PLAYER2, versus battles), each controller keeps its pad.

With **Auto-run**, you run in fields without holding a button, on foot or in
a Gear. Hold Cancel to walk and make shorter jumps. You still can't run
in rooms that forbid it.

**Page through equipment** lets L1 and R1 move a page at a time through
lists on the Equip screens and in shops. Both settings are off by default
and always off online.

**Comfort buttons** gives Square two jobs in the game's menu. On the Item
page, press it to sort by kind and again to sort by name. Your save keeps
the new order. On the Equip screens it gives the member or Gear shown your
strongest weapon by attack power. You still choose accessories, guns and
ammunition. Both screens show a hint when there's room. This starts off.
The four Enhanced presets above turn it on.

**Party change (experimental)** starts off and is always off online.
Save first. With it on, hold L2 alone for half a second on foot in a field
to open Party Change. The shortcut works during
certain visits to Margie's cabin on the Yggdrasil, the guest lounge in
Shevat palace and the area around the rendezvous in Krelian's laboratory.
You must be free to move and have a reserve member who can join. After
you pick a character, dimmed cards show who can't swap with them. Elsewhere on
foot, holding L2 shows a note that party change isn't possible here.

**Button symbols** changes the buttons shown in prompts and menus.
**Automatic** shows the controller's own, so an Xbox
controller shows A, B, X and Y. **PlayStation**, **Xbox** or **Nintendo** shows
that family's symbols on any controller, each for the button in its place: with
PlayStation, the bottom button shows the game's own Cross. Xbox and Nintendo
letters are drawn in the style of the game's own buttons, in each family's
colours, and the touch pad shows them too. **Keyboard** shows the keys bound
to the buttons, drawn as keys. The first setup offers the choice too, with
**Advanced** settings.

![The touch pad over the game](img/gameplay-touch.webp)

Under **F1 > Controls > Touch pad**, choose Off, On or Automatic. Automatic
(Android's default) shows the pad from your first touch until you use a
controller or keyboard. **Layout** offers **Buttons** or **Buttons and
sticks**. On a computer the touch pad starts off. Its settings appear with
a touch screen or with `touch_pad=on` or `touch_pad=auto` in `settings.ini`.

To add **Fast forward**, set **Controls → Touch pad** to **On** or
**Automatic** and open **Customize buttons**. Choose **Shortcut position**
10 and set **Shortcut action** to **Fast forward**. Tap the four squares
at the top, then **Fast**. Tap **Fast** again to return to normal speed.
The shortcut uses the same speeds as the keyboard toggle, and online play
stays at 1×.

In **Customize buttons**, choose another shortcut position to change its
action, or use **Button position** and **Button action** to change a game
button. Choosing an action already in use swaps the two positions. **Off**
hides the button. **Reset touch buttons** restores the original button
assignments and shortcuts.

With the Enhanced engine (F1 → System → Engine and updates → Engine), turn on
**First-person look** under **F1 → Controls → View**. In a field or while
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

Under **F1 → Controls → View**, set **Battle camera** to **Right stick** for
battles on foot and in Gears with either engine. You can turn all the way
around where the arena allows it. Elsewhere the camera slows to a stop
before it would reveal an unfinished edge. Attacks and other scripted
shots keep their original camera moves, then your view returns.

The four Enhanced presets above select **Right stick** and turn on **Free
camera**, **First-person look** and **First-person move**. The default and
the **Faithful** preset use **The game's** battle camera. Online play always
uses the game's camera.

Both cameras start and stop gently. Turn and tilt with the right stick.
Hold **L2** and move it up or down to zoom. On a keyboard, use **J/L** to
turn, **I/K** to tilt and **U/O** to zoom. **R3** or **Home** resets the
view even if you're holding the stick. Let it centre before moving again.

Turn on **Photo mode** under **F1 → Controls → View** in either engine.
It starts off. In a room, in battle or on the world map, press **P**
unless it's bound to a game button, or hold **Select** and press **Circle**.
On the touch pad, tap the four squares, then **Photo**. The game pauses
and hides text windows and menus. You can hide the party or everyone.
With Photo mode enabled, **Select** does its usual job on release.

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

Choose a **Figure** in the list or click one in the picture. A small arrow
marks it. Use **Facing** to turn it. Where **Pose** is available, press
confirm to see a grid of poses. You can also mirror a pose. Gears can
only turn. Everyone returns to their original pose when you resume.

Choose **Take the picture** or press confirm with the panel hidden or on a
row that doesn't open a list. Look in `Xenogears` under Pictures, or in
the gallery on Android. If the game can't save there, it tries `pictures`
in your save folder.

**Photo size** starts at **Screen size**. You can also choose twice or four
times that size unless you use a TV shader. With **Resolution** above 1x,
larger photos can show finer detail, up to 12x the PlayStation resolution
on desktop or 4x on Android, if your device allows. At 1x they keep the
PlayStation's pixels. Press cancel to resume. Photo mode is unavailable
in movies, menus and online play.

Under **F1 → Controls → Vibration**, choose **Off**, **The game's** or
**Enhanced**. The default, **The game's**, reproduces DualShock feedback in the
Battling arena when the arena's own Vibration option is on. **Enhanced**
also responds to hits taken and dealt, knock-outs, Gear impacts, deathblows
and camera shakes in battles and fields. You feel a light tap when you
receive an item or gold in the field, even with chest messages off.
It pulses in time with heartbeats and adds feedback for heavy footsteps and landings, blasts, doors opening
and closing, and the sound of entering battle. Gear thrusters build to a
low rumble, machinery jolts as it engages and lifts give a gentle pulse
when they start and stop. Gunshots, including the shots in the opening Lahan flashback, and cannon fire give a sharp kick.
You can also feel thunder roll during the storm in the Aveh transport
scene, and the opening logo splash vibrates in time with its effects.
**Vibration strength** runs from 0% to 100% (the default). With vibration
on and a controller with motors on pad 1, press **Test** for a short pulse.
Vibration stops when you switch away from the game.

**F1 > Audio > Sound > Binaural audio** places instruments and panned sound
effects across a frontal soundstage. Switch it on or off while playing to
compare. Movie audio keeps its stereo mix.

**F1 > Audio > Sound > Random battle music > Keep the area's song** lets the
music of the place go on when a random battle starts, in rooms and on the world
map. Where a place has only wind, cave or factory sounds, and in a few other
places, the battle song plays as usual. Bosses, story battles and online play
always keep their music. It defaults to **The game's**.

![F1 > Audio > Japanese audio](img/gameplay-audio.png)

In the US version, open **F1 > Audio > Japanese audio** and select your
Japanese disc images. Set **Battle voices** or **Cutscene audio** to
**Japanese**. Battle voices change the next time you start the game.
Cutscene audio changes at the next cutscene. If you're missing one image,
that disc keeps the US audio. Online, cutscenes use the disc you're playing.

## Other settings

| Setting | What it does |
|---|---|
| Speedup | Shortens card and loading waits and turns on Motion smoothing. Play, music and movies keep their speed |
| Field speed | Off by default. Choose 1x, 2x or 4x to let Tab or Select + R2 cycle through those speeds in fields and on the world map, including scenes and dialogue. Select alone acts on release. Menus, movies and battles keep their own speed |
| Speedup transitions | Runs at 4x when you open or close the main menu from a field or the world map, walk into another room or enter battle. Room changes during scenes keep their speed |
| Dialogue backlog | On in the four full Enhanced presets. Keep dialogue from fields, the world map and battle scenes, and movie captions. H or Select + Square pauses play to show the log in your configured language. Triangle switches languages in the log only. Up and Down scroll, L1 and R1 turn pages. Press cancel to close |
| Second language | Choose another disc's text, a text image or a text pack in [Language & text](translations.md#two-languages-at-once). While someone speaks in a room or in battle, or a place name appears on the world map, hold R2, T or the A/ア touch button to read it in that language if a matching line is available. The game pauses and pages turn automatically, or with Left and Right. Release to switch back. To swap the two languages and save the change, hold Select and press Triangle, or press Ctrl+T. A matching line changes in the open window. Press again to swap back. Change the controls in `settings.ini` with `text_second_button` and `text_second_key` for one line, or `text_swap_button` and `text_swap_key` for the swap. Both are off online and in minigames started from Extras. |
| PS1 frame rate | In the Original engine, heavy scenes draw fewer pictures to match the PlayStation. Off online, with Speedup or while the game runs faster than 1x |
| Original-game bug fixes | Includes a fix for a freeze after using Call Gear on Japanese discs. See [Bug fixes](bugfixes.md) |
| Text speed | Original, 2x, 3x, 4x, 8x or Instant. Pauses stay. Slow or timed lines keep their pace |
| Text speed while holding confirm | Off, 2x through 8x or Instant. The faster of the two text speeds applies. Press again to turn the page |
| Auto-advance text | In fields and battles, finished pages advance after 1, 2, 3, 5 or 8 seconds. Choices wait for you |
| Chest item messages | Turn off to collect items without pressing confirm. You'll still see a warning if your inventory is full |
| Deathblow learning | Practice per normal attack on foot, 0% to 1000% |
| Deathblow hints | Off by default. On the Skills page in the game's menu, hints replace the progress bar. The percentage stays. The hints cycle through the button strings you still need and how many more times to use each. They also show the required level if yours is too low. Only attacks on foot count. A hidden Deathblow shows ?????? in place of its name. The hints are off when Deathblow learning is at 0% |
| Uninterrupted combos | A Combo's deathblows back to back: no charge-up pose before each after the first, and the jump back into the ready stance only where a deathblow needs it (to start on the enemy's far side, or well away from where the last one ended) |
| Disable battle flashes | Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes when performing attacks; fades to and from black stay as they are |
| Achievements | Off by default. Use [Achievements](achievements.md) in Casual mode with original US discs under **F1 → System → Achievements**. Progress pauses in extra modes, online and in games started from the Debug menu |
