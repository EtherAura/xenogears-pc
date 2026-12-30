English | [日本語](android-ja.md)

# Android

The Android app is the same port as the desktop builds, with a touch pad on
the screen. Like them it carries no game data: it reads the game from your
own disc images every time it starts.

## Requirements

- Android 11 or later and a driver for Vulkan 1.1 or later. If the game
  cannot start, it tells you what the driver lacks.
- Your own US or Japanese disc images. The app reads `.bin` directly, even
  without a `.cue`. It also reads `.img`, `.iso`, `.chd` and unencrypted PSP
  `.pbp` conversions (one or both discs in a `.pbp`). A 2048-byte `.iso`
  loses some movie sound. Use the full `.bin` for complete audio.

On older phones such as the LG V20 (Adreno 530), try 1x or 2x Resolution.
Large 3D battles can slow down. These phones lack the graphics features
needed for HD-2D scene effects, Smooth edges and Motion smoothing.

Choose `arm64-v8a` for most phones and tablets, or `x86_64` for
64-bit x86 emulators and Chromebooks.

## Installing

1. Download the APK and its `.sha256` file from the same
   [release](https://github.com/EtherAura/xenogears-pc/releases).
2. Check the download: its SHA-256 must be the one in the `.sha256` file.
   With the Android SDK's build tools you can also check who signed it:
   `apksigner verify --print-certs game.apk` (use your APK’s name) must report the certificate
   SHA-256 digest
   `5dd2ee3620a373151c959f76a9bda01c0dd7c8066084e75f5ecdf73952912ffb`.
3. Open the APK on the device and follow the installer. If asked,
   allow the app you opened it from to install apps. You can turn that off
   afterwards. If Android blocks the installation, see below.
4. Start the app and choose the folder that holds your disc images. The
   app keeps access and reads them in place. It checks that folder and one
   level below, skips hidden files and folders, and looks for images of at
   least 100 MB. For duplicate discs it prefers the first complete copy in
   name order.
5. With both releases in that folder, the app normally starts US Disc 1.
   It can use the Japanese discs for voices and a second language. To start
   the Japanese game directly, choose a folder with just the Japanese pair.

A 512 KB PlayStation BIOS (`.bin`) in that folder supplies the font for
save titles and some scrolling text. Without one, the app asks at startup.
**System > Discs and BIOS** lets you choose another file or skip it.
“Preparing the graphics…” can take a while on first use or after a driver
update.

The app can check for new versions and install them with your permission
([Updates](building.md#updates)). Android may ask for permission to install the update.

Install the new APK over the old one to keep your saves and settings.
Uninstalling deletes them. Before uninstalling, open **Memory cards >
Backup** in Advanced mode. **Back up to a file** saves your memory cards,
save states and settings in a `.zip`. Use **Restore from a file** to bring
them back.

## When Android requires developer verification

If Android blocks installation because the developer is unverified, check
Google’s instructions below. The advanced flow may require a waiting period.

**ADB.** From your own computer, with USB debugging turned on in the
device's developer options and the computer allowed on the device:

```sh
adb install -r game.apk
```

Replace `game.apk` with the file you downloaded. The `-r` option keeps
existing app data. See Google’s [developer verification FAQ](https://developer.android.com/developer-verification/guides/faq)
and [ADB instructions](https://developer.android.com/tools/adb#move).

## Playing

Where the guides say **F1**, tap the three bars at the top of the touch pad.
For every setting, choose **Advanced** under **System > This menu > Settings mode**.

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

Turn on **Photo mode** under **F1 → Camera → View** to add a **Photo**
button to the touch pad's hotkeys row (tap the four-squares button at the
top center to open it), or hold **Select** and press **Circle** on a controller. Tap it
to pause the game, add a frame and caption, pose characters, or try a look.
In the Enhanced engine, drag on the picture to turn the camera and try
ready-made looks and picture effects. Pictures go to the gallery.
Photo mode and Second language are unavailable during online play.

Set a **Second language** under **F1 → Language & text → Language** to show
an **A/ア** button on the right edge of the touch pad (between **R1** and
**Circle**) for supported dialogue in rooms and battles and for place names on the
world map.
Hold it to read the line in that language. Let go to return. On a controller,
hold **R2**. To swap the two languages, hold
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
under **System > Achievements**. This starts off. Your sign-in key stays
in the app’s private storage and is left out of Memory cards > Backup and crash reports.

If the game slows down, try **F1 > Presets > Phone performance**.
It sets the Enhanced engine to 1x with widescreen, 60 Hz and free cameras.
HD-2D effects and shaders are off. At 1x you lose the extra detail of art packs.

## Packs

Packs live in the app's own folder (`Android/data/io.github.etheraura.xgport/files`).
Copy one in from the menu (Packs > Pack folders > Copy in a pack, from a folder you pick) or
over USB from a computer. See [Packs](packs.md) for what they are.

## If the app closes unexpectedly

If the app recorded a crash, the next start shows a report with your
device, what went wrong and the end of the game's log. Nothing is sent by
itself. **Report form** copies the report and opens the bug report form in your
browser with your version and device filled in: paste the report into
**Output** and send it. Or **Copy** or **Share** the report and attach it to
your [issue](https://github.com/EtherAura/xenogears-pc/issues) yourself.
Outside an online match, **System > Report a problem** opens the same
screen when you choose **Make a report**.

If no report appears, or the game closes at every start, touch and hold the
app's icon and choose **Report a problem**: it shows how the app last closed
and the game's newest log, whether or not anything crashed.

**The log files.** The app keeps the logs of the game's last three runs in
`Android/data/io.github.etheraura.xgport/files/logs/`: `last-run.log` is the
newest, `previous-run.log` the one before it and `older-run.log` the oldest.
Online matches have files of their own there, with `-netplay` before `.log`.
A file manager or a computer over USB may reach these
folders, but some Android versions hide `Android/data` from file managers. If
the device gives the app no such folder, the logs are in the app's internal
storage, where other apps can't open them: use the report.

**Before you post a log.** The report is usually enough, so prefer **Copy** or
**Share**: from a long log it takes only the start and the end. A log file has
more. Either can name your disc images. Read through the text before you post it.

**With a computer.** With ADB set up as for
[installing](#when-android-requires-developer-verification), this prints the
app's lines from Android's own log. Android drops old lines, so run it soon
after the problem:

```sh
adb logcat -d -s xenogears
```

Without `-d` it goes on printing while you play. Those lines can also name the
folder your discs are in and, after an online match, hold network addresses.
Where Android allows access, this copies the logs to the computer.

```sh
adb pull /sdcard/Android/data/io.github.etheraura.xgport/files/logs
```
