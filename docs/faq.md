English | [日本語](faq-ja.md)

# Xenogears port FAQ

The full game is playable today, from New Game through the credits. Bring your own two PlayStation disc images and download the build for your device. [Latest release](https://github.com/EtherAura/xenogears-pc/releases/latest) · [Install guide](https://exodus.agartha.digital/install/)

## What is the Xenogears port?

It’s a free, open-source fan port and part of Project Exodus. The game logic comes from a matching decompilation, C source that rebuilds the US and Japanese PlayStation code byte for byte. The port compiles that logic for modern systems and reads the game’s data from your discs. [Decompilation](https://github.com/EtherAura/xenogears)

## How does the port preserve the original game?

Accuracy and preservation come first. The decompilation preserves both PlayStation releases as readable source that anyone with the discs can rebuild and verify. The port starts in the Original engine with the original game rules, timing, artwork and sound, at 4:3 and the PlayStation’s internal resolution.

Enhancements are off by default. You can turn on widescreen, HD-2D effects, replacement art or faster battles in the F1 menu. The **Boss camera fix** starts on to prevent a stall during one late-game fight. You can turn it off under **F1 → Gameplay**. [Display defaults](display.md#defaults-and-keys) · [Bug fixes](bugfixes.md)

## Why don’t the existing Xenogears projects work together instead?

The projects have different goals and take different approaches. Some recover source code from the PlayStation executable. Others translate that executable to run on modern systems or recreate the game in a new engine. Combining them into one port would mean reworking core systems and agreeing on what that port should preserve or change.

Work already carries across projects. One developer reported using the public decompilation to find and fix bugs in their own battle engine. Fan translations and texture packs can also benefit multiple ports wherever they’re supported.

## Is Disc 2 playable? Has its story changed?

Yes, you can play all of Disc 2. Its story and pacing follow the retail PlayStation release. The port swaps discs automatically when it finds the other image. If it asks for a disc, choose its image or point it at the folder that contains it. [Changing discs](gameplay.md#changing-discs)

## What do I need to install and start the game?

Use your own disc dumps in `.cue` and `.bin` format. Keep each `.cue` beside the `.bin` it names and select the folder with both discs at first launch. Downloads newer than v2026.12.06.0 also read a `.iso` or `.img` image. A 2048-byte `.iso` keeps only part of each movie's sound: the port fills the short gaps, and a `.cue`/`.bin` dump plays all of it. Downloads newer than v2026.12.07.2 also read `.chd` images and PSP `.pbp` conversions, one disc or both discs in one file, but not a PlayStation Store `.pbp`, which is encrypted. Start with the supported US or Japanese release for your build. The install guide lists the regions available in each download. An optional 512 KB PlayStation BIOS supplies the font for save names and some scrolling text. [Install guide](https://exodus.agartha.digital/install/)

If setup has trouble finding a disc, check that the `.cue` names the `.bin` beside it. To pick a different image after setup, open **F1 → System → Discs and BIOS**. To go through the setup screen again, tick **Setup screen at the next start** in the Windows setup, or on Linux and FreeBSD right-click the game in your applications menu and choose **Setup screen**. Starting the game with `--setup` opens it too. The gamepad’s Guide button and the Android touch pad’s menu button also open the settings. [First start](building.md#first-start)

## Will it run on my device?

Downloads cover Windows x64, Linux x86-64, FreeBSD 15 amd64 and Android 11 or later (Android 13 or later up to v2026.12.07.2). Your graphics driver needs Vulkan 1.3; downloads newer than v2026.12.07.1 also run on Vulkan 1.1 and 1.2 drivers with shader demotion, as on many Adreno phones, and downloads newer than v2026.12.07.2 on those without it, as on older Adreno phones. On Android, choose `arm64-v8a` for most phones, tablets and handhelds, or `x86_64` for an x86 emulator or Chromebook. Check your handheld’s Android version and Vulkan driver. [Android setup](android.md)

On a Steam Deck with SteamOS 3.8 or later, take the `steamdeck-x86_64` download, in releases newer than v2026.12.24.0. It brings the SDL version the game needs, which SteamOS lacks, and can update itself. It starts on SteamOS in a virtual machine; a Deck itself is untested, so tell us how it runs on yours. [Steam Deck setup](building.md#desktop-release-packages) macOS and Nintendo Switch are outside the current release lineup. [Release downloads](https://github.com/EtherAura/xenogears-pc/releases/latest)

## Can I bring my PS1 or emulator save and move it back?

Yes. The port reads and writes standard raw PlayStation memory cards such as `.mcd` and `.mcr`. Open **F1 → Memory cards** to select a card image or import and export a single `.mcs` save. Use the same disc region as the save. You can take the resulting card or save back to an emulator or a PlayStation with a memory-card reader. [Memory cards](gameplay.md#memory-cards)

Save states have their own format. To move a portable state to another device, copy the `.xgs` file together with the `schemas/` directory from the save folder. Use a current release with the same engine and disc region. A slot marked **This version only** needs the build that saved it. For a move from an emulator, use an in-game memory-card save. [Save states and rewind](gameplay.md#save-states-and-rewind)

## Where are my settings and saves? Can the game be portable?

Everything the game writes is in one save folder: `%APPDATA%\xenogears\` on Windows, `~/.local/share/xenogears/` on Linux and FreeBSD. **F1 → System → Advanced → Save folder** shows it and opens it. Delete or rename it to start again as on the first run. For a portable copy, put an empty `portable.txt` beside `xenogears.exe`, or tick **Portable** in the Windows setup: everything then stays in a `userdata` folder beside the game. [Where your files are](gameplay.md#where-your-files-are)

## Can I play with Perfect Works Build?

Yes. Patch your own discs with Perfect Works Build `0.11.4` or `0.12.1` and choose the patched disc images in disc setup as the game discs; nothing else is installed. They play its supported features, such as its battle rules and Basic arena. A later Perfect Works release that keeps the same disc layout starts too, without its name shown. To use the revised English script with the retail rules, start from your original discs and choose a tested `story_mode_script` pair as the text source. Names it spells differently from the original release can be set one by one. [Perfect Works Build setup](translations.md#perfect-works-build) · [Names](translations.md#names)

## Can I use a fan translation or hear the Japanese voices?

You can select a supported patched disc pair as the text source. The translations guide lists tested patches for languages including Spanish, Italian and Chinese, and explains which patches also change the movies. In first-launch setup, **Discs and languages** lets you choose game text, battle voices and movie language. For Japanese voices in a US playthrough, put your original Japanese disc images in the same disc folder. [Translations and mods](translations.md)

## How do I get the look from the videos? Can I download Cel 8x?

The current download can use the original art with widescreen and higher resolutions. Switch to **F1 → System → Engine → Enhanced** for optional HD-2D scene effects such as lighting, shadows and depth of field. The Cel 8x redraws are an unreleased optional art pack. [Display settings](display.md) · [Comparisons](https://exodus.agartha.digital/compare/)

The port can also load compatible community packs, including Beetle PSX HW texture packs. The Packs guide explains how to install them and which kinds of artwork they can replace. [Packs](packs.md)

## Can I keep the PS1 look, reduce flashes or speed up transitions?

Use the Original engine with the default display settings for the PS1 look. In the Enhanced engine you can control effects such as **Depth of field** and **Glow** individually under **Display**. [Display defaults](display.md#defaults-and-keys)

Under **F1 → Gameplay**, **Disable battle flashes** removes the full-screen flashes at battle entry and during attacks. **Speedup transitions** shortens waits when opening and closing the game menu, moving between rooms or entering a battle. Field speed and battle speed each have their own setting. [Gameplay options](gameplay.md#other-settings)

## What did AI assist with, and how do you check accuracy?

The port’s code was written with AI assistance (Claude). The decompilation is checked by comparing the rebuilt PlayStation code with the retail code byte for byte. Port tests also check behaviour in play, including frames, audio and replays. The artwork for the optional Cel 8x pack was made with AI assistance. The port uses the PlayStation artwork by default. [Port README](../README.md#original-work)

## What can I play with a friend?

The story is single-player. **F1 → Extras → Battle modes** has local and online Gear Battling and versus battles. The second player can control enemies or bring a party from their own save, depending on the mode. For online play, one player hosts and the other joins. [Battle arena](extras.md#battle-arena)

## Where do I report a bug or help?

Use the bug report form and include your port version, platform, GPU, disc region, engine and the steps to reproduce the issue. Mention any settings you changed. After a crash, attach `last-crash.log` from the save folder, or `last-run.log` for any other problem; on Android the app shows its crash report at the next start. A screenshot is welcome. GitHub Discussions is the place for setup questions, feedback and pack projects. [The logs](gameplay.md#where-your-files-are) · [Bug report form](https://github.com/EtherAura/xenogears-pc/issues/new/choose) · [Discussions](https://github.com/EtherAura/xenogears-pc/discussions)
