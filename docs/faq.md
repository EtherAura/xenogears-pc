English | [日本語](faq-ja.md)

# Xenogears port FAQ

The full game is playable today, from New Game through the credits. Bring your own two PlayStation disc images and download the build for your device. [Latest release](https://github.com/EtherAura/xenogears-pc/releases/latest) · [Install guide](https://exodus.agartha.digital/install/)

## What is the Xenogears port?

It’s a free, open-source fan port and part of Project Exodus. The game logic comes from a matching decompilation, C source that rebuilds the US and Japanese PlayStation code byte for byte. The port compiles that logic for modern systems and reads the game’s data from your discs. [Decompilation](https://github.com/EtherAura/xenogears)

## How does the port preserve the original game?

Accuracy and preservation come first. The decompilation preserves both PlayStation releases as readable source that anyone with the discs can rebuild and verify. The port starts in the Original engine with the original game rules, timing, artwork and sound, at 4:3 and the PlayStation’s internal resolution.

Enhancements are off by default. You can turn on widescreen, HD-2D effects, replacement art or faster battles in the F1 menu. The **Boss camera fix** starts on to prevent a stall during one late-game fight. You can turn it off under **F1 → Gameplay → Fixes**. [Display defaults](display.md#defaults-and-keys) · [Bug fixes](bugfixes.md)

## Why don’t the existing Xenogears projects work together instead?

The projects have different goals and take different approaches. Some recover source code from the PlayStation executable. Others translate that executable to run on modern systems or recreate the game in a new engine. Combining them into one port would mean reworking core systems and agreeing on what that port should preserve or change.

Work already carries across projects. One developer reported using the public decompilation to find and fix bugs in their own battle engine. Fan translations and texture packs can also benefit multiple ports wherever they’re supported.

## Is Disc 2 playable? Has its story changed?

Yes, you can play all of Disc 2. Its story and pacing follow the retail PlayStation release. The port swaps discs automatically when it finds the other image. If it asks for a disc, choose its image or point it at the folder that contains it. [Changing discs](gameplay.md#changing-discs)

## What do I need to install and start the game?

Use your own disc dumps in `.cue` and `.bin` format. Keep each `.cue` beside the `.bin` it names and select the folder with both discs at first launch. Downloads newer than v2026.12.06.0 also read a `.iso` or `.img` image. A 2048-byte `.iso` keeps only part of each movie's sound: the port fills the short gaps, and a `.cue`/`.bin` dump plays all of it. Downloads newer than v2026.12.07.2 also read `.chd` images and PSP `.pbp` conversions, one disc or both discs in one file, but not a PlayStation Store `.pbp`, which is encrypted. Start with the supported US or Japanese release for your build. The install guide lists the regions available in each download. An optional 512 KB PlayStation BIOS supplies the font for save names and some scrolling text. [Install guide](https://exodus.agartha.digital/install/)

If setup has trouble finding a disc, check that the `.cue` names the `.bin` beside it. To pick a different image after setup, open **F1 → System → Discs and BIOS**. To go through the setup screen again (for example, to change your starting disc), choose **Run the setup again...** under **F1 → System → Discs and BIOS → Setup**, tick **Setup screen at the next start** in the Windows setup, right-click the game in your Linux or FreeBSD applications menu and choose **Setup screen**, or start the game with `--setup`. [First start](building.md#first-start)

## How do I open the settings, and find the one I want?

Press `F1` in the game. On a controller, press the Guide button or click both sticks together; on Android, tap the menu button on the touch pad. The game pauses while the menu is open. A preview pane beside the section list shows what each section holds, with settings you have changed shown in purple. On desktop, the mouse starts off in the menu and your first click or scroll asks once whether to turn it on (**F1 → Controls → Mouse → Mouse in F1 menu** changes it later).

To set many things at once, open **F1 → Presets**; **Undo** puts the last preset or reset back. To find one setting, open **F1 → Search** (or press `Ctrl+F`): it searches names and descriptions, and lists common wishes before you type. **Only changed** lists every setting you have changed, and pressing `Start` on a controller (or `Delete` on a keyboard) resets a setting to its default. **F1 → System → This menu → Settings mode** switches between **Simple** (the settings most players change) and **Advanced** (all of them). **F1 → Hotkeys** lists the menu keys and the in-game shortcuts that are currently active.

## Windows or my virus scanner warns about the setup. Is it safe?

Yes, if it came from our [releases page](https://github.com/EtherAura/xenogears-pc/releases/latest). The Windows downloads are not signed with a paid certificate, so your browser may ask you to confirm the download, and Windows may say “Windows protected your PC”: choose **More info**, then **Run anyway**. If Windows 11’s Smart App Control blocks the file, there is no **Run anyway**: that protection can only be turned off as a whole, not for one program.

To check that a file is ours, compare its SHA-256. In PowerShell, `Get-FileHash ~\Downloads\xenogears-pc*.exe` prints it in capital letters. The releases page shows how it begins, in the file’s own row. If the two differ, delete the file and download it again from there.

Now and then a virus scanner mistakes the setup for something harmful. The `.zip` holds the same program without a setup: extract it and start `xenogears.exe`. If your scanner still complains, tell us in a bug report which scanner it is and what it says. [Bug report form](https://github.com/EtherAura/xenogears-pc/issues/new/choose)

## Will it run on my device?

Downloads cover Windows x64, Linux x86-64, FreeBSD 15 amd64 and Android 11 or later (Android 13 or later up to v2026.12.07.2). Your graphics driver needs Vulkan 1.3; downloads newer than v2026.12.07.1 also run on Vulkan 1.1 and 1.2 drivers with shader demotion, as on many Adreno phones, and downloads newer than v2026.12.07.2 on those without it, as on older Adreno phones. On Android, choose `arm64-v8a` for most phones, tablets and handhelds, or `x86_64` for an x86 emulator or Chromebook. Check your handheld’s Android version and Vulkan driver. [Android setup](android.md)

On a Steam Deck with SteamOS 3.8 or later, take the `steamdeck-x86_64` download, in releases newer than v2026.12.24.0. It brings the SDL version the game needs, which SteamOS lacks, and can update itself. It starts on SteamOS in a virtual machine; a Deck itself is untested, so tell us how it runs on yours. [Steam Deck setup](building.md#desktop-release-packages) macOS and Nintendo Switch are outside the current release lineup. [Release downloads](https://github.com/EtherAura/xenogears-pc/releases/latest)

## The game runs slowly. What do I turn down?

With the default settings, the port draws at the PlayStation’s resolution and needs little. If you have raised settings and the frame rate drops, try **F1 → Presets → Performance** first: it lowers the heaviest graphics settings together, including turning MSAA off.

To adjust them one by one instead, start with these: lower **F1 → Display → Quality → Resolution**, turn **F1 → Effects → HD-2D preset → All effects** off (in the Enhanced engine), turn **F1 → Display → Quality → Smooth edges (MSAA)** off, turn **F1 → Display → Quality → Close surface gaps** off (in **Advanced** mode), and set **F1 → Gameplay → 60 Hz & motion → Motion display rate** no higher than your display’s refresh rate (in **Advanced** mode). Press `F10` to show frame and GPU timings so you can see which change helped.

## Can I bring my PS1 or emulator save and move it back?

Yes. The port reads and writes standard raw PlayStation memory cards such as `.mcd` and `.mcr`. Open **F1 → Memory cards** to select a card image or import and export a single `.mcs` save. Use the same disc region as the save. You can take the resulting card or save back to an emulator or a PlayStation with a memory-card reader. [Memory cards](gameplay.md#memory-cards)

Save states have their own format. To share a save state with another device, open **F1 → Save states**, choose a slot, and select **Share save state...** (on Android, **Share** or **Save as file**) to create one self-contained `.xgs` file, then choose **Bring in a save state...** on the other device. Use the same disc region; if the state was saved with the other engine, the game asks to switch engines and restart after you accept it. The first time you load a state from another device, the game asks once whether to load it or accept that device. A slot marked **This version only** needs the build that saved it. For sharing with people you do not know, or for moving from an emulator, use an in-game memory-card save (`.mcs` or `.mcd`). [Save states and rewind](gameplay.md#save-states-and-rewind)

## Where are my settings and saves? Can the game be portable?

Everything the game writes is in one save folder: `%APPDATA%\xenogears\` on Windows, `~/.local/share/xenogears/` on Linux and FreeBSD. **F1 → Memory cards → Save folder** shows it and opens it. To go through the setup screen again without losing your saves, choose **Run the setup again...** under **F1 → System → Discs and BIOS → Setup**; to reset your settings alone, choose **Reset all to defaults** under **F1 → Presets**. For a portable copy, put an empty `portable.txt` beside `xenogears.exe`, or tick **Portable** in the Windows setup: everything then stays in a `userdata` folder beside the game. [Where your files are](gameplay.md#where-your-files-are)

## Can I play with Perfect Works Build?

Yes. Patch your own discs with Perfect Works Build `0.11.4` or `0.12.1` and choose the patched disc images in disc setup as the game discs; nothing else is installed. They play its supported features, such as its battle rules and Basic arena. A later Perfect Works release that keeps the same disc layout starts too, without its name shown. To use the revised English script with the retail rules, start from your original discs and choose a tested `story_mode_script` pair as the text source. Names it spells differently from the original release can be set one by one. [Perfect Works Build setup](translations.md#perfect-works-build) · [Names](translations.md#names)

## Can I use a fan translation or hear the Japanese voices?

You can select a supported patched disc pair as the text source. The translations guide lists tested patches for languages including Spanish, Italian and Chinese, and explains which patches also change the movies. In first-launch setup, **Discs and languages** lets you choose game text, battle voices and movie language. For Japanese voices in a US playthrough, put your original Japanese disc images in the same disc folder. [Translations and mods](translations.md)

## Can I keep the PS1 look, reduce flashes or speed up transitions?

Use the Original engine with the default display settings for the PS1 look. In the Enhanced engine you can control effects such as **Depth of field** and **Glow** individually under **F1 → Effects**. [Display defaults](display.md#defaults-and-keys)

Under **F1 → Battles → In battle**, **Disable battle flashes** removes the full-screen flashes at battle entry and during attacks. Under **F1 → Gameplay → Speed**, **Speedup transitions** shortens waits when opening and closing the game menu, moving between rooms or entering a battle; **Field speed** and **Battle speed** each have their own setting there too. [Gameplay options](gameplay.md#other-settings)

## What did AI assist with, and how do you check accuracy?

The port’s code was written with AI assistance (Claude). The decompilation is checked by comparing the rebuilt PlayStation code with the retail code byte for byte. Port tests also check behaviour in play, including frames, audio and replays. The artwork for the optional Cel 8x pack was made with AI assistance. The port uses the PlayStation artwork by default. [Port README](../README.md#original-work)

## What can I play with a friend?

The story is single-player. **F1 → Extras → Battle modes** has local and online Gear Battling and versus battles. The second player can control enemies or bring a party of their own, depending on the mode. For online play, one player hosts and the other joins. [Battle arena](extras.md#battle-arena)

## Does the port support achievements?

Yes, optionally, through your own [RetroAchievements](https://retroachievements.org) account in casual mode. It is off by default. You can enable it in **Game setup** or **F1 → System → Achievements**. The game contacts RetroAchievements only after you enable it and sign in. It requires the original US discs (you can keep a translation chosen under **Language**); Japanese discs and most patched discs have no set there yet, and hardcore mode and leaderboards are not available to ports. See [Achievements](achievements.md) for what is sent, how the sign-in key is kept out of backups and reports, and where to report issues.

## Where do I report a bug or help?

The quickest way is from the game: **F1 → System → Report a problem** saves a ZIP and opens the bug report form in your browser, with your port version, system, GPU, disc region and engine already filled in. Write what happened and the steps to reproduce it, add the ZIP and send it. GitHub needs a free account. After a crash the game asks at its next start whether to make a report. If the game does not start at all, attach `last-crash.log` and `last-run.log` from the save folder to the form. On Android, touch and hold the app's icon and choose **Report a problem**. A screenshot is welcome; please attach nothing from the game itself. GitHub Discussions is the place for setup questions, feedback and pack projects. [The logs](gameplay.md#where-your-files-are) · [Bug report form](https://github.com/EtherAura/xenogears-pc/issues/new/choose) · [Discussions](https://github.com/EtherAura/xenogears-pc/discussions)
