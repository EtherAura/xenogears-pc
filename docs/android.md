English | [日本語](android-ja.md)

# Android

The Android app is the same port as the desktop builds, with a touch pad on
the screen. Like them it carries no game data: it reads the game from your
own disc images every time it starts.

## Requirements

- Android 11 or later (downloads up to v2026.12.07.2: Android 13 or later) and
  a GPU driver with Vulkan 1.3. Downloads newer than v2026.12.07.1 also run on
  Vulkan 1.1 and 1.2 drivers that have shader demotion
  (`VK_EXT_shader_demote_to_helper_invocation`), as many Adreno phones'
  drivers do, and downloads newer than v2026.12.07.2 on those without it too,
  as older Adreno phones' drivers are. Each says what a driver lacks when the
  game cannot start.
- Your discs as Redump `.cue`/`.bin` images: US (SLUS-00664) or Japanese
  (SLPS-01160), each `.cue` beside its `.bin`. Downloads newer than
  v2026.12.06.0 also read `.iso` and `.img` images. A 2048-byte `.iso` keeps
  only part of each movie's sound, and the app fills the short gaps.
  Downloads newer than v2026.12.07.2 also read `.chd` images (made with
  `chdman createcd`) and PSP `.pbp` conversions, one disc or both discs in one
  file. A PlayStation Store `.pbp` is encrypted, and the app cannot read it.

Each release has two APKs. Phones and tablets take the one whose name has
`arm64-v8a`; the `x86_64` one is for emulators and x86 Chromebooks.

## Installing

