English | [日本語](Home-ja.md)

# Xenogears PC

Part of -Project Exodus-, an unofficial Xenogears preservation effort.

Xenogears running natively on Android, FreeBSD, Linux and Windows. The full
game is playable, from New Game through the credits. It is built from the
[matching decompilation](https://github.com/EtherAura/xenogears), so the game
logic is the original code, compiled for each platform. Bring your own US,
Japanese or patched discs: nothing from the game is included, and the port reads its data from your
disc image every time it starts.

Everything beyond the original is optional. With the default settings it plays
like the PlayStation version.

## Pages

| page | what it covers |
|---|---|
| [FAQ](faq.md) | Installation, saves, mods, enhancements and the port’s approach to preservation |
| [Building](building.md) | What you need, the build steps, the first start, the Enhanced engine and the Windows build |
| [Android](android.md) | Installing the APK: checking its signature, the disc folder, developer verification |
| [Display](display.md) | Widescreen, higher resolutions and filters, smoothed motion, the performance overlay |
| [Gameplay](gameplay.md) | Battle speed, battles, memory cards, save states and rewind, controls and audio |
| [Bug fixes](bugfixes.md) | The original game's bugs that the Original-game bug fixes option corrects |
| [Translations and mods](translations.md) | How to select translated game text, which fan patches worked on each disc, and how a disc patched with Perfect Works Build plays |
| [Packs](packs.md) | Replacement textures, sprites, text and portraits: choosing, installing and making them |
| [Extras](extras.md) | Jukebox, bestiary, gallery, model and map viewers |
| [Achievements](achievements.md) | Optional casual-mode RetroAchievements support, privacy and sign-in key handling |

![Lahan in 16:9 at six times the PlayStation resolution](img/display.png)

## In the repository

- [README](../README.md): the overview.
- [CONTRIBUTING](../CONTRIBUTING.md): reporting a bug, what a change has to pass, and how a pull request is handled.
- [SECURITY](../SECURITY.md): how to report a vulnerability.

## Licence

GPL-3.0 or later, in [LICENSE](../LICENSE). The libraries in `port/third_party/`
(including Dear ImGui, libchdr and rcheevos under MIT and their respective
licences) keep their own licences. Xenogears is © Square Enix. This project
isn't affiliated with them or with RetroAchievements, and no game data is
included.
