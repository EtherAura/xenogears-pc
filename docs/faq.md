English | [日本語](faq-ja.md)

# Xenogears port FAQ

The full game is playable today, from New Game through the credits. Bring your own two PlayStation disc images and download the build for your device. [Latest release](https://github.com/EtherAura/xenogears-pc/releases/latest) · [Install guide](https://exodus.agartha.digital/install/)

## What is the Xenogears port?

It’s a free, open-source fan port and part of Project Exodus. The game logic comes from a matching decompilation, C source that rebuilds the US and Japanese PlayStation code byte for byte. The port compiles that logic for modern systems and reads the game’s data from your discs. [Decompilation](https://github.com/EtherAura/xenogears)

## How does the port preserve the original game?

Accuracy and preservation come first. The decompilation preserves both PlayStation releases as readable source that anyone with the discs can rebuild and verify. The port starts in the Original engine with the original game rules, timing, artwork and sound, at 4:3 and the PlayStation’s internal resolution.

The F1 menu offers widescreen, replacement art, faster battles and, in the Enhanced engine, HD-2D effects. These start off. Both engines always prevent a camera stall during one late-game boss fight, even when **Original-game bug fixes** is off. [Display defaults](display.md#defaults-and-keys) · [Bug fixes](bugfixes.md)

## Why don’t the existing Xenogears projects work together instead?

The projects have different goals and take different approaches. Some recover source code from the PlayStation executable. Others translate that executable to run on modern systems or recreate the game in a new engine. Combining them into one port would mean reworking core systems and agreeing on what that port should preserve or change.

## Is Disc 2 playable? Has its story changed?

Yes, you can play all of Disc 2. Its story and pacing follow the retail PlayStation release. The port swaps discs automatically when it finds the other image. If it asks for a disc, choose its image or point it at the folder that contains it. [Changing discs](gameplay.md#changing-discs)

## What do I need to install and start the game?

The Linux, Steam Deck and Windows downloads start **US discs only**. Android and FreeBSD start US or Japanese discs. On FreeBSD use `xenogears-pc --jp` for Japanese discs.

Choose the folder with both disc images. On desktop, keep each `.cue` beside its `.bin`. Android reads the `.bin` directly. The port also reads `.img`, `.iso`, `.chd` and unencrypted PSP `.pbp` conversions (one disc or both in one file). A 2048-byte `.iso` loses some movie sound. Use the full `.bin` for complete audio. An optional 512 KB PlayStation BIOS supplies the font for save names and some scrolling text. [Install guide](https://exodus.agartha.digital/install/)

If desktop setup has trouble finding a disc, check that the `.cue` names the `.bin` beside it. To pick a different image after setup, open **F1 → System → Discs and BIOS**. On desktop, save your game before restarting setup. Choose **Run the setup again...** under **F1 → System → Discs and BIOS → Setup**, tick **Setup screen at the next start** in the Windows setup, right-click the game in your Linux or FreeBSD applications menu and choose **Setup screen**, or start the game with `--setup`. [First start](building.md#first-start)

## How do I open the settings, and find the one I want?

Press `F1` in the game. On Android, tap the three bars on the touch pad. The controller defaults to Guide or both stick clicks. In setup, open **Controls → Menu shortcut** to use just Guide, just both stick clicks, or **Button combo**. For a combo, choose two different buttons on the same controller and press them together. You can change this later in **F1 → Controls → Controller**. F1 always works.

In setup, **Accessibility → Interface messages** turns the corner messages and hints on or off. During play, use **F1 → System → This menu → Interface messages**. Dialogue and subtitles have separate settings.

The game pauses while the menu is open. Highlight any of the 11 sections to see its description at the lower right. Press `Select` on a controller or `H` on a keyboard for full help. On desktop, the mouse starts off in the menu and your first click or scroll asks once whether to turn it on (**F1 → Controls → Mouse → Mouse in F1 menu** changes it later).

Look in **Display** for scene effects, **Controls** for the camera and the hotkeys, and **Gameplay** for battle settings. **Saves** puts save states, memory cards and the save folder on one page.

**F1 → Presets** changes several settings at once. During the same run, **Undo** reverses the last preset or reset, keeping any settings you changed since. To find one setting, open **F1 → Search** (or press `Ctrl+F`): it searches names and descriptions, and lists common wishes before you type. **Only changed** lists every setting you have changed, and pressing `Start` on a controller (or `Delete` on a keyboard) resets a setting to its default. **F1 → System → This menu → Settings mode** switches between **Simple** (the settings most players change) and **Advanced** (all of them). **F1 → Controls → Hotkeys** lists the menu keys and the in-game shortcuts that are currently active.

In **Advanced** mode, open **F1 → System → This menu**. **Show setup at launch** opens setup before the game starts. **Remember menu position** makes F1 return to the last row you used during this session. Turn it off to start at the section list each time. Search still finds these settings by their old names, **Startup menu** and **Menu opens**.

## What if Windows warns about the setup?

Windows and some virus scanners may warn about the installer. Compare the file’s full SHA-256 with its `.sha256` file from the same [release](https://github.com/EtherAura/xenogears-pc/releases/latest). In PowerShell, run `Get-FileHash ~\Downloads\xenogears-pc*-setup.exe`. If the values differ, discard that file.

The `.zip` contains the same game without the installer. Extract it and start `xenogears.exe`. [Bug report form](https://github.com/EtherAura/xenogears-pc/issues/new/choose)

## Will it run on my device?

The downloads support Windows x64, Linux x86-64, FreeBSD 15 amd64 and Android 11 or later. You need a graphics driver with **Vulkan 1.1 or later**. Some older phones, including those with an Adreno 530, run without HD-2D scene effects, Smooth edges or Motion smoothing. Choose `arm64-v8a` for most phones and tablets or `x86_64` for 64-bit x86 emulators and Chromebooks. [Android setup](android.md)

On a Steam Deck with SteamOS 3.8 or later, take the `steamdeck-x86_64` download. It includes the libraries the game needs and can update itself. It starts on SteamOS in a virtual machine; a Deck itself is untested, so tell us how it runs on yours. [Steam Deck setup](building.md#desktop-release-packages) macOS and Nintendo Switch are outside the current release lineup. [Release downloads](https://github.com/EtherAura/xenogears-pc/releases/latest)

## The game runs slowly. What do I turn down?

If you raised the resolution, try **F1 → Presets → Performance**. It sets Resolution to 2x and turns off Smooth edges and HD-2D effects. **Phone performance** uses 1x and the Enhanced engine with widescreen and 60 Hz.

Press `F10` to see how each change affects frame times. Under **F1 → Display → Quality**, lower **Resolution** or turn off **Smooth edges (MSAA)**. In Enhanced, set **F1 → Display → Effects → HD-2D preset** to **Off**. Some effects, including Reflections, have separate switches. If **Steady 3D (subpixel)** is on, switch to **Advanced** mode, open **Geometry details** on the **Quality** page and try turning off **Close surface gaps**. If you use Motion smoothing, keep **F1 → Gameplay → 60 Hz & motion → Motion display rate** at or below your screen’s refresh rate.

## Can I bring my PS1 or emulator save and move it back?

Yes. The port reads and writes standard raw PlayStation memory cards such as `.mcd` and `.mcr`. In **F1 → Saves**, use **Memory cards** to choose a card image, load a save or import and export a single `.mcs` save. Use the same disc region as the save. You can take the resulting card or save back to an emulator or a PlayStation with a memory-card reader. [Memory cards](gameplay.md#memory-cards)

For save states, open **F1 → Saves** on the device that made the state. Choose a slot and **Share save state...** (Android has **Share** and **Save as file**). On the other device choose **Bring in a save state...** and select the `.xgs` file. Use the same disc region. A different engine may require a restart.

Only load states from sources you trust. **Load once** can ask again next time. **Always accept this device** remembers the device. Some older states can’t be shared, and **This version only** needs the build that saved it. To share with strangers or move from an emulator, use a memory-card save. [Save states and rewind](gameplay.md#save-states-and-rewind)

## Where are my settings and saves? Can the game be portable?

**F1 → Saves → Save folder** shows the folder for settings and saves. On desktop you can open it there. The usual locations are `%APPDATA%\xenogears\` on Windows and `~/.local/share/xenogears/` on Linux and FreeBSD. On Android use **Saves → Backup** in **Advanced** mode.

For a portable desktop copy, put an empty `portable.txt` beside the program in a folder you can write to, or tick **Portable** in the Windows setup. Settings and saves then go in `userdata` beside the game. **Reset all to defaults** under **F1 → Presets** resets settings and keeps your saves. [Where your files are](gameplay.md#where-your-files-are)

## Can I play with Perfect Works Build?

Yes. Patch your own discs with Perfect Works Build `0.11.4` or `0.12.1` and choose the patched disc images in disc setup as the game discs; nothing else is installed. They play its supported features, such as its battle rules and Basic arena. To use the revised English script with the retail rules, start from your original discs and choose a tested `story_mode_script` pair as the text source. Names it spells differently from the original release can be set one by one. [Perfect Works Build setup](translations.md#perfect-works-build) · [Names](translations.md#names)

## Can I use a fan translation or hear the Japanese voices?

Select a translation from your patched images under **F1 → Language & text → Language → Game text language**. The [translations guide](translations.md) lists tested patches and which movies they change. In **Advanced** desktop setup, **Discs and languages** offers **Movie language**. For Japanese voices in the US game, put your original Japanese discs in the same folder to see **Battle voices** too. Set a **Second language** under **Language** and hold `T` or R2 to read a line in that language outside online play.

## Can I keep the PS1 look, reduce flashes or speed up transitions?

Use the Original engine with the default display settings for the PS1 look. In the Enhanced engine you can control effects such as **Depth of field** and **Glow** individually under **F1 → Display**. [Display defaults](display.md#defaults-and-keys)

Under **F1 → Gameplay → In battle**, **Disable battle flashes** removes the full-screen flashes at battle entry and during attacks. In **Advanced** mode under **F1 → Gameplay → Speed**, **Speedup transitions** shortens waits when opening and closing the game menu, moving between rooms or entering a battle; **Field speed** and **Battle speed** each have their own setting there too. [Gameplay options](gameplay.md#other-settings)

## What did AI assist with, and how do you check accuracy?

The port’s code was written with AI assistance (Claude). The decompilation is checked by comparing the rebuilt PlayStation code with the retail code byte for byte. Port tests also check behaviour in play, including frames, audio and replays. The port uses the PlayStation artwork by default. [Port README](../README.md#original-work)

## What can I play with a friend?

The story is single-player. **F1 → Extras → Battle modes** has local and online Gear Battling and versus battles. The second player can control enemies or bring a party of their own, depending on the mode. In **Party vs party**, each player can use a save or pick **Ready-made heroes** at levels 1–99. Online, one player hosts and the other joins. [Battle arena](extras.md#battle-arena)

## Does the port support achievements?

Yes, optionally, through your own [RetroAchievements](https://retroachievements.org) account in casual mode. It is off by default. You can enable it in **Game setup** or **F1 → System → Achievements**. Signing in contacts RetroAchievements. Start from the original US discs. You can still choose a translation under **Game text language**. This port offers casual mode without leaderboards. See [Achievements](achievements.md) for what is sent, how the sign-in key is kept out of backups and reports, and where to report issues.

## Where do I report a bug or help?

Under **F1 → System → Report a problem**, choose **Make a report**. On desktop, choose **Save and open the form**. Describe what happened, attach the ZIP and send it. The form is public, so check the logs first. After a crash the game can offer a report at the next start. If it won’t start, look for `last-crash.log` and `last-run.log` in the save folder.

On Android, **Report form** copies the report. Paste it into **Output**. You can also hold the app icon and choose **Report a problem**. GitHub Discussions is the place for setup questions, feedback and pack projects. [The logs](gameplay.md#where-your-files-are) · [Bug report form](https://github.com/EtherAura/xenogears-pc/issues/new/choose) · [Discussions](https://github.com/EtherAura/xenogears-pc/discussions)