1. Download the APK and its `.sha256` file from the same
   [release](https://github.com/EtherAura/xenogears-pc/releases).
2. Check the download: its SHA-256 must be the one in the `.sha256` file.
   With the Android SDK's build tools you can also check who signed it:
   `apksigner verify --print-certs <file>.apk` must report the certificate
   SHA-256 digest
   `5dd2ee3620a373151c959f76a9bda01c0dd7c8066084e75f5ecdf73952912ffb`.
   Every release is signed with this certificate.
3. Open the APK on the device and follow the installer. If Android asks,
   allow the app you opened it from to install apps; you can turn that off
   again afterwards. Where Android blocks the installation, see below.
4. Start the app. The first time, the system's folder picker asks for the
   folder that holds your disc images. They are read where they are (also
   from one folder down, as a folder per disc), nothing is copied, and the
   app keeps access to that folder. Hidden files (names that start with a
   dot, such as the copies Android keeps of deleted files) are left out, and
   when the folder holds two copies of a disc, the first whole one by name is
   used. A PlayStation BIOS image (a 512 KB
   `.bin`) in the same folder is used too: its font draws the chapter names
   of your saves on the memory card screens. Without one, the app asks for
   one at the start; System > Discs and BIOS chooses another file, the
   folder's, or none. The first start, and the first after an update of
   the device's graphics driver, also prepares the graphics: "Preparing the
   graphics…" shows until the first picture, a few seconds on most devices.

The app can also check for new releases and install them itself, if you
allow it when it first asks ([Updates](building.md#updates)). Android asks
you once to let the app install apps. Obtainium can track the releases too:
add `https://github.com/EtherAura/xenogears-pc` and take the `arm64-v8a` APK.

To update, install the new APK over the old one. An APK signed with the same
certificate keeps your saves, settings and save states; uninstalling deletes
them. Memory cards > Backup in the menu writes the save folder to one `.zip` file
you choose, and restores it.

## When Android requires developer verification

Google is introducing developer verification for apps on certified Android
phones and tablets, in a few countries first and then worldwide. The
developer of this app is not verified. Where the rule applies, Android shows
that the installation is blocked. You can still install it in either of two
ways.

**The advanced flow.** A one-time setup on the device: turn on developer
options in the system settings, confirm, restart, and come back after a
one-day waiting period to confirm with your fingerprint, face or PIN. After
that the installer warns that the app is from an unverified developer and
offers to install it anyway. While the advanced flow is off, updates of the
app fail too.

**ADB.** From your own computer, with USB debugging turned on in the
device's developer options and the computer allowed on the device:

```sh
adb install -r <file>.apk
```

Google states that ADB installs work as before and have no waiting period.
`-r` installs over an existing installation and keeps its data.

Google's own pages:
[developer verification FAQ](https://developer.android.com/developer-verification/guides/faq)
and [ADB](https://developer.android.com/tools/adb#move).

## Playing

The touch pad shows from your first touch and goes away while you use a
controller or a keyboard. Controls > Touch pad sets its size and opacity (the
pad shows over the menu while you change them) and its layout: Buttons, or
Buttons and sticks, which adds a left stick that moves as the D-pad does.

In **Camera → View**, set **Battle camera** to **Right stick**. With the
Buttons and sticks layout, either engine shows a right stick during battles.
Use it to turn and tilt the camera. Hold **L2** and move it up or down to
zoom. Tap the button over the stick to reset the view, even while holding
the stick. On a controller, press **R3**. The free camera on the world
map also uses the right stick. The Enhanced engine
supports the free camera in fields and adds an eye button when you enable
**First-person look**. Tap the eye to enter or leave that view.

Turn on **Photo mode** under **F1 → Camera → View** to add a **Photo**
button to the touch pad's hotkeys row (tap the four-squares button at the
top center to open it), or hold **Select** and press **Circle** on a controller. Tap it
to pause the game, add a frame and caption, pose characters, or try a look.
In the Enhanced engine, drag on the picture to turn the camera and try
ready-made looks and picture effects. Pictures go to the gallery.

Set a **Second language** under **F1 → Language & text → Language** to show
an **A/ア** button on the right edge of the touch pad (between **R1** and
**Circle**) whenever someone speaks or a place name appears on the world map.
Hold it to read the line in that language; let go to return. On a controller,
hold **R2** to read and release to return. To swap the two languages, hold
**Select** and press **Triangle**
([Two languages at once](translations.md#two-languages-at-once)).

The pad stays over the settings menu too, and works there as a controller
does: the D-pad moves, the game's confirm and cancel buttons choose and go
back, and L1 and R1 change the section. On an option Select shows its whole
description and Start puts it back to its default. The menu button closes the
menu, and so does Start on the list of sections.
A touch anywhere else taps or drags the menu.

System > Engine and updates > Engine chooses the Original engine, the game as the PlayStation ran
it (the default), or the Enhanced one, the port's own. On Android the app
starts again to switch.

With the original US discs you can enable casual-mode [Achievements](achievements.md)
in **Game setup** or **System > Achievements**. This option is off by default.
Sign-in uses non-suggestion username and hidden password keyboard modes; the
sign-in key stays in the app's private internal storage and is left out of
Memory cards > Backup and crash reports.

If the game slows down on your phone, try **Phone performance** during setup
or under **F1 > Presets > Phone performance**. It runs the Enhanced engine at
1× resolution and keeps widescreen, 60 Hz and free cameras. It turns off HD
art packs, HD-2D effects and shaders. You can switch back to the unchanged
**Enhanced** preset at any time.

## Packs

Packs live in the app's own folder (`Android/data/io.github.etheraura.xgport/files`).
Copy one in from the menu (Packs > Pack folders > Copy in a pack, from a folder you pick) or
over USB from a computer. See [Packs](packs.md) for what they are.

## If the app closes unexpectedly

The next time you start it, the app shows a crash report before the game: your
device, what went wrong and the end of the game's log. Nothing is sent by
itself. **Report form** copies the report and opens the bug report form in your
browser with your version and device filled in: paste the report into
**Output** and send it. Or **Copy** or **Share** the report and attach it to
your [issue](https://github.com/EtherAura/xenogears-pc/issues) yourself.
System > Report a problem in the menu opens the same screen from the game.

If no report appears, or the game closes at every start, touch and hold the
app's icon and choose **Report a problem**: it shows how the app last closed
and the game's newest log, whether or not anything crashed.

**The log files.** The app keeps the logs of the game's last three runs in
`Android/data/io.github.etheraura.xgport/files/logs/`: `last-run.log` is the
newest, `previous-run.log` the one before it and `older-run.log` the oldest.
Online matches have files of their own there, with `-netplay` before `.log`.
Older downloads keep two logs, `last-run.log` and `previous-run.log`, in the
`files` folder itself. A file manager or a computer over USB may reach these
folders, but some Android versions hide `Android/data` from file managers. If
the device gives the app no such folder, the logs are in the app's internal
storage, where other apps can't open them: use the report.

**Before you post a log.** The report is usually enough, so prefer **Copy** or
**Share**: from a long log it takes only the start and the end. A log file has
more. Either can name your disc images. Network addresses are left out, but a
log written by an older download can still hold the other player's after an
online match. Read through the text before you post it.

**With a computer.** With ADB set up as for
[installing](#when-android-requires-developer-verification), this prints the
app's lines from Android's own log. Android drops old lines, so run it soon
after the problem:

```sh
adb logcat -d -s xenogears
```

Without `-d` it goes on printing while you play. Those lines can also name the
folder your discs are in and, after an online match, hold network addresses.
This copies the log files to the computer:

```sh
adb pull /sdcard/Android/data/io.github.etheraura.xgport/files/logs
```
